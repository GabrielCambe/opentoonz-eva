

#include "transcriptalign.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QVector>

#include <algorithm>
#include <cmath>

namespace {

// A pause shorter than this is part of the speech around it: the closure of
// a "t" or a "p" alone lasts about a tenth of a second.
const qint64 minPauseMs = 250;
// Sound shorter than this is a click, not a word.
const qint64 minSpeechMs = 40;

// How far the end of a word may be moved to meet the end of the sound,
// and how far its start to meet the beginning.
const qint64 maxEndShiftMs   = 1000;
const qint64 maxStartShiftMs = 300;
// A word moved into the run following it lasts at least this long.
const qint64 minWordMs = 80;

// Pauses that end a phrase.
const qint64 phrasePauseMs      = 700;
const qint64 shortPhrasePauseMs = 300;
const int shortPhraseLength     = 30;

//-----------------------------------------------------------------------------

bool hasLetterOrDigit(const QString &text) {
  for (const QChar &c : text)
    if (c.isLetterOrNumber()) return true;
  return false;
}

//-----------------------------------------------------------------------------

// The longest a word is allowed to last. Only matters where nothing else
// tells when it started, as over continuous background sound.
qint64 maxWordDuration(const QString &text) {
  return std::min<qint64>(2500, 300 + 150 * text.size());
}

//-----------------------------------------------------------------------------

// The run a word ending at endMs belongs to: the one holding that instant.
// An end falling in a pause goes with the run before it, unless the next one
// starts right after: the engine can be a little early.
int findRun(const QList<SpeechRun> &speech, qint64 endMs) {
  int before = -1;
  for (int i = 0; i < speech.size(); i++) {
    if (speech[i].m_fromMs >= endMs) break;
    before = i;
  }
  if (before >= 0 && endMs <= speech[before].m_toMs) return before;

  int after = before + 1;
  if (after >= speech.size()) return before;
  qint64 toNext = speech[after].m_fromMs - endMs;
  if (toNext > maxStartShiftMs) return before;
  if (before >= 0 && endMs - speech[before].m_toMs <= toNext) return before;
  return after;
}

//-----------------------------------------------------------------------------

bool endsSentence(QChar c) {
  switch (c.unicode()) {
  case '.':
  case '!':
  case '?':
  case 0x2026:  // ellipsis
  case 0x3002:  // ideographic full stop
  case 0xFF01:  // fullwidth exclamation mark
  case 0xFF1F:  // fullwidth question mark
    return true;
  }
  return false;
}

//-----------------------------------------------------------------------------

bool endsClause(QChar c) {
  switch (c.unicode()) {
  case ',':
  case ';':
  case ':':
  case 0x3001:  // ideographic comma
  case 0xFF0C:  // fullwidth comma
    return true;
  }
  return endsSentence(c);
}

}  // namespace

//-----------------------------------------------------------------------------

QList<SpeechRun> detectSpeech(const short *samples, int sampleCount,
                              int sampleRate) {
  QList<SpeechRun> speech;
  int window = sampleRate / 100;  // 10 ms
  if (!samples || window <= 0 || sampleCount < window) return speech;

  int windowCount = sampleCount / window;
  QVector<double> levels(windowCount);
  for (int w = 0; w < windowCount; w++) {
    double sum       = 0;
    const short *ptr = samples + w * window;
    for (int i = 0; i < window; i++) sum += (double)ptr[i] * ptr[i];
    levels[w] = std::sqrt(sum / window);
  }

  // The quiet tenth of the audio is taken as background, the loud end as
  // speech. Whatever stands clearly above the first counts as sound.
  QVector<double> sorted = levels;
  std::sort(sorted.begin(), sorted.end());
  double background = sorted[windowCount / 10];
  double loud       = sorted[std::min(windowCount - 1, windowCount * 95 / 100)];
  double threshold  = std::max({background * 3.0, loud * 0.04, 60.0});

  const qint64 windowMs = 10;
  qint64 from = -1, to = 0;
  for (int w = 0; w < windowCount; w++) {
    if (levels[w] < threshold) continue;
    qint64 t = w * windowMs;
    if (from >= 0 && t - to >= minPauseMs) {
      if (to - from >= minSpeechMs) speech.append({from, to});
      from = -1;
    }
    if (from < 0) from = t;
    to = t + windowMs;
  }
  if (from >= 0 && to - from >= minSpeechMs) speech.append({from, to});
  return speech;
}

