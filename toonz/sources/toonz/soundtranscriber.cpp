

#include "soundtranscriber.h"

// Tnz6 includes
#include "tapp.h"
#include "cellselection.h"
#include "columnselection.h"
#include "historytypes.h"

// TnzQt includes
#include "toonzqt/dvdialog.h"
#include "toonzqt/selection.h"

// TnzLib includes
#include "toonz/toonzscene.h"
#include "toonz/txsheet.h"
#include "toonz/tscenehandle.h"
#include "toonz/txsheethandle.h"
#include "toonz/tcolumnhandle.h"
#include "toonz/txshcell.h"
#include "toonz/txshleveltypes.h"
#include "toonz/txshsoundcolumn.h"
#include "toonz/txshsoundtextcolumn.h"
#include "toonz/txshsoundtextlevel.h"
#include "toonz/tstageobject.h"
#include "toonz/sceneproperties.h"
#include "toonz/toonzfolders.h"
#include "toutputproperties.h"
#include "thirdparty.h"

// TnzCore includes
#include "tsound_io.h"
#include "tsop.h"
#include "tsystem.h"
#include "tundo.h"

// Qt includes
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMainWindow>
#include <QRegularExpression>

#include <algorithm>

namespace {

// One transcription at a time: the temporary files are shared.
bool s_running = false;

//=============================================================================
// TranscriptColumnUndo
//-----------------------------------------------------------------------------

class TranscriptColumnUndo final : public TUndo {
  TXshSoundTextColumnP m_column;
  int m_col;
  QString m_columnName;

public:
  TranscriptColumnUndo(TXshSoundTextColumn *column, int col, QString columnName)
      : m_column(column), m_col(col), m_columnName(columnName) {}

  void undo() const override {
    TApp *app    = TApp::instance();
    TXsheet *xsh = app->getCurrentXsheet()->getXsheet();
    xsh->removeColumn(m_col);
    app->getCurrentXsheet()->notifyXsheetChanged();
    app->getCurrentScene()->setDirtyFlag(true);
  }

  void redo() const override {
    TApp *app    = TApp::instance();
    TXsheet *xsh = app->getCurrentXsheet()->getXsheet();
    xsh->insertColumn(m_col, m_column.getPointer());

    TStageObject *obj = xsh->getStageObject(TStageObjectId::ColumnId(m_col));
    obj->setName(m_columnName.toStdString());

    app->getCurrentXsheet()->notifyXsheetChanged();
    app->getCurrentScene()->setDirtyFlag(true);
  }

  int getSize() const override { return sizeof(*this); }

  QString getHistoryString() override {
    return QObject::tr("Transcribe Sound Column  : %1").arg(m_columnName);
  }

  int getHistoryType() override { return HistoryType::Xsheet; }
};

//-----------------------------------------------------------------------------

// whisper.cpp can time each word precisely, but has to be told which model
// it is running. The name is read off the file, as the models are published
// (ggml-small.bin, ggml-large-v3-turbo-q5_0.bin, ...). Empty when unknown.
QString alignmentPreset(const QString &modelPath) {
  static const QStringList presets = {
      "tiny",     "tiny.en",  "base",     "base.en",
      "small",    "small.en", "medium",   "medium.en",
      "large.v1", "large.v2", "large.v3", "large.v3.turbo"};

  QString name = QFileInfo(modelPath).completeBaseName().toLower();
  if (name.startsWith("ggml-")) name.remove(0, 5);
  name.remove(QRegularExpression("-q\\d.*$"));  // quantization suffix
  name.replace("large-v", "large.v").replace("-turbo", ".turbo");
  return presets.contains(name) ? name : QString();
}

//-----------------------------------------------------------------------------

int findColumn(TXsheet *xsh, TXshColumn *column) {
  int count = xsh->getColumnCount();
  for (int c = 0; c < count; c++)
    if (xsh->getColumn(c) == column) return c;
  return -1;
}

}  // namespace

//=============================================================================
// SoundTranscriber
//-----------------------------------------------------------------------------

SoundTranscriber::SoundTranscriber(QObject *parent)
    : QObject(parent)
    , m_xsh(nullptr)
    , m_current(-1)
    , m_fps(24.0)
    , m_process(new QProcess(this))
    , m_progressDialog(nullptr) {
  m_timeout.setSingleShot(true);

  connect(m_process, &QProcess::readyReadStandardError, this,
          &SoundTranscriber::onErrorOutput);
  connect(m_process,
          QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          &SoundTranscriber::onProcessFinished);
  connect(m_process, &QProcess::errorOccurred, this,
          &SoundTranscriber::onProcessError);
  connect(&m_timeout, &QTimer::timeout, this, &SoundTranscriber::onTimeout);
}

