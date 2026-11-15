#pragma once

#ifndef TPROFILER_H
#define TPROFILER_H

// ---------------------------------------------------------------------------
// tprofiler -- header-only, low-overhead, always-on instrumentation.
//
// Built for the question "where is the time actually going in this interactive
// app", which a sampling profiler answers badly: the interesting costs are
// spread over thousands of short calls driven by user input, and you want them
// attributed to named operations and correlated with what the user was doing.
//
// Design notes, because they matter for trusting the numbers:
//
//  * Counters are named and registered lazily. Each call site resolves its
//    Counter once through a function-local static, then only does relaxed
//    atomic adds, so the steady-state cost is a couple of nanoseconds.
//
//  * Not everything should be timed. Reading the clock costs ~20-40 ns, which
//    swamps a function that itself takes 100 ns. Use TPROF_COUNT for very hot
//    functions and TPROF_TIME only for scopes comfortably above a microsecond.
//    For a hot call inside a timed loop, sample it: time it on every Nth
//    iteration with a Stopwatch and scale up (see TPROF_RECORD).
//
//  * Header-only on purpose. Pulled into several DLLs, each module links its
//    own copy of the counters and writes its own files, which is what you want
//    -- it tells you which module the time is in without any shared state.
//
// Output (two files per module, in outDir()):
//    <module>-<config>.log           cumulative snapshot, rewritten each dump
//    <module>-<config>_timeline.csv  long-format deltas, one row per counter
//                                    per dump, so bursts of different activity
//                                    can be told apart after the fact
//
// Configuration (all optional, define before including):
//    PROF_MODULE              name of this module            default "module"
//    PROF_OUT_DIR             where logs go                  default below
//    PROF_DUMP_INTERVAL_SEC   seconds between dumps          default 5
//    PROF_DISABLE             compile the whole thing out
// The TPROF_OUT environment variable overrides PROF_OUT_DIR at runtime.
//
// Usage:
//    #define PROF_MODULE "mylib"
//    #include "tprofiler.h"
//
//    void paint() {
//      TPROF_TIME("paint");                    // times this scope
//      TPROF_COUNT("cellsVisited", n);         // no clock read
//    }
//
//    void draw() {
//      TPROF_SCOPE(t, "draw");                 // named handle...
//      t.setUnits(pixels);                     // ...so units can be attached
//    }
//
//    TPROF_GAUGE("cache.entries", map.size()); // last-value, not accumulated
// ---------------------------------------------------------------------------

#ifndef PROF_MODULE
#define PROF_MODULE "module"
#endif

#ifndef PROF_DUMP_INTERVAL_SEC
#define PROF_DUMP_INTERVAL_SEC 5.0
#endif

// Debug and Release runs must not overwrite each other's logs; comparing the
// two is usually the point of having both.
#ifdef NDEBUG
#define PROF_CONFIG "release"
#else
#define PROF_CONFIG "debug"
#endif

#ifndef PROF_DISABLE

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)  // fopen/localtime "unsafe" deprecations
#endif

namespace tprof {

// ---------------------------------------------------------------------------
// Where logs go. TPROF_OUT wins, then PROF_OUT_DIR, then a per-user default.
// ---------------------------------------------------------------------------
inline std::string computeOutDir() {
  const char *env = std::getenv("TPROF_OUT");
  if (env && *env) return std::string(env);
#ifdef PROF_OUT_DIR
  return std::string(PROF_OUT_DIR);
#else
#ifdef _WIN32
  const char *base = std::getenv("LOCALAPPDATA");
  return std::string(base ? base : ".") + "\\tprofiler";
#else
  const char *base = std::getenv("HOME");
  return std::string(base ? base : ".") + "/.tprofiler";
#endif
#endif
}

inline const std::string &outDir() {
  // Immortal: the shutdown dump runs from a static destructor and must not
  // read a string that was already torn down.
  static std::string *dir = new std::string(computeOutDir());
  return *dir;
}

// ---------------------------------------------------------------------------
// Counters
// ---------------------------------------------------------------------------
struct Counter {
  const char *name;
  bool timed;
  std::atomic<uint64_t> calls;
  std::atomic<uint64_t> nanos;
  std::atomic<uint64_t> units;
  std::atomic<uint64_t> maxNanos;
  // snapshot at the previous dump, for the delta timeline
  uint64_t prevCalls;
  uint64_t prevNanos;
  uint64_t prevUnits;

