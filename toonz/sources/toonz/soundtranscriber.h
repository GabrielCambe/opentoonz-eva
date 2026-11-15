#pragma once

#ifndef SOUNDTRANSCRIBER_H
#define SOUNDTRANSCRIBER_H

#include "transcriptalign.h"

#include "toonz/txshcolumn.h"
#include "tfilepath.h"

#include <QList>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTimer>

#include <vector>

class TXsheet;

namespace DVGui {
class ProgressDialog;
}

//=============================================================================
// TranscribeOptions
//-----------------------------------------------------------------------------

struct TranscribeOptions {
  //! Spoken language as a whisper code ("en", "pt", ...), or "auto".
  QString m_language = "auto";
  //! How much text a single note holds.
  TranscriptSplit m_split = TranscriptSplit::Phrases;
  //! Model file to use. Empty takes the one set in Preferences.
  QString m_modelPath;
};

//=============================================================================
// SoundTranscriber
//
// Runs a local speech-to-text model (whisper.cpp) over sound columns and
// creates, next to each of them, a note level whose cells sit on the rows
// where the text is heard. Works asynchronously behind a modal progress
// dialog and deletes itself when done.
//-----------------------------------------------------------------------------

class SoundTranscriber final : public QObject {
  Q_OBJECT

  struct Job {
    TXshColumnP m_column;
    QString m_name;
    int m_firstRow = 0;
    int m_lastRow  = 0;
    QList<SpeechRun> m_speech;
    QList<TranscriptNote> m_notes;
  };

  TXsheet *m_xsh;
  TranscribeOptions m_options;
  std::vector<Job> m_jobs;
  int m_current;
  double m_fps;
  //! Name of the timestamp alignment preset matching the model, if any
  QString m_alignPreset;

  QProcess *m_process;
  QTimer m_timeout;
  DVGui::ProgressDialog *m_progressDialog;
  QString m_errorOutput;
  TFilePath m_wavPath, m_jsonPath;

public:
  SoundTranscriber(QObject *parent = nullptr);
  ~SoundTranscriber();

  //! Sound columns of the current column selection, else of the current cell
  //! selection, else the current column when it is a sound one.
  static std::vector<int> selectedSoundColumns();

  //! Starts transcribing the given columns of the current xsheet. When it
  //! cannot start it tells the user why, deletes itself and returns false.
  bool start(const std::vector<int> &columns, const TranscribeOptions &options);

private:
  void startNext();
  bool exportAudio(Job &job);
  bool retryWithoutAlignment();
  void createNoteColumns();
  void removeTempFiles();
  void fail(const QString &message);
  void finish();

private slots:
  void onErrorOutput();
  void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
  void onProcessError(QProcess::ProcessError error);
  void onCanceled();
  void onTimeout();
};

#endif  // SOUNDTRANSCRIBER_H
