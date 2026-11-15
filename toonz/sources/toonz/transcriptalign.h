#pragma once

#ifndef TRANSCRIPTALIGN_H
#define TRANSCRIPTALIGN_H

#include <QByteArray>
#include <QList>
#include <QString>

//=============================================================================
// Transcript alignment
//
// Turns the timestamped output of a speech-to-text engine into note cells
// placed on the xsheet rows where each piece of text is heard. Kept free of
// any scene or GUI dependency so the mapping can be reasoned about alone.
//
// The engine is good at telling when a word ends and poor at telling how long
// the silence before it lasted, so the words are also checked against the
// audio itself: a word never starts inside a pause.
//-----------------------------------------------------------------------------

//! A stretch of audio holding sound, in milliseconds from its start.
struct SpeechRun {
  qint64 m_fromMs = 0;
  qint64 m_toMs   = 0;
};

//! A word and the time span during which it is spoken.
struct TranscriptWord {
  qint64 m_fromMs = 0;
  qint64 m_toMs   = 0;
  QString m_text;
  //! First word of a phrase, as split by the engine
  bool m_startsPhrase = false;
};

//! A piece of text and the time span during which it is spoken.
struct TranscriptSegment {
  qint64 m_fromMs = 0;
  qint64 m_toMs   = 0;
  QString m_text;
};

//! A note covering the xsheet rows [m_row0, m_row1], both inclusive.
struct TranscriptNote {
  int m_row0 = 0;
  int m_row1 = 0;
  QString m_text;
};

//! How much text a single note holds.
enum class TranscriptSplit { Phrases = 0, ShortPhrases, Words };

//! Finds where sound is in 16 bit mono samples, telling it from the
//! background by loudness. Pauses too short to be a break between words are
//! bridged.
QList<SpeechRun> detectSpeech(const short *samples, int sampleCount,
                              int sampleRate);

//! Parses the JSON written by whisper.cpp (option -ojf). Returns false and
//! fills \b error when the data is not a whisper transcript. An empty list
//! with a true result means no speech was recognized.
bool parseWhisperJson(const QByteArray &json, QList<TranscriptWord> &words,
                      QString &error);

//! Moves the start of each word out of the pause preceding it, and lets the
//! last word before a pause last until the sound stops.
void snapWordsToSpeech(QList<TranscriptWord> &words,
                       const QList<SpeechRun> &speech);

//! Joins words into the pieces of text each note will hold.
QList<TranscriptSegment> groupWords(const QList<TranscriptWord> &words,
                                    TranscriptSplit split);

//! Maps segments to rows. Audio time 0 is the top of \b firstRow; a note
//! starts on the row containing its first instant and ends on the row
//! containing its last one. Notes never overlap: a segment starting on a row
//! already taken by the previous one is merged into it, otherwise the previous
//! note is cut short. Nothing is placed after \b lastRow.
QList<TranscriptNote> segmentsToNotes(QList<TranscriptSegment> segments,
                                      double fps, int firstRow, int lastRow);

#endif  // TRANSCRIPTALIGN_H