//-----------------------------------------------------------------------------

bool parseWhisperJson(const QByteArray &json, QList<TranscriptWord> &words,
                      QString &error) {
  words.clear();

  QJsonParseError parseError;
  QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
  if (doc.isNull()) {
    // A token can end in the middle of a multi-byte character, which the
    // strict parser refuses. Replace the broken bytes and try again.
    doc =
        QJsonDocument::fromJson(QString::fromUtf8(json).toUtf8(), &parseError);
  }
  if (doc.isNull() || !doc.isObject()) {
    error = parseError.errorString();
    return false;
  }

  QJsonValue transcription = doc.object().value("transcription");
  if (!transcription.isArray()) {
    error = QObject::tr("The transcript holds no \"transcription\" list.");
    return false;
  }

  qint64 previousEnd = 0;

  const QJsonArray items = transcription.toArray();
  for (const QJsonValue &item : items) {
    QJsonObject segment = item.toObject();
    int firstWord       = words.size();

    const QJsonArray tokens = segment.value("tokens").toArray();
    for (const QJsonValue &tokenValue : tokens) {
      QJsonObject token = tokenValue.toObject();
      QString text      = token.value("text").toString();
      // Control tokens: [_BEG_], [_TT_150], ...
      if (text.startsWith("[_") || text.isEmpty()) continue;

      QJsonObject offsets = token.value("offsets").toObject();
      qint64 from         = (qint64)offsets.value("from").toDouble();
      qint64 to           = (qint64)offsets.value("to").toDouble();
      // When present, the aligned time is far more precise. It is given in
      // hundredths of a second and marks the end of the token.
      double aligned = token.value("t_dtw").toDouble(-1);
      if (aligned >= 0) {
        to   = (qint64)(aligned * 10);
        from = std::min(previousEnd, to);
      }

      // A leading space starts a new word
      bool startsWord = text.at(0).isSpace() || words.size() == firstWord;
      if (startsWord) {
        TranscriptWord word;
        word.m_fromMs       = from;
        word.m_toMs         = to;
        word.m_startsPhrase = words.size() == firstWord;
        words.append(word);
      }
      TranscriptWord &word = words.last();
      word.m_text += text;
      // Trailing punctuation makes no sound: it does not extend the word
      if (hasLetterOrDigit(text) || !hasLetterOrDigit(word.m_text))
        word.m_toMs = std::max(word.m_toMs, to);
      previousEnd = word.m_toMs;
    }

    // Tokens can break a character apart, the text of the whole segment
    // cannot. Take the words from it whenever they can be told apart.
    QStringList texts = segment.value("text").toString().simplified().split(
        ' ', Qt::SkipEmptyParts);
    if (texts.size() == words.size() - firstWord)
      for (int i = 0; i < texts.size(); i++)
        words[firstWord + i].m_text = texts[i];
  }

  for (int i = words.size() - 1; i >= 0; i--) {
    TranscriptWord &word = words[i];
    word.m_text          = word.m_text.simplified();
    if (word.m_toMs < word.m_fromMs) word.m_toMs = word.m_fromMs;
    if (!word.m_text.isEmpty() && word.m_text != "[BLANK_AUDIO]") continue;
    // Hand the phrase start over to the word that follows
    if (word.m_startsPhrase && i + 1 < words.size())
      words[i + 1].m_startsPhrase = true;
    words.removeAt(i);
  }
  return true;
}

//-----------------------------------------------------------------------------

