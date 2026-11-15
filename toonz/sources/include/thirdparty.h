#pragma once

#ifndef THIRDPARTY_INCLUDED
#define THIRDPARTY_INCLUDED

#include "tcommon.h"

#include <QProcess>
#include <QString>
#include <QStringList>

#undef DVAPI
#ifdef TOONZLIB_EXPORTS
#define DVAPI DV_EXPORT_API
#else
#define DVAPI DV_IMPORT_API
#endif

namespace ThirdParty {

//-----------------------------------------------------------------------------

DVAPI void initialize();

//-----------------------------------------------------------------------------

DVAPI void getFFmpegVideoSupported(QStringList &exts);
DVAPI void getFFmpegAudioSupported(QStringList &exts);

DVAPI bool findFFmpeg(QString dir);
DVAPI bool checkFFmpeg();
DVAPI QString autodetectFFmpeg();

DVAPI QString getFFmpegDir();
DVAPI void setFFmpegDir(const QString &dir);
DVAPI int getFFmpegTimeout();
DVAPI void setFFmpegTimeout(int secs);

DVAPI void runFFmpeg(QProcess &process, const QStringList &arguments);
DVAPI void runFFprobe(QProcess &process, const QStringList &arguments);

DVAPI void runFFmpegAudio(QProcess &process, QString srcPath, QString dstPath,
                          int samplerate = 44100, int bpp = 16,
                          int channels = 2);
DVAPI bool readFFmpegAudio(QProcess &process, QByteArray &rawData);

//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
// ComfyUI interface
//
// Mesmo contrato do FFmpeg e do Rhubarb: um binario que o OpenToonz nao
// empacota, cujo caminho e do usuario. A diferenca e que aqui o "binario" e o
// interpretador Python embarcado do ComfyUI, e o que se localiza e a PASTA da
// instalacao - de onde saem tanto o python_embeded quanto o main.py.

DVAPI bool findComfyUI(QString dir);
DVAPI bool checkComfyUI();
DVAPI QString autodetectComfyUI();

DVAPI QString getComfyUIDir();
DVAPI void setComfyUIDir(const QString &dir);

//! Monta o comando de subida a partir da pasta instalada. Vazio quando a pasta
//! nao esta configurada ou nao contem o que se espera - o chamador deve tratar
//! isso como "peca o caminho ao usuario", nunca como erro tecnico.
DVAPI bool comfyUILaunchCommand(QString &programOut, QStringList &argumentsOut);

//-----------------------------------------------------------------------------

DVAPI bool findRhubarb(QString dir);
DVAPI bool checkRhubarb();
DVAPI QString autodetectRhubarb();

DVAPI QString getRhubarbDir();
DVAPI void setRhubarbDir(const QString &dir);
DVAPI int getRhubarbTimeout();
DVAPI void setRhubarbTimeout(int secs);

DVAPI void runRhubarb(QProcess &process, const QStringList &arguments);

//-----------------------------------------------------------------------------
// Whisper interface
//
// Same contract as FFmpeg and Rhubarb: whisper.cpp is not bundled, the user
// provides the folder holding its command line tool and a ggml model file.

DVAPI bool findWhisper(QString dir);
DVAPI bool checkWhisper();
DVAPI QString autodetectWhisper();

DVAPI QString getWhisperDir();
DVAPI void setWhisperDir(const QString &dir);
DVAPI QString getWhisperModel();
DVAPI void setWhisperModel(const QString &path);
DVAPI int getWhisperTimeout();
DVAPI void setWhisperTimeout(int secs);

DVAPI void runWhisper(QProcess &process, const QStringList &arguments);

//-----------------------------------------------------------------------------

// return  0 = No error
// return -1 = error code
// return -2 = timed out
DVAPI int waitAsyncProcess(const QProcess &process, int timeout);

//-----------------------------------------------------------------------------

}  // namespace ThirdParty

#endif
