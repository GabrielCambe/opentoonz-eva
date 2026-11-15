#pragma once

#ifndef TOONZPROFILING_H
#define TOONZPROFILING_H

// ---------------------------------------------------------------------------
// Project-local configuration for tprofiler. Keeps the machine-specific log
// location out of the generic header so tprofiler.h stays drop-in reusable.
//
// Each instrumented .cpp names its module first, then includes this:
//
//     #define PROF_MODULE "toonzlib"
//     #include "toonzprofiling.h"
//
// Set the TPROF_OUT environment variable to send logs somewhere else for a
// single run, or define PROF_DISABLE to compile the instrumentation out.
// ---------------------------------------------------------------------------

#ifndef PROF_OUT_DIR
#define PROF_OUT_DIR "C:/Users/almei/Documents/opentoonz-eva/profiling"
#endif

#include "tprofiler.h"

#endif  // TOONZPROFILING_H