//-----------------------------------------------------------------------------

SoundTranscriber::~SoundTranscriber() {
  if (m_process->state() != QProcess::NotRunning) {
    m_process->disconnect(this);
    m_process->kill();
    m_process->waitForFinished(1000);
  }
  removeTempFiles();
  if (m_progressDialog) m_progressDialog->deleteLater();
  if (m_current >= 0) s_running = false;
}

//-----------------------------------------------------------------------------

std::vector<int> SoundTranscriber::selectedSoundColumns() {
  TApp *app    = TApp::instance();
  TXsheet *xsh = app->getCurrentXsheet()->getXsheet();

  std::vector<int> candidates;
  TSelection *selection = TSelection::getCurrent();
  if (TColumnSelection *columnSelection =
          dynamic_cast<TColumnSelection *>(selection)) {
    candidates.assign(columnSelection->getIndices().begin(),
                      columnSelection->getIndices().end());
  } else if (TCellSelection *cellSelection =
                 dynamic_cast<TCellSelection *>(selection)) {
    if (!cellSelection->isEmpty()) {
      int r0, c0, r1, c1;
      cellSelection->getSelectedCells(r0, c0, r1, c1);
      for (int c = c0; c <= c1; c++) candidates.push_back(c);
    }
  }

  auto isSound = [xsh](int c) {
    TXshColumn *column = c >= 0 ? xsh->getColumn(c) : nullptr;
    return column && column->getSoundColumn() && !column->isEmpty();
  };

  std::vector<int> columns;
  for (int c : candidates)
    if (isSound(c)) columns.push_back(c);

  // The current column only stands in for a selection holding no sound.
  int current = app->getCurrentColumn()->getColumnIndex();
  if (columns.empty() && isSound(current)) columns.push_back(current);

  return columns;
}

//-----------------------------------------------------------------------------

bool SoundTranscriber::start(const std::vector<int> &columns,
                             const TranscribeOptions &options) {
  auto refuse = [this](const QString &message) {
    DVGui::warning(message);
    deleteLater();
    return false;
  };

  if (s_running) return refuse(tr("A transcription is already running."));

  if (!ThirdParty::checkWhisper())
    return refuse(
        tr("Whisper not found, please set the location in Preferences."));

  m_options = options;
  if (m_options.m_modelPath.isEmpty())
    m_options.m_modelPath = ThirdParty::getWhisperModel();
  if (m_options.m_modelPath.isEmpty() ||
      !QFileInfo(m_options.m_modelPath).isFile())
    return refuse(
        tr("Whisper model file not found, please set the location "
           "in Preferences."));

  m_alignPreset = alignmentPreset(m_options.m_modelPath);

  TApp *app         = TApp::instance();
  ToonzScene *scene = app->getCurrentScene()->getScene();
  m_xsh             = app->getCurrentXsheet()->getXsheet();
  m_fps = scene->getProperties()->getOutputProperties()->getFrameRate();

  for (int c : columns) {
    TXshColumn *column = m_xsh->getColumn(c);
    if (!column || !column->getSoundColumn() || column->isEmpty()) continue;

    Job job;
    job.m_column   = column;
    job.m_firstRow = column->getSoundColumn()->getFirstRow();
    job.m_lastRow  = column->getSoundColumn()->getMaxFrame();
    job.m_name     = QString::fromStdString(
            m_xsh->getStageObject(TStageObjectId::ColumnId(c))->getName());
    m_jobs.push_back(job);
  }
  if (m_jobs.empty())
    return refuse(tr("Please select a sound column holding audio."));

  QString cacheRoot = ToonzFolder::getCacheRootFolder().getQString();
  QDir(cacheRoot).mkpath("whisper");
  QString base = cacheRoot + "/whisper/transcribe_" +
                 QString::number(QCoreApplication::applicationPid());
  m_wavPath  = TFilePath(base + ".wav");
  m_jsonPath = TFilePath(base + ".json");

  m_progressDialog =
      new DVGui::ProgressDialog(tr("Transcribing audio..."), tr("Cancel"), 0,
                                100 * (int)m_jobs.size(), app->getMainWindow());
  m_progressDialog->setWindowFlag(Qt::WindowCloseButtonHint, false);
  m_progressDialog->setModal(true);
  connect(m_progressDialog, &DVGui::ProgressDialog::canceled, this,
          &SoundTranscriber::onCanceled);
  m_progressDialog->show();

  s_running = true;
  m_current = 0;
  startNext();
  return true;
}

