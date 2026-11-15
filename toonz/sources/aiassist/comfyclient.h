#pragma once
#ifndef AIASSIST_COMFYCLIENT_H
#define AIASSIST_COMFYCLIENT_H

#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

//! Cliente HTTP minimo do ComfyUI.
//!
//! Ciclo: POST /prompt -> polling GET /history/<id> -> GET /view.
//! Nao gerencia o servidor e nao assume onde ele esta: a URL vem de fora.
//! Falha de conexao emite failed() com a URL na mensagem — nunca retry
//! silencioso.
class ComfyClient final : public QObject {
  Q_OBJECT

public:
  explicit ComfyClient(QObject *parent = nullptr);
  ~ComfyClient() override;

  void setBaseUrl(const QString &url) { m_baseUrl = url; }
  QString baseUrl() const { return m_baseUrl; }
  bool isBusy() const { return m_busy; }

  //! Submete o grafo. outputNodeId e o no marcado AI_OUTPUT.
  void generate(const QJsonObject &graph, const QString &outputNodeId);

  //! Cancela a execucao em voo no servidor.
  void interrupt();

  //! Pergunta ao servidor se ele esta vivo, sem efeito colateral. Assincrono
  //! como todo o resto: responde por alive(). Nao interfere no ciclo de
  //! geracao - nao mexe em m_busy nem em m_generation -, entao pode ser
  //! chamado a qualquer momento, inclusive durante uma geracao.
  void checkAlive();

  //! Busca /object_info e guarda. Sao ~200 KB, entao a segunda chamada nao vai
  //! a rede: sem o cache, cada ida e volta de grafo pagaria isso de novo.
  //! Responde por objectInfoReady(); se ja estiver em cache, responde na hora.
  void fetchObjectInfo();
  QJsonObject objectInfo() const { return m_objectInfo; }

  //! Grava um grafo na pasta de workflows do ComfyUI, de onde o editor o abre.
  void storeWorkflow(const QString &name, const QJsonObject &graph);
  //! Le de volta o workflow, no formato do editor.
  void fetchWorkflow(const QString &name);
  //! Lista os workflows com tamanho e data. E o que permite achar a edicao do
  //! usuario mesmo quando ele a salvou com outro nome - o que acontece sempre
  //! que ele abre o grafo pelo botao Load em vez da barra lateral.
  void listWorkflows();

signals:
  //! Resposta de checkAlive(). version vem do proprio servidor quando vivo, e
  //! e o que distingue "o ComfyUI esta ai" de "alguma coisa atende nesta
  //! porta" - a diferenca importa antes de decidir subir um segundo processo.
  void alive(bool isAlive, const QString &version);
  void objectInfoReady(bool ok, const QString &error);
  void workflowStored(bool ok, const QString &error);
  //! graph vem no formato do EDITOR, nao no de API. Converter e do chamador.
  void workflowFetched(bool ok, const QJsonObject &graph, const QString &error);
  void workflowsListed(bool ok, const QJsonArray &entries,
                       const QString &error);
  void status(const QString &message);
  void imageReady(const QImage &image);
  void failed(const QString &message);

private slots:
  void onSubmitFinished();
  void pollHistory();
  void onHistoryFinished();
  void onImageFinished();
  void onAliveFinished();
  void onObjectInfoFinished();
  void onStoreWorkflowFinished();
  void onFetchWorkflowFinished();
  void onListWorkflowsFinished();

private:
  void fail(const QString &message);
  void finish();

  QNetworkAccessManager *m_nam;
  QTimer *m_pollTimer;
  QString m_baseUrl;
  QJsonObject m_objectInfo;
  QString m_promptId;
  QString m_outputNodeId;
  int m_elapsedMs = 0;
  bool m_busy     = false;

  //! Contador de ciclo. Toda requisicao HTTP carrega o valor vigente na
  //! propriedade "aiGeneration"; os handlers descartam resposta cujo valor nao
  //! seja mais o atual. Sem isto, um /view em voo de um ciclo interrompido
  //! poderia entregar uma imagem velha por cima de uma nova - o resultado
  //! "voltando no tempo" na tela.
  quint64 m_generation = 0;
};

#endif  // AIASSIST_COMFYCLIENT_H