  Counter(const char *n, bool t)
      : name(n)
      , timed(t)
      , calls(0)
      , nanos(0)
      , units(0)
      , maxNanos(0)
      , prevCalls(0)
      , prevNanos(0)
      , prevUnits(0) {}
};

// All immortal, for the same static-destruction-order reason as outDir().
inline std::mutex &registryMutex() {
  static std::mutex *m = new std::mutex();
  return *m;
}

inline std::vector<Counter *> &registry() {
  static std::vector<Counter *> *r = new std::vector<Counter *>();
  return *r;
}

//! Find or create the counter called \b name. Call sites cache the result in a
//! function-local static, so the lookup happens once per site, not per event.
inline Counter *counter(const char *name, bool timed) {
  std::lock_guard<std::mutex> lock(registryMutex());
  std::vector<Counter *> &r = registry();
  for (size_t i = 0; i < r.size(); i++)
    if (std::string(r[i]->name) == name) return r[i];
  Counter *c = new Counter(name, timed);
  r.push_back(c);
  return c;
}

// ---------------------------------------------------------------------------
// Gauges: last-value readings (sizes, capacities) rather than running totals.
// ---------------------------------------------------------------------------
inline std::mutex &gaugeMutex() {
  static std::mutex *m = new std::mutex();
  return *m;
}

inline std::vector<std::pair<std::string, long long>> &gauges() {
  static std::vector<std::pair<std::string, long long>> *g =
      new std::vector<std::pair<std::string, long long>>();
  return *g;
}

inline void setGauge(const std::string &key, long long value) {
  std::lock_guard<std::mutex> lock(gaugeMutex());
  std::vector<std::pair<std::string, long long>> &g = gauges();
  for (size_t i = 0; i < g.size(); i++)
    if (g[i].first == key) {
      g[i].second = value;
      return;
    }
  g.push_back(std::make_pair(key, value));
}

// ---------------------------------------------------------------------------
inline std::chrono::steady_clock::time_point startTime() {
  static std::chrono::steady_clock::time_point t0 =
      std::chrono::steady_clock::now();
  return t0;
}

inline std::chrono::steady_clock::time_point &lastDump() {
  static std::chrono::steady_clock::time_point t = startTime();
  return t;
}

inline void updateMax(std::atomic<uint64_t> &slot, uint64_t v) {
  uint64_t cur = slot.load(std::memory_order_relaxed);
  while (v > cur &&
         !slot.compare_exchange_weak(cur, v, std::memory_order_relaxed,
                                     std::memory_order_relaxed)) {
  }
}

// ---------------------------------------------------------------------------
// Dumping
// ---------------------------------------------------------------------------
inline void writeDump(bool isFinal) {
  static bool dirMade = false;
  if (!dirMade) {
#ifdef _WIN32
    _mkdir(outDir().c_str());
#else
    mkdir(outDir().c_str(), 0755);
#endif
    dirMade = true;
  }

  std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
  double upSec  = std::chrono::duration<double>(now - startTime()).count();
  double winSec = std::chrono::duration<double>(now - lastDump()).count();
  lastDump()    = now;

  std::string base = outDir() + "/" + PROF_MODULE + "-" + PROF_CONFIG;

  std::lock_guard<std::mutex> lock(registryMutex());
  std::vector<Counter *> &r = registry();

  // ---- cumulative snapshot ------------------------------------------------
  FILE *f = fopen((base + ".log").c_str(), "w");
  if (f) {
    std::time_t wall = std::time(0);
    char stamp[64];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S",
                  std::localtime(&wall));

    fprintf(f, "module               : %s\n", PROF_MODULE);
    fprintf(f, "written              : %s%s\n", stamp,
            isFinal ? "   (final, at shutdown)" : "");
    fprintf(f, "uptime               : %.1f s\n", upSec);
#ifdef NDEBUG
    fprintf(f, "build                : NDEBUG (optimised)\n");
#else
    fprintf(f, "build                : DEBUG (no optimisation)\n");
#endif
#ifdef _ITERATOR_DEBUG_LEVEL
    fprintf(f, "_ITERATOR_DEBUG_LEVEL: %d\n", (int)_ITERATOR_DEBUG_LEVEL);
#endif
    fprintf(f, "\n");
    fprintf(f, "%-28s %14s %14s %12s %12s %16s\n", "counter", "calls",
            "total_ms", "us_per_call", "max_ms", "units");
    fprintf(f,
            "-------------------------------------------------------------"
            "------------------------------------\n");

    for (size_t i = 0; i < r.size(); i++) {
      Counter *c  = r[i];
      uint64_t cl = c->calls.load(std::memory_order_relaxed);
      if (!cl) continue;
      uint64_t ns = c->nanos.load(std::memory_order_relaxed);
      uint64_t u  = c->units.load(std::memory_order_relaxed);
      uint64_t mx = c->maxNanos.load(std::memory_order_relaxed);
      if (c->timed)
        fprintf(f, "%-28s %14llu %14.2f %12.3f %12.3f %16llu\n", c->name,
                (unsigned long long)cl, ns / 1e6, (ns / 1e3) / (double)cl,
                mx / 1e6, (unsigned long long)u);
      else
        fprintf(f, "%-28s %14llu %14s %12s %12s %16llu\n", c->name,
                (unsigned long long)cl, "-", "-", "-", (unsigned long long)u);
    }

    {
      std::lock_guard<std::mutex> glock(gaugeMutex());
      std::vector<std::pair<std::string, long long>> &g = gauges();
      if (!g.empty()) {
        fprintf(f, "\ngauges\n------\n");
        for (size_t i = 0; i < g.size(); i++)
          fprintf(f, "%-52s %16lld\n", g[i].first.c_str(), g[i].second);
      }
    }
    fclose(f);
  }