//-----------------------------------------------------------------------------

void SoundTranscriber::startNext() {
  if (m_current >= (int)m_jobs.size()) {
    finish();
    return;
  }

  Job &job = m_jobs[m_current];
  if (m_jobs.size() > 1)
    m_progressDialog->setLabelText(tr("Transcribing %1 (%2 of %3)...")
                                       .arg(job.m_name)
                                       .arg(m_current + 1)
                                       .arg(m_jobs.size()));
  m_progressDialog->setValue(100 * m_current);

  removeTempFiles();
  if (!exportAudio(job)) {
    fail(tr("Unable to export the audio of %1.").arg(job.m_name));
    return;
  }

  // -of takes the output path without its extension
  QString outputBase = m_jsonPath.getQString();
  outputBase.chop(5);

  QStringList args;
  args << "-m" << m_options.m_modelPath << "-f" << m_wavPath.getQString()
       << "-ojf"
       << "-of" << outputBase << "-l" << m_options.m_language << "-pp";
  // The alignment does not work together with flash attention
  if (!m_alignPreset.isEmpty())
    args << "-nfa"
         << "-dtw" << m_alignPreset;

  m_errorOutput.clear();
  int timeout = ThirdParty::getWhisperTimeout();
  if (timeout > 0) m_timeout.start(timeout * 1000);

  ThirdParty::runWhisper(*m_process, args);
}

//-----------------------------------------------------------------------------

bool SoundTranscriber::exportAudio(Job &job) {
  try {
    TXshSoundColumn *soundColumn = job.m_column->getSoundColumn();
    // Starting the track on the first row makes audio time 0 that row.
    TSoundTrackP track =
        soundColumn->getOverallSoundTrack(job.m_firstRow, -1, m_fps);
    if (!track || track->getSampleCount() <= 0) return false;

    // What whisper expects
    track = TSop::convert(track, TSoundTrackFormat(16000, 16, 1, TSound::INT));
    TSoundTrackWriter::save(m_wavPath, track);

    job.m_speech = detectSpeech((const short *)track->getRawData(),
                                track->getSampleCount(), 16000);
  } catch (...) {
    return false;
  }
  return TSystem::doesExistFileOrLevel(m_wavPath);
}

//-----------------------------------------------------------------------------

void SoundTranscriber::onErrorOutput() {
  QString output = QString::fromUtf8(m_process->readAllStandardError());

  // Kept for the error message, should the process fail
  m_errorOutput = (m_errorOutput + output).right(2000);

  static const QRegularExpression progress("progress\\s*=\\s*(\\d+)%");
  QRegularExpressionMatchIterator it = progress.globalMatch(output);
  int percent                        = -1;
  while (it.hasNext()) percent = it.next().captured(1).toInt();
  if (percent >= 0)
    m_progressDialog->setValue(100 * m_current + std::min(percent, 100));
}

//-----------------------------------------------------------------------------

void SoundTranscriber::onProcessFinished(int exitCode,
                                         QProcess::ExitStatus exitStatus) {
  m_timeout.stop();

  // A crash is reported through onProcessError
  if (exitStatus == QProcess::CrashExit) return;

  onErrorOutput();
  if (exitCode != 0) {
    if (retryWithoutAlignment()) return;
    fail(tr("Whisper Processing Error:\n\n") +
         m_errorOutput.trimmed().right(600));
    return;
  }

  QFile file(m_jsonPath.getQString());
  if (!file.open(QIODevice::ReadOnly)) {
    fail(tr("Whisper produced no transcript."));
    return;
  }
  QByteArray json = file.readAll();
  file.close();

  QList<TranscriptWord> words;
  QString error;
  if (!parseWhisperJson(json, words, error)) {
    fail(tr("Unable to read the transcript: \n") + error);
    return;
  }

  Job &job = m_jobs[m_current];
  snapWordsToSpeech(words, job.m_speech);
  job.m_notes = segmentsToNotes(groupWords(words, m_options.m_split), m_fps,
                                job.m_firstRow, job.m_lastRow);

  m_current++;
  startNext();
}

//-----------------------------------------------------------------------------

