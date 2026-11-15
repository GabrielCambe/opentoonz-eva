#include "thirdparty.h"

// TnzLib includes
#include "toonz/preferences.h"

// TnzCore includes
#include "tsystem.h"
#include "tmsgcore.h"

// QT includes
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QRegularExpression>
#include <QDir>
#include <QFile>

namespace ThirdParty {

//-----------------------------------------------------------------------------

void initialize() {
  // Auto detect FFmpeg
  if (!ThirdParty::checkFFmpeg()) {
    QString path = ThirdParty::autodetectFFmpeg();
    if (!path.isEmpty()) ThirdParty::setFFmpegDir(path);
  }

  // Auto detect Rhubarb
  if (!ThirdParty::checkRhubarb()) {
    QString path = ThirdParty::autodetectRhubarb();
    if (!path.isEmpty()) ThirdParty::setRhubarbDir(path);
  }

  // Auto detect Whisper
  if (!ThirdParty::checkWhisper()) {
    QString path = ThirdParty::autodetectWhisper();
    if (!path.isEmpty()) ThirdParty::setWhisperDir(path);
  }

  // Auto detect ComfyUI
  if (!ThirdParty::checkComfyUI()) {
    QString path = ThirdParty::autodetectComfyUI();
    if (!path.isEmpty()) ThirdParty::setComfyUIDir(path);
  }
}

//=============================================================================
// FFmpeg interface
//-----------------------------------------------------------------------------

#ifdef _WIN32
#define FFMPEG_EXE "/ffmpeg.exe"
#define FFPROBE_EXE "/ffprobe.exe"
#else
#define FFMPEG_EXE "/ffmpeg"
#define FFPROBE_EXE "/ffprobe"
#endif

//-----------------------------------------------------------------------------

void getFFmpegVideoSupported(QStringList &exts) {
  exts.append("gif");
  exts.append("mp4");
  exts.append("webm");
}

//-----------------------------------------------------------------------------

void getFFmpegAudioSupported(QStringList &exts) {
  exts.append("mp3");
  exts.append("ogg");
  exts.append("flac");
}

//-----------------------------------------------------------------------------

bool findFFmpeg(QString dir) {
  // Relative path
  if (dir.isEmpty() || dir.at(0) == ".") {
    dir = QCoreApplication::applicationDirPath() + "/" + dir;
  }

  // Check if both executables exist
  return TSystem::doesExistFileOrLevel(TFilePath(dir + FFMPEG_EXE)) &&
         TSystem::doesExistFileOrLevel(TFilePath(dir + FFPROBE_EXE));
}

//-----------------------------------------------------------------------------

bool checkFFmpeg() {
  // Path in preferences
  return findFFmpeg(Preferences::instance()->getFfmpegPath());
}

//-----------------------------------------------------------------------------

QString autodetectFFmpegViaPath() {
  QString command;
  QStringList arguments;

#ifdef _WIN32
  command = "where";
  arguments << "ffmpeg";
#else
  command = "which";
  arguments << "ffmpeg";
#endif

  QProcess process;
  process.start(command, arguments);

  if (!process.waitForFinished(3000)) {
    if (process.state() == QProcess::Running) {
      process.terminate();
      process.waitForFinished(500);
    }
    return "";
  }

  if (process.exitCode() != 0) {
    return "";
  }

  QString output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  QStringList paths =
      output.split(QRegularExpression("[\\n\\r]+"), Qt::SkipEmptyParts);

  if (!paths.isEmpty()) {
    QString fullPath = paths.first().trimmed();

    QString pathDir = QFileInfo(fullPath).dir().path();

    if (findFFmpeg(pathDir)) {
      return pathDir;
    }
  }

  return "";
}

QString autodetectFFmpeg() {
  QString dir = Preferences::instance()->getFfmpegPath();
  if (findFFmpeg(dir)) return dir;

  QString pathDir = autodetectFFmpegViaPath();
  if (!pathDir.isEmpty()) return pathDir;

  if (findFFmpeg(".")) return ".";
  if (findFFmpeg("./ffmpeg")) return "./ffmpeg";
  if (findFFmpeg("./ffmpeg/bin")) return "./ffmpeg/bin";
  if (findFFmpeg("./FFmpeg")) return "./FFmpeg";
  if (findFFmpeg("./FFmpeg/bin")) return "./FFmpeg/bin";

#ifndef _WIN32
  if (findFFmpeg("/usr/local/bin")) return "/usr/local/bin";
  if (findFFmpeg("/usr/bin")) return "/usr/bin";
  if (findFFmpeg("/bin")) return "/bin";
#endif

  return "";
}

//-----------------------------------------------------------------------------

QString getFFmpegDir() {
  return Preferences::instance()->getStringValue(ffmpegPath);
}

//-----------------------------------------------------------------------------

void setFFmpegDir(const QString &dir) {
  QString path = Preferences::instance()->getFfmpegPath();
  if (path != dir) Preferences::instance()->setValue(ffmpegPath, dir);
}

//-----------------------------------------------------------------------------

int getFFmpegTimeout() {
  return Preferences::instance()->getIntValue(ffmpegTimeout);
}

//-----------------------------------------------------------------------------

void setFFmpegTimeout(int secs) {
  int timeout = Preferences::instance()->getIntValue(ffmpegTimeout);
  if (secs != timeout) Preferences::instance()->setValue(ffmpegTimeout, secs);
}

//-----------------------------------------------------------------------------

void runFFmpeg(QProcess &process, const QStringList &arguments) {
  QString dir = Preferences::instance()->getFfmpegPath();
  if (dir.at(0) == '.')  // Relative path
    dir = QCoreApplication::applicationDirPath() + "/" + dir;

  process.start(dir + FFMPEG_EXE, arguments);
}

//-----------------------------------------------------------------------------

void runFFprobe(QProcess &process, const QStringList &arguments) {
  QString dir = Preferences::instance()->getFfmpegPath();
  if (dir.at(0) == '.')  // Relative path
    dir = QCoreApplication::applicationDirPath() + "/" + dir;

  process.start(dir + FFPROBE_EXE, arguments);
}

//-----------------------------------------------------------------------------

void runFFmpegAudio(QProcess &process, QString srcPath, QString dstPath,
                    int samplerate, int bpp, int channels) {
  QStringList args;
  args << "-y";
  args << "-i";
  args << srcPath;
  args << "-f";
  switch (bpp) {
  case 8:  // unsigned
    args << "u8";
    break;
  case 16:
    args << "s16le";
    break;
  case 24:
    args << "s24le";
    break;
  case 32:  // floating-point
    args << "f32le";
    break;
  default:
    return;
  }
  args << "-ac";
  args << QString::number(channels);
  args << "-ar";
  args << QString::number(samplerate);
  args << dstPath;

  ThirdParty::runFFmpeg(process, args);
}

//-----------------------------------------------------------------------------

bool readFFmpegAudio(QProcess &process, QByteArray &rawData) {
  if (!process.waitForStarted()) return false;
  if (!process.waitForFinished(30000)) return false;
  bool success = (process.exitCode() == 0);

  if (success) rawData = process.readAllStandardOutput();
  process.close();

  return success;
}

//=============================================================================
// Rhubarb interface
//-----------------------------------------------------------------------------

//=============================================================================
// ComfyUI interface
//-----------------------------------------------------------------------------

#ifdef _WIN32
#define COMFYUI_PYTHON "/python_embeded/python.exe"
#else
#define COMFYUI_PYTHON "/python_embeded/python"
#endif
#define COMFYUI_MAIN "/ComfyUI/main.py"

//-----------------------------------------------------------------------------

bool findComfyUI(QString dir) {
  // Ao contrario do FFmpeg e do Rhubarb, aqui nao basta um executavel: o que
  // sobe o servidor e o par interpretador + script. Uma pasta que tenha so um
  // dos dois nao serve, e aceita-la faria a falha aparecer so na hora de subir.
  if (dir.isEmpty()) return false;

  // Relative path
  if (dir.at(0) == '.') {
    dir = QCoreApplication::applicationDirPath() + "/" + dir;
  }

  return TSystem::doesExistFileOrLevel(TFilePath(dir + COMFYUI_PYTHON)) &&
         TSystem::doesExistFileOrLevel(TFilePath(dir + COMFYUI_MAIN));
}

//-----------------------------------------------------------------------------

bool checkComfyUI() {
  // Path in preferences
  return findComfyUI(Preferences::instance()->getComfyUIPath());
}

//-----------------------------------------------------------------------------

QString autodetectComfyUI() {
  QString dir = Preferences::instance()->getComfyUIPath();
  if (findComfyUI(dir)) return dir;

  if (findComfyUI(".")) return ".";
  if (findComfyUI("./ComfyUI")) return "./ComfyUI";

#ifdef _WIN32
  // O caminho da instalacao usada no desenvolvimento. Vale tentar porque o
  // acerto poupa a configuracao inteira, e o erro nao custa nada: findComfyUI
  // exige os dois arquivos, entao uma pasta parecida mas errada e recusada.
  if (findComfyUI("C:/ProgramData/CreatorSpaceFramework/ComfyUI"))
    return "C:/ProgramData/CreatorSpaceFramework/ComfyUI";
#endif

  return "";
}

//-----------------------------------------------------------------------------

QString getComfyUIDir() {
  return Preferences::instance()->getStringValue(comfyuiPath);
}

//-----------------------------------------------------------------------------

void setComfyUIDir(const QString &dir) {
  QString path = Preferences::instance()->getComfyUIPath();
  if (path != dir) Preferences::instance()->setValue(comfyuiPath, dir);
}

//-----------------------------------------------------------------------------

bool comfyUILaunchCommand(QString &programOut, QStringList &argumentsOut) {
  QString dir = Preferences::instance()->getComfyUIPath();
  if (!findComfyUI(dir)) return false;

  if (dir.at(0) == '.')  // Relative path
    dir = QCoreApplication::applicationDirPath() + "/" + dir;

  programOut = dir + COMFYUI_PYTHON;
  // -s isola o interpretador embarcado dos site-packages do usuario, que e como
  // a propria distribuicao portatil do ComfyUI se inicia. Sem isso um Python de
  // sistema instalado na maquina pode vazar para dentro do embarcado.
  argumentsOut = QStringList() << "-s" << (dir + COMFYUI_MAIN)
                               << "--windows-standalone-build";
  return true;
}

//=============================================================================
// Rhubarb interface
//-----------------------------------------------------------------------------

#ifdef _WIN32
#define RHUBARB_EXE "/rhubarb.exe"
#else
#define RHUBARB_EXE "/rhubarb"
#endif

//-----------------------------------------------------------------------------

bool findRhubarb(QString dir) {
  // Rhubarb executable

  // Relative path
  if (dir.isEmpty() || dir.at(0) == ".") {
    dir = QCoreApplication::applicationDirPath() + "/" + dir;
  }

  // Check if executable exist
  return TSystem::doesExistFileOrLevel(TFilePath(dir + RHUBARB_EXE));
}

//-----------------------------------------------------------------------------

bool checkRhubarb() {
  // Path in preferences
  return findRhubarb(Preferences::instance()->getRhubarbPath());
}

//-----------------------------------------------------------------------------

QString autodetectRhubarb() {
  QString dir = Preferences::instance()->getRhubarbPath();
  if (findRhubarb(dir)) return dir;

  if (findRhubarb(".")) return ".";
  if (findRhubarb("./rhubarb")) return "./rhubarb";
  if (findRhubarb("./rhubarb/bin")) return "./rhubarb/bin";
  if (findRhubarb("./Rhubarb-Lip-Sync")) return "./Rhubarb-Lip-Sync";

#ifndef _WIN32
  if (findRhubarb("/usr/local/bin")) return "/usr/local/bin";
  if (findRhubarb("/usr/bin")) return "/usr/bin";
  if (findRhubarb("/bin")) return "/bin";
#endif

  return "";
}

//-----------------------------------------------------------------------------

void runRhubarb(QProcess &process, const QStringList &arguments) {
  QString dir = Preferences::instance()->getRhubarbPath();
  if (dir.at(0) == '.')  // Relative path
    dir = QCoreApplication::applicationDirPath() + "/" + dir;

  process.start(dir + RHUBARB_EXE, arguments);
}

//-----------------------------------------------------------------------------

QString getRhubarbDir() {
  return Preferences::instance()->getStringValue(rhubarbPath);
}

//-----------------------------------------------------------------------------

void setRhubarbDir(const QString &dir) {
  QString path = Preferences::instance()->getRhubarbPath();
  if (path != dir) Preferences::instance()->setValue(rhubarbPath, dir);
}

//-----------------------------------------------------------------------------

int getRhubarbTimeout() {
  return Preferences::instance()->getIntValue(rhubarbTimeout);
}

//-----------------------------------------------------------------------------

void setRhubarbTimeout(int secs) {
  int timeout = Preferences ::instance()->getIntValue(rhubarbTimeout);
  if (secs != timeout) Preferences::instance()->setValue(rhubarbTimeout, secs);
}

//=============================================================================
// Whisper interface
//-----------------------------------------------------------------------------

namespace {

// whisper.cpp renamed its command line tool over time; newest name first.
QString whisperExecutable(QString dir) {
  static const char *names[] = {"whisper-cli", "whisper", "main"};

  if (dir.isEmpty()) return "";

  // Relative path
  if (dir.at(0) == ".") {
    dir = QCoreApplication::applicationDirPath() + "/" + dir;
  }

  for (const char *name : names) {
#ifdef _WIN32
    QString exe = dir + "/" + name + ".exe";
#else
    QString exe = dir + "/" + name;
#endif
    if (TSystem::doesExistFileOrLevel(TFilePath(exe))) return exe;
  }
  return "";
}

}  // namespace

//-----------------------------------------------------------------------------

bool findWhisper(QString dir) { return !whisperExecutable(dir).isEmpty(); }

//-----------------------------------------------------------------------------

bool checkWhisper() {
  // Path in preferences
  return findWhisper(Preferences::instance()->getWhisperPath());
}

//-----------------------------------------------------------------------------

QString autodetectWhisper() {
  QString dir = Preferences::instance()->getWhisperPath();
  if (findWhisper(dir)) return dir;

  if (findWhisper("./whisper")) return "./whisper";
  if (findWhisper("./whisper/bin")) return "./whisper/bin";
  if (findWhisper("./whisper.cpp")) return "./whisper.cpp";

#ifndef _WIN32
  if (QFile::exists("/usr/local/bin/whisper-cli")) return "/usr/local/bin";
  if (QFile::exists("/usr/bin/whisper-cli")) return "/usr/bin";
#endif

  return "";
}

//-----------------------------------------------------------------------------

void runWhisper(QProcess &process, const QStringList &arguments) {
  process.start(whisperExecutable(Preferences::instance()->getWhisperPath()),
                arguments);
}

//-----------------------------------------------------------------------------

QString getWhisperDir() {
  return Preferences::instance()->getStringValue(whisperPath);
}

//-----------------------------------------------------------------------------

void setWhisperDir(const QString &dir) {
  QString path = Preferences::instance()->getWhisperPath();
  if (path != dir) Preferences::instance()->setValue(whisperPath, dir);
}

//-----------------------------------------------------------------------------

QString getWhisperModel() {
  return Preferences::instance()->getStringValue(whisperModelPath);
}

//-----------------------------------------------------------------------------

void setWhisperModel(const QString &path) {
  QString model = Preferences::instance()->getWhisperModelPath();
  if (model != path) Preferences::instance()->setValue(whisperModelPath, path);
}

//-----------------------------------------------------------------------------

int getWhisperTimeout() {
  return Preferences::instance()->getIntValue(whisperTimeout);
}

//-----------------------------------------------------------------------------

void setWhisperTimeout(int secs) {
  int timeout = Preferences::instance()->getIntValue(whisperTimeout);
  if (secs != timeout) Preferences::instance()->setValue(whisperTimeout, secs);
}

//-----------------------------------------------------------------------------

int waitAsyncProcess(const QProcess &process, int timeout) {
  QEventLoop eloop;
  QTimer timer;
  timer.connect(&timer, &QTimer::timeout, &eloop, [&eloop] { eloop.exit(-2); });
  QMetaObject::Connection con1 = process.connect(
      &process, &QProcess::errorOccurred, &eloop, [&eloop] { eloop.exit(-1); });
  QMetaObject::Connection con2 = process.connect(
      &process,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      &eloop, &QEventLoop::quit);
  if (timeout >= 0) timer.start(timeout);

  int result = eloop.exec();
  process.disconnect(con1);
  process.disconnect(con2);

  return result;
}

//-----------------------------------------------------------------------------

}  // namespace ThirdParty