  // ---- delta timeline -----------------------------------------------------
  // Long format (one row per counter per dump) rather than one wide row,
  // because counters register lazily as call sites are first reached: a wide
  // header written at the first dump would be wrong by the third.
  bool needHeader = true;
  FILE *probe     = fopen((base + "_timeline.csv").c_str(), "r");
  if (probe) {
    needHeader = false;
    fclose(probe);
  }

  f = fopen((base + "_timeline.csv").c_str(), "a");
  if (f) {
    if (needHeader) fprintf(f, "uptime_s,window_s,counter,calls,ms,units\n");
    for (size_t i = 0; i < r.size(); i++) {
      Counter *c  = r[i];
      uint64_t cl = c->calls.load(std::memory_order_relaxed);
      uint64_t ns = c->nanos.load(std::memory_order_relaxed);
      uint64_t u  = c->units.load(std::memory_order_relaxed);
      if (cl != c->prevCalls || ns != c->prevNanos || u != c->prevUnits)
        fprintf(f, "%.1f,%.1f,%s,%llu,%.2f,%llu\n", upSec, winSec, c->name,
                (unsigned long long)(cl - c->prevCalls),
                (ns - c->prevNanos) / 1e6,
                (unsigned long long)(u - c->prevUnits));
      c->prevCalls = cl;
      c->prevNanos = ns;
      c->prevUnits = u;
    }
    fclose(f);
  }
}

//! Dump every PROF_DUMP_INTERVAL_SEC seconds, checked cheaply: only every
//! 256th recorded event do we even look at the clock, and only one thread at a
//! time gets to write.
inline void maybeDump() {
  static std::atomic<uint64_t> tick(0);
  if ((tick.fetch_add(1, std::memory_order_relaxed) & 0xFF) != 0) return;

  static std::mutex writeLock;
  std::unique_lock<std::mutex> guard(writeLock, std::try_to_lock);
  if (!guard.owns_lock()) return;

  std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
  if (std::chrono::duration<double>(now - lastDump()).count() <
      PROF_DUMP_INTERVAL_SEC)
    return;
  writeDump(false);
}

//! Last-gasp dump when the module unloads, so a clean exit is captured even if
//! the final activity fell inside the dump interval.
struct FinalDump {
  ~FinalDump() { writeDump(true); }
};
inline FinalDump &finalDump() {
  static FinalDump f;
  return f;
}

inline void arm() {
  static bool armed = (startTime(), finalDump(), true);
  (void)armed;
}