// A model whose file name is misleading makes the alignment fail. The
// transcript is still worth having with the timing whisper gives by itself.
bool SoundTranscriber::retryWithoutAlignment() {
  if (m_alignPreset.isEmpty()) return false;
  m_alignPreset.clear();
  // Not from inside the signal telling the process ended
  QTimer::singleShot(0, this, &SoundTranscriber::startNext);
  return true;
}

//-----------------------------------------------------------------------------

void SoundTranscriber::onProcessError(QProcess::ProcessError error) {
  m_timeout.stop();
  if (error == QProcess::Crashed && retryWithoutAlignment()) return;

  QString message;
  switch (error) {
  case QProcess::FailedToStart:
    message = tr("Whisper failed to start. Check if the path is correct.");
    break;
  case QProcess::Crashed:
    message = tr("Whisper crashed during execution.");
    break;
  default:
    message = tr("Unknown error occurred with Whisper.");
  }
  fail(message);
}

//-----------------------------------------------------------------------------

void SoundTranscriber::onCanceled() {
  m_timeout.stop();
  m_process->disconnect(this);
  if (m_process->state() != QProcess::NotRunning) {
    m_process->kill();
    m_process->waitForFinished(2000);
  }
  deleteLater();
}

//-----------------------------------------------------------------------------

void SoundTranscriber::onTimeout() {
  int timeout = ThirdParty::getWhisperTimeout();
  m_process->disconnect(this);
  if (m_process->state() != QProcess::NotRunning) {
    m_process->kill();
    m_process->waitForFinished(2000);
  }
  fail(tr("Whisper process timed out after %1 seconds. The timeout can be "
          "changed in Preferences.")
           .arg(timeout));
}

//-----------------------------------------------------------------------------

void SoundTranscriber::fail(const QString &message) {
  m_timeout.stop();
  m_process->disconnect(this);
  m_progressDialog->hide();
  DVGui::warning(message);
  deleteLater();
}

//-----------------------------------------------------------------------------

void SoundTranscriber::finish() {
  m_progressDialog->hide();
  createNoteColumns();
  deleteLater();
}

//-----------------------------------------------------------------------------

void SoundTranscriber::createNoteColumns() {
  TApp *app = TApp::instance();
  if (app->getCurrentXsheet()->getXsheet() != m_xsh) {
    DVGui::warning(tr("The xsheet changed while transcribing."));
    return;
  }

  // Each note column goes right after its sound column. Working from the
  // rightmost one keeps the indices of the others valid.
  struct Target {
    int m_col;
    const Job *m_job;
  };
  std::vector<Target> targets;
  QStringList silent;
  for (const Job &job : m_jobs) {
    int col = findColumn(m_xsh, job.m_column.getPointer());
    if (col < 0) continue;
    if (job.m_notes.isEmpty()) {
      silent << job.m_name;
      continue;
    }
    targets.push_back({col, &job});
  }
  std::sort(targets.begin(), targets.end(),
            [](const Target &a, const Target &b) { return a.m_col > b.m_col; });

  if (!targets.empty()) {
    TUndoManager::manager()->beginBlock();
    for (const Target &target : targets) {
      TXshSoundTextColumn *noteColumn = new TXshSoundTextColumn();
      noteColumn->setXsheet(m_xsh);

      TXshSoundTextLevelP level = new TXshSoundTextLevel();
      level->setType(SND_TXT_XSHLEVEL);

      const QList<TranscriptNote> &notes = target.m_job->m_notes;
      for (int i = 0; i < notes.size(); i++) {
        level->setFrameText(i, notes[i].m_text);
        TXshCell cell(level.getPointer(), TFrameId(i + 1));
        for (int r = notes[i].m_row0; r <= notes[i].m_row1; r++)
          noteColumn->setCell(r, cell);
      }

      TranscriptColumnUndo *undo = new TranscriptColumnUndo(
          noteColumn, target.m_col + 1, target.m_job->m_name + "_text");
      undo->redo();
      TUndoManager::manager()->add(undo);
    }
    TUndoManager::manager()->endBlock();
  }

  if (!silent.isEmpty())
    DVGui::warning(tr("No speech was found in: %1").arg(silent.join(", ")));
}

//-----------------------------------------------------------------------------

void SoundTranscriber::removeTempFiles() {
  for (const TFilePath &path : {m_wavPath, m_jsonPath}) {
    if (path.isEmpty()) continue;
    try {
      if (TSystem::doesExistFileOrLevel(path)) TSystem::deleteFile(path);
    } catch (...) {
    }
  }
}
