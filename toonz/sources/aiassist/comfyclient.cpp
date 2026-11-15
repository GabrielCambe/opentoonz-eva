#include "comfyclient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

namespace {
const int kPollIntervalMs = 500;
const int kTimeoutMs      = 300000;  // 5 min
}  // namespace

//-----------------------------------------------------------------------------

ComfyClient::ComfyClient(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
    , m_pollTimer(new QTimer(this))
    , m_baseUrl(QStringLiteral("http://127.0.0.1:8188")) {
  m_pollTimer->setInterval(kPollIntervalMs);
  connect(m_pollTimer, &QTimer::timeout, this, &ComfyClient::pollHistory);
}

ComfyClient::~ComfyClient() {}

//-----------------------------------------------------------------------------

void ComfyClient::fail(const QString &message) {
  finish();
  emit failed(message);
}

void ComfyClient::finish() {
  ++m_generation;  // invalida respostas ainda em voo deste ciclo
  m_pollTimer->stop();
  m_busy = false;
  m_promptId.clear();
  m_elapsedMs = 0;
}

//-----------------------------------------------------------------------------

void ComfyClient::generate(const QJsonObject &graph,
                           const QString &outputNodeId) {
  if (m_busy) {
    emit status(tr("Busy; ignoring request."));
    return;
  }
  ++m_generation;
  m_busy         = true;
  m_outputNodeId = outputNodeId;
  m_elapsedMs    = 0;

  QJsonObject body;
  body.insert(QStringLiteral("prompt"), graph);
  body.insert(QStringLiteral("client_id"),
              QUuid::createUuid().toString(QUuid::WithoutBraces));

  QNetworkRequest req(QUrl(m_baseUrl + QStringLiteral("/prompt")));
  req.setHeader(QNetworkRequest::ContentTypeHeader,
                QStringLiteral("application/json"));

  emit status(tr("Submitting..."));
  QNetworkReply *reply =
      m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
  reply->setProperty("aiGeneration", m_generation);
  connect(reply, &QNetworkReply::finished, this,
          &ComfyClient::onSubmitFinished);
}

//-----------------------------------------------------------------------------

void ComfyClient::onSubmitFinished() {
  QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
  if (!reply) return;
  reply->deleteLater();
  // Resposta de um ciclo que ja nao vale (interrompido ou substituido).
  if (reply->property("aiGeneration").toULongLong() != m_generation) return;

  if (reply->error() != QNetworkReply::NoError) {
    const QVariant code =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
    if (code.isValid())
      // O servidor respondeu e recusou o grafo: o corpo diz qual no falhou.
      fail(tr("ComfyUI rejected the graph (HTTP %1): %2")
               .arg(code.toInt())
               .arg(QString::fromUtf8(reply->readAll().left(600))));
    else
      // Nao alcancou o servidor. Mostrar a URL, nao um spinner eterno.
      fail(tr("ComfyUI not found at %1 (%2)")
               .arg(m_baseUrl, reply->errorString()));
    return;
  }

  const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
  m_promptId            = obj.value(QStringLiteral("prompt_id")).toString();
  if (m_promptId.isEmpty()) {
    fail(tr("ComfyUI did not return a prompt_id."));
    return;
  }
  emit status(tr("Generating..."));
  m_pollTimer->start();
}

//-----------------------------------------------------------------------------

void ComfyClient::pollHistory() {
  m_elapsedMs += kPollIntervalMs;
  if (m_elapsedMs > kTimeoutMs) {
    fail(tr("No result for %1 after %2 s.")
             .arg(m_promptId)
             .arg(kTimeoutMs / 1000));
    return;
  }
  QNetworkReply *reply = m_nam->get(QNetworkRequest(
      QUrl(m_baseUrl + QStringLiteral("/history/") + m_promptId)));
  reply->setProperty("aiGeneration", m_generation);
  connect(reply, &QNetworkReply::finished, this,
          &ComfyClient::onHistoryFinished);
}

//-----------------------------------------------------------------------------

void ComfyClient::onHistoryFinished() {
  QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
  if (!reply) return;
  reply->deleteLater();
  // Resposta de um ciclo que ja nao vale (interrompido ou substituido).
  if (reply->property("aiGeneration").toULongLong() != m_generation) return;
  if (reply->error() != QNetworkReply::NoError) return;  // tenta de novo

  const QJsonObject hist  = QJsonDocument::fromJson(reply->readAll()).object();
  const QJsonObject entry = hist.value(m_promptId).toObject();
  if (entry.isEmpty()) return;

  const QJsonObject st = entry.value(QStringLiteral("status")).toObject();
  if (st.value(QStringLiteral("status_str")).toString() ==
      QStringLiteral("error")) {
    fail(tr("Execution failed: %1")
             .arg(QString::fromUtf8(
                 QJsonDocument(st).toJson(QJsonDocument::Compact).left(600))));
    return;
  }
  if (!st.value(QStringLiteral("completed")).toBool()) return;

  m_pollTimer->stop();

  const QJsonArray images = entry.value(QStringLiteral("outputs"))
                                .toObject()
                                .value(m_outputNodeId)
                                .toObject()
                                .value(QStringLiteral("images"))
                                .toArray();
  if (images.isEmpty()) {
    fail(tr("Node %1 produced no image. Check the template's AI_OUTPUT.")
             .arg(m_outputNodeId));
    return;
  }

  const QJsonObject ref = images.at(0).toObject();
  QUrlQuery q;
  q.addQueryItem(QStringLiteral("filename"),
                 ref.value(QStringLiteral("filename")).toString());
  q.addQueryItem(QStringLiteral("subfolder"),
                 ref.value(QStringLiteral("subfolder")).toString());
  q.addQueryItem(
      QStringLiteral("type"),
      ref.value(QStringLiteral("type")).toString(QStringLiteral("temp")));
  QUrl url(m_baseUrl + QStringLiteral("/view"));
  url.setQuery(q);

  emit status(tr("Downloading image..."));
  QNetworkReply *img = m_nam->get(QNetworkRequest(url));
  img->setProperty("aiGeneration", m_generation);
  connect(img, &QNetworkReply::finished, this, &ComfyClient::onImageFinished);
}

//-----------------------------------------------------------------------------

void ComfyClient::onImageFinished() {
  QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
  if (!reply) return;
  reply->deleteLater();
  // Resposta de um ciclo que ja nao vale (interrompido ou substituido).
  if (reply->property("aiGeneration").toULongLong() != m_generation) return;

  if (reply->error() != QNetworkReply::NoError) {
    fail(tr("Failed to download the image: %1").arg(reply->errorString()));
    return;
  }
  QImage image;
  if (!image.loadFromData(reply->readAll())) {
    fail(tr("ComfyUI returned data that is not a readable image."));
    return;
  }
  finish();
  emit status(tr("Done."));
  emit imageReady(image);
}

//-----------------------------------------------------------------------------

void ComfyClient::checkAlive() {
  // /system_stats e nao /prompt, apesar de /prompt ser mais barato (medido:
  // 1 ms e 37 B contra 25 ms e 598 B). A diferenca que importa nao e o custo, e
  // o que a resposta prova: /system_stats traz system.comfyui_version, entao
  // distingue "o ComfyUI esta nesta porta" de "alguma coisa atende nesta
  // porta". Sem essa distincao, um servidor qualquer ocupando a 8188 faria o
  // painel desistir de subir o ComfyUI e depois falhar ao gerar, sem explicar
  // por que. 25 ms e imperceptivel numa checagem que roda ao abrir o painel.
  //
  // GET, nunca POST: POST /prompt submete trabalho. Aqui so se pergunta.
  QNetworkRequest req(QUrl(m_baseUrl + QStringLiteral("/system_stats")));
  QNetworkReply *reply = m_nam->get(req);
  connect(reply, &QNetworkReply::finished, this, &ComfyClient::onAliveFinished);
}

//-----------------------------------------------------------------------------

void ComfyClient::onAliveFinished() {
  QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
  if (!reply) return;
  reply->deleteLater();

  if (reply->error() != QNetworkReply::NoError) {
    emit alive(false, QString());
    return;
  }

  // Responder 200 nao basta: qualquer servidor responde alguma coisa. O que
  // qualifica e o campo de versao estar no lugar esperado.
  const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
  const QString version = obj.value(QStringLiteral("system"))
                              .toObject()
                              .value(QStringLiteral("comfyui_version"))
                              .toString();
  emit alive(!version.isEmpty(), version);
}

//-----------------------------------------------------------------------------

void ComfyClient::fetchObjectInfo() {
  // Ja em maos: responde sem ir a rede. Sao ~200 KB por consulta, e a ida e
  // volta de grafo precisa disso toda vez que converte.
  if (!m_objectInfo.isEmpty()) {
    emit objectInfoReady(true, QString());
    return;
  }
  QNetworkRequest req(QUrl(m_baseUrl + QStringLiteral("/object_info")));
  QNetworkReply *reply = m_nam->get(req);
  connect(reply, &QNetworkReply::finished, this,
          &ComfyClient::onObjectInfoFinished);
}

//-----------------------------------------------------------------------------

void ComfyClient::onObjectInfoFinished() {
  QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
  if (!reply) return;
  reply->deleteLater();
  if (reply->error() != QNetworkReply::NoError) {
    emit objectInfoReady(false, reply->errorString());
    return;
  }
  m_objectInfo = QJsonDocument::fromJson(reply->readAll()).object();
  if (m_objectInfo.isEmpty()) {
    emit objectInfoReady(false, tr("ComfyUI returned no node definitions."));
    return;
  }
  emit objectInfoReady(true, QString());
}

//-----------------------------------------------------------------------------

//! O caminho vai codificado: a API espera "workflows%2F<nome>" como UM
//! segmento, nao dois. Mandar a barra crua faz o servidor procurar outra rota.
static QString workflowPath(const QString &name) {
  return QStringLiteral("/userdata/workflows%2F") + name;
}

void ComfyClient::storeWorkflow(const QString &name, const QJsonObject &graph) {
  // overwrite=true nao e opcional. Sem o parametro esta versao do ComfyUI
  // levanta KeyError: 'overwrite' e devolve 500 - erro que parece rejeicao do
  // conteudo e nao e. Ver app/user_manager.py:215.
  QNetworkRequest req(
      QUrl(m_baseUrl + workflowPath(name) + QStringLiteral("?overwrite=true")));
  req.setHeader(QNetworkRequest::ContentTypeHeader,
                QStringLiteral("application/json"));
  QNetworkReply *reply =
      m_nam->post(req, QJsonDocument(graph).toJson(QJsonDocument::Compact));
  connect(reply, &QNetworkReply::finished, this,
          &ComfyClient::onStoreWorkflowFinished);
}

//-----------------------------------------------------------------------------

void ComfyClient::onStoreWorkflowFinished() {
  QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
  if (!reply) return;
  reply->deleteLater();
  const bool ok = reply->error() == QNetworkReply::NoError;
  emit workflowStored(ok, ok ? QString() : reply->errorString());
}

//-----------------------------------------------------------------------------

void ComfyClient::fetchWorkflow(const QString &name) {
  QNetworkRequest req(QUrl(m_baseUrl + workflowPath(name)));
  QNetworkReply *reply = m_nam->get(req);
  connect(reply, &QNetworkReply::finished, this,
          &ComfyClient::onFetchWorkflowFinished);
}

//-----------------------------------------------------------------------------

void ComfyClient::onFetchWorkflowFinished() {
  QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
  if (!reply) return;
  reply->deleteLater();
  if (reply->error() != QNetworkReply::NoError) {
    emit workflowFetched(false, QJsonObject(), reply->errorString());
    return;
  }
  const QJsonObject wf = QJsonDocument::fromJson(reply->readAll()).object();
  if (wf.isEmpty()) {
    emit workflowFetched(false, QJsonObject(),
                         tr("ComfyUI returned an empty workflow."));
    return;
  }
  emit workflowFetched(true, wf, QString());
}

//-----------------------------------------------------------------------------

void ComfyClient::listWorkflows() {
  QNetworkRequest req(QUrl(
      m_baseUrl + QStringLiteral("/userdata?dir=workflows&full_info=true")));
  QNetworkReply *reply = m_nam->get(req);
  connect(reply, &QNetworkReply::finished, this,
          &ComfyClient::onListWorkflowsFinished);
}

//-----------------------------------------------------------------------------

void ComfyClient::onListWorkflowsFinished() {
  QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
  if (!reply) return;
  reply->deleteLater();
  if (reply->error() != QNetworkReply::NoError) {
    emit workflowsListed(false, QJsonArray(), reply->errorString());
    return;
  }
  emit workflowsListed(true, QJsonDocument::fromJson(reply->readAll()).array(),
                       QString());
}

//-----------------------------------------------------------------------------

void ComfyClient::interrupt() {
  if (!m_busy) return;
  QNetworkRequest req(QUrl(m_baseUrl + QStringLiteral("/interrupt")));
  req.setHeader(QNetworkRequest::ContentTypeHeader,
                QStringLiteral("application/json"));
  QNetworkReply *reply = m_nam->post(req, QByteArray("{}"));
  connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
  finish();
  emit status(tr("Interrupted."));
}