inline void recordOn(Counter *c, uint64_t ns, uint64_t units) {
  arm();
  c->calls.fetch_add(1, std::memory_order_relaxed);
  if (ns) {
    c->nanos.fetch_add(ns, std::memory_order_relaxed);
    updateMax(c->maxNanos, ns);
  }
  if (units) c->units.fetch_add(units, std::memory_order_relaxed);
  maybeDump();
}

//! Count-only: no clock read, just relaxed atomic adds. maybeDump is still
//! called so a module whose hot paths are all count-only still produces
//! periodic snapshots instead of only one at shutdown.
inline void countOn(Counter *c, uint64_t units) {
  arm();
  c->calls.fetch_add(1, std::memory_order_relaxed);
  if (units) c->units.fetch_add(units, std::memory_order_relaxed);
  maybeDump();
}

//! Scoped timer. Units are optional and set during the scope.
class Timer {
  Counter *m_counter;
  uint64_t m_units;
  std::chrono::steady_clock::time_point m_t0;

public:
  explicit Timer(Counter *c)
      : m_counter(c), m_units(0), m_t0(std::chrono::steady_clock::now()) {
    arm();
  }
  void setUnits(uint64_t u) { m_units = u; }
  void addUnits(uint64_t u) { m_units += u; }
  ~Timer() {
    std::chrono::steady_clock::duration dt =
        std::chrono::steady_clock::now() - m_t0;
    recordOn(m_counter,
             (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(dt)
                 .count(),
             m_units);
  }
};

//! Manual stopwatch, for accumulating just a subset of a loop -- the sampled
//! cost of one hot call inside an otherwise timed scope.
class Stopwatch {
  std::chrono::steady_clock::time_point m_t0;
  uint64_t m_ns;

public:
  Stopwatch() : m_ns(0) {}
  void start() { m_t0 = std::chrono::steady_clock::now(); }
  void stop() {
    m_ns += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - m_t0)
                .count();
  }
  uint64_t nanos() const { return m_ns; }
  void reset() { m_ns = 0; }
};

}  // namespace tprof

#ifdef _MSC_VER
#pragma warning(pop)
#endif

#define TPROF_CONCAT_(a, b) a##b
#define TPROF_CONCAT(a, b) TPROF_CONCAT_(a, b)

//! Times the enclosing scope through a named handle, so units can be attached:
//!   TPROF_SCOPE(t, "drawCells"); t.setUnits(cellCount);
#define TPROF_SCOPE(var, name)                                                 \
  static ::tprof::Counter *TPROF_CONCAT(var, _ctr) =                           \
      ::tprof::counter(name, true);                                            \
  ::tprof::Timer var(TPROF_CONCAT(var, _ctr))

//! Times the enclosing scope when no handle is needed.
#define TPROF_TIME(name) TPROF_SCOPE(TPROF_CONCAT(tprof_t_, __LINE__), name)

//! Counts an event without reading the clock. Use on very hot functions.
#define TPROF_COUNT(name, units)                                               \
  do {                                                                         \
    static ::tprof::Counter *tprof_c = ::tprof::counter(name, false);          \
    ::tprof::countOn(tprof_c, (uint64_t)(units));                              \
  } while (0)

//! Records an externally measured duration, e.g. from a sampling Stopwatch.
#define TPROF_RECORD(name, nanos, units)                                       \
  do {                                                                         \
    static ::tprof::Counter *tprof_c = ::tprof::counter(name, true);           \
    ::tprof::recordOn(tprof_c, (uint64_t)(nanos), (uint64_t)(units));          \
  } while (0)

//! Records a last-value reading rather than a running total.
#define TPROF_GAUGE(key, value) ::tprof::setGauge(key, (long long)(value))

#else  // PROF_DISABLE

#include <string>
namespace tprof {
class Stopwatch {
public:
  void start() {}
  void stop() {}
  unsigned long long nanos() const { return 0; }
  void reset() {}
};
inline void setGauge(const std::string &, long long) {}
}  // namespace tprof

#define TPROF_SCOPE(var, name)
#define TPROF_TIME(name)
#define TPROF_COUNT(name, units)                                               \
  do {                                                                         \
  } while (0)
#define TPROF_RECORD(name, nanos, units)                                       \
  do {                                                                         \
  } while (0)
#define TPROF_GAUGE(key, value)                                                \
  do {                                                                         \
  } while (0)

#endif  // PROF_DISABLE

#endif  // TPROFILER_H