void snapWordsToSpeech(QList<TranscriptWord> &words,
                       const QList<SpeechRun> &speech) {
  QVector<int> runs(words.size(), -1);

  for (int i = 0; i < words.size(); i++) {
    TranscriptWord &word = words[i];
    if (i > 0) word.m_fromMs = std::max(word.m_fromMs, words[i - 1].m_toMs);

    int run = runs[i] = findRun(speech, word.m_toMs);
    if (run >= 0) {
      // The word cannot have started before the sound it is part of
      word.m_fromMs = std::max(word.m_fromMs, speech[run].m_fromMs);
      word.m_toMs   = std::max(word.m_toMs, word.m_fromMs + minWordMs);
      // nor ended after it
      if (word.m_toMs > speech[run].m_toMs &&
          word.m_toMs - speech[run].m_toMs <= maxEndShiftMs)
        word.m_toMs = speech[run].m_toMs;
    }

    word.m_fromMs =
        std::max(word.m_fromMs, word.m_toMs - maxWordDuration(word.m_text));
    if (word.m_fromMs > word.m_toMs) word.m_fromMs = word.m_toMs;
  }

  // The last word before a pause is heard until the sound stops
  for (int i = 0; i < words.size(); i++) {
    if (runs[i] < 0) continue;
    if (i + 1 < words.size() && runs[i + 1] == runs[i]) continue;
    qint64 runEnd = speech[runs[i]].m_toMs;
    if (runEnd > words[i].m_toMs && runEnd - words[i].m_toMs <= maxEndShiftMs)
      words[i].m_toMs = runEnd;
  }
}

//-----------------------------------------------------------------------------

QList<TranscriptSegment> groupWords(const QList<TranscriptWord> &words,
                                    TranscriptSplit split) {
  QList<TranscriptSegment> segments;

  const qint64 pauseMs = split == TranscriptSplit::ShortPhrases
                             ? shortPhrasePauseMs
                             : phrasePauseMs;

  bool breakNext = true;
  for (const TranscriptWord &word : words) {
    bool startsNew = breakNext || segments.isEmpty() ||
                     split == TranscriptSplit::Words || word.m_startsPhrase;
    if (!startsNew) {
      const TranscriptSegment &current = segments.last();
      if (word.m_fromMs - current.m_toMs >= pauseMs)
        startsNew = true;
      else if (split == TranscriptSplit::ShortPhrases &&
               current.m_text.size() + 1 + word.m_text.size() >
                   shortPhraseLength)
        startsNew = true;
    }

    if (startsNew) {
      TranscriptSegment segment;
      segment.m_fromMs = word.m_fromMs;
      segment.m_toMs   = word.m_toMs;
      segment.m_text   = word.m_text;
      segments.append(segment);
    } else {
      TranscriptSegment &current = segments.last();
      current.m_text += " " + word.m_text;
      current.m_toMs = std::max(current.m_toMs, word.m_toMs);
    }

    // What the word ends with decides whether the next one starts a phrase
    QChar last = word.m_text.isEmpty() ? QChar() : word.m_text.back();
    breakNext  = split == TranscriptSplit::ShortPhrases ? endsClause(last)
                                                        : endsSentence(last);
  }
  return segments;
}

//-----------------------------------------------------------------------------

QList<TranscriptNote> segmentsToNotes(QList<TranscriptSegment> segments,
                                      double fps, int firstRow, int lastRow) {
  QList<TranscriptNote> notes;
  if (fps <= 0) return notes;

  std::stable_sort(segments.begin(), segments.end(),
                   [](const TranscriptSegment &a, const TranscriptSegment &b) {
                     return a.m_fromMs < b.m_fromMs;
                   });

  // Guards against 1000 ms at 24 fps landing on 23.999... or 24.000...1
  const double epsilon = 1e-6;

  for (const TranscriptSegment &segment : segments) {
    double f0 = segment.m_fromMs * fps / 1000.0;
    double f1 = segment.m_toMs * fps / 1000.0;

    int row0 = firstRow + (int)std::floor(f0 + epsilon);
    // The end instant is exclusive: a segment ending exactly on a frame
    // boundary does not reach into the next row.
    int row1 = firstRow + (int)std::ceil(f1 - epsilon) - 1;
    if (row1 < row0) row1 = row0;

    if (row0 > lastRow) continue;
    if (row1 > lastRow) row1 = lastRow;

    if (!notes.isEmpty()) {
      TranscriptNote &previous = notes.last();
      if (row0 <= previous.m_row0) {
        // No row of its own to start on: share the previous note.
        previous.m_text += " " + segment.m_text;
        previous.m_row1 = std::max(previous.m_row1, row1);
        continue;
      }
      if (row0 <= previous.m_row1) previous.m_row1 = row0 - 1;
    }

    TranscriptNote note;
    note.m_row0 = row0;
    note.m_row1 = row1;
    note.m_text = segment.m_text;
    notes.append(note);
  }
  return notes;
}
