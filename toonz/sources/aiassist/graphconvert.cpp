#include "graphconvert.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QObject>
#include <QSet>
#include <QStringList>

#include <algorithm>

namespace {

//! Um tipo de entrada e "de ligacao" quando o spec do /object_info o declara
//! com um nome de tipo do ComfyUI - MODEL, CLIP, IMAGE, CONDITIONING, LATENT...
//! Os tipos de widget sao os primitivos, ou uma lista (combo). A distincao e o
//! que separa "isto vem de outro no" de "isto e um valor digitado".
bool isWidgetSpec(const QJsonValue &spec) {
  if (!spec.isArray()) return false;
  const QJsonValue type = spec.toArray().at(0);
  // Combo: o primeiro elemento e a propria lista de opcoes.
  if (type.isArray()) return true;
  const QString t = type.toString();
  return t == QLatin1String("INT") || t == QLatin1String("FLOAT") ||
         t == QLatin1String("STRING") || t == QLatin1String("BOOLEAN");
}

//! O editor acrescenta um combo de controle logo apos um widget inteiro chamado
//! seed ou noise_seed. Nao esta em /object_info: e convencao do frontend, e
//! precisa ser espelhada aqui ou a contagem de valores nao fecha.
bool hasControlWidgetAfter(const QString &inputName, const QJsonValue &spec) {
  if (inputName != QLatin1String("seed") &&
      inputName != QLatin1String("noise_seed"))
    return false;
  return spec.isArray() &&
         spec.toArray().at(0).toString() == QLatin1String("INT");
}

//! Nomes das entradas de widget, na ordem declarada, pulando as que o usuario
//! converteu em ponto de conexao - essas passam a viver em node.inputs e nao
//! consomem valor posicional.
QStringList widgetSequence(const QJsonObject &classInfo,
                           const QSet<QString> &socketNames) {
  QStringList seq;
  const QJsonObject input = classInfo.value(QStringLiteral("input")).toObject();
  for (const QString &group :
       {QStringLiteral("required"), QStringLiteral("optional")}) {
    const QJsonObject g = input.value(group).toObject();
    // QJsonObject ordena as chaves alfabeticamente, o que destruiria a ordem
    // posicional. A ordem verdadeira vem de input_order quando o servidor a
    // publica; sem ela nao ha como converter com seguranca.
    const QJsonArray order = classInfo.value(QStringLiteral("input_order"))
                                 .toObject()
                                 .value(group)
                                 .toArray();
    for (const QJsonValue &nameVal : order) {
      const QString name = nameVal.toString();
      if (!g.contains(name)) continue;
      if (socketNames.contains(name)) continue;
      const QJsonValue spec = g.value(name);
      if (!isWidgetSpec(spec)) continue;
      seq << name;
      if (hasControlWidgetAfter(name, spec)) seq << QString();
    }
  }
  return seq;
}

//! Valor do control_after_generate quando o painel escreve o grafo. "fixed" e
//! nao "randomize": o painel controla a semente explicitamente, e deixar o
//! editor sortea-la a cada execucao tornaria o resultado irreprodutivel sem que
//! o usuario tivesse pedido.
const char *kControlValue = "fixed";

QStringList outputTypes(const QJsonObject &classInfo) {
  QStringList out;
  for (const QJsonValue &v :
       classInfo.value(QStringLiteral("output")).toArray())
    out << v.toString();
  return out;
}

QStringList outputNames(const QJsonObject &classInfo,
                        const QStringList &types) {
  QStringList out;
  const QJsonArray named =
      classInfo.value(QStringLiteral("output_name")).toArray();
  for (int i = 0; i < types.size(); ++i)
    out << (i < named.size() ? named.at(i).toString() : types.at(i));
  return out;
}

}  // namespace

namespace GraphConvert {

bool workflowToApi(const QJsonObject &workflow, const QJsonObject &objectInfo,
                   QJsonObject &apiOut, QString &errorOut) {
  const QJsonArray nodes = workflow.value(QStringLiteral("nodes")).toArray();
  if (nodes.isEmpty()) {
    errorOut = QObject::tr("This workflow has no nodes.");
    return false;
  }

  // links: [id, no de origem, saida de origem, no de destino, entrada de
  // destino, tipo]. Indexado por id para resolver as ligacoes de cada entrada.
  QHash<int, QPair<int, int>> linkSource;
  for (const QJsonValue &linkVal :
       workflow.value(QStringLiteral("links")).toArray()) {
    const QJsonArray l = linkVal.toArray();
    if (l.size() < 3) continue;
    linkSource.insert(l.at(0).toInt(),
                      qMakePair(l.at(1).toInt(), l.at(2).toInt()));
  }

  QJsonObject out;
  for (const QJsonValue &nodeVal : nodes) {
    const QJsonObject node = nodeVal.toObject();
    const QString type     = node.value(QStringLiteral("type")).toString();
    const int id           = node.value(QStringLiteral("id")).toInt();

    // Nos que so existem na tela nao viram no de execucao. Note e Reroute sao
    // os comuns; deixa-los passar produziria class_type que o servidor recusa.
    if (type == QLatin1String("Note") || type == QLatin1String("MarkdownNote"))
      continue;
    if (type == QLatin1String("Reroute")) {
      // Reroute nao tem equivalente em formato de API: ele reescreve o caminho
      // das ligacoes. Converte-lo exigiria costurar origem e destino atraves
      // dele. Recusar e melhor que produzir um grafo com um no fantasma.
      errorOut =
          QObject::tr(
              "This workflow uses a Reroute node (id %1), which has no "
              "equivalent "
              "in the API format. Remove it in ComfyUI and connect the nodes "
              "directly.")
              .arg(id);
      return false;
    }

    if (!objectInfo.contains(type)) {
      errorOut =
          QObject::tr(
              "Node %1 (id %2) is not installed on this ComfyUI server, so its "
              "inputs cannot be read.")
              .arg(type)
              .arg(id);
      return false;
    }

    QJsonObject inputs;
    QSet<QString> socketNames;
    for (const QJsonValue &inVal :
         node.value(QStringLiteral("inputs")).toArray()) {
      const QJsonObject in = inVal.toObject();
      const QString name   = in.value(QStringLiteral("name")).toString();
      socketNames.insert(name);
      const QJsonValue link = in.value(QStringLiteral("link"));
      if (link.isNull() || link.isUndefined()) continue;
      const auto it = linkSource.constFind(link.toInt());
      if (it == linkSource.constEnd()) continue;
      inputs.insert(name, QJsonArray{QString::number(it->first), it->second});
    }

    const QJsonObject classInfo = objectInfo.value(type).toObject();
    const QStringList seq       = widgetSequence(classInfo, socketNames);
    const QJsonArray values =
        node.value(QStringLiteral("widgets_values")).toArray();

    // A trava. Se a contagem nao fecha, alguma convencao do editor mudou e
    // qualquer mapeamento daqui em diante seria chute. Um grafo deslocado roda
    // e gera a imagem errada sem avisar - falhar alto e o comportamento certo.
    if (seq.size() != values.size()) {
      errorOut = QObject::tr(
                     "Could not read the values of node %1 (id %2): ComfyUI "
                     "reports %3 "
                     "input(s) but the saved workflow has %4 value(s). "
                     "Converting anyway "
                     "would silently shift the values.")
                     .arg(type)
                     .arg(id)
                     .arg(seq.size())
                     .arg(values.size());
      return false;
    }

    for (int i = 0; i < seq.size(); ++i) {
      if (seq.at(i).isEmpty()) continue;  // control_after_generate, descartado
      inputs.insert(seq.at(i), values.at(i));
    }

    QJsonObject apiNode;
    apiNode.insert(QStringLiteral("class_type"), type);
    apiNode.insert(QStringLiteral("inputs"), inputs);

    // O marcador. No formato do editor ele vem direto em node.title, entao nao
    // ha reconstrucao nem adivinhacao: o que o usuario ve na caixa do no e o
    // que o painel le. Um titulo ausente e legitimo - so os nos marcados
    // precisam de um.
    const QString title = node.value(QStringLiteral("title")).toString();
    if (!title.isEmpty()) {
      QJsonObject meta;
      meta.insert(QStringLiteral("title"), title);
      apiNode.insert(QStringLiteral("_meta"), meta);
    }

    out.insert(QString::number(id), apiNode);
  }

  if (out.isEmpty()) {
    errorOut = QObject::tr("This workflow has no executable nodes.");
    return false;
  }

  apiOut = out;
  return true;
}

//-----------------------------------------------------------------------------

bool apiToWorkflow(const QJsonObject &api, const QJsonObject &objectInfo,
                   QJsonObject &workflowOut, QString &errorOut) {
  if (api.isEmpty()) {
    errorOut = QObject::tr("This graph has no nodes.");
    return false;
  }

  // Primeira passada: para cada no, quais entradas sao ligacao. Precisa vir
  // antes de montar qualquer coisa, porque a mesma informacao decide o que e
  // socket e o que consome valor posicional de widget.
  QHash<QString, QSet<QString>> socketsByNode;
  for (auto it = api.begin(); it != api.end(); ++it) {
    const QJsonObject inputs =
        it.value().toObject().value(QStringLiteral("inputs")).toObject();
    QSet<QString> sockets;
    for (auto in = inputs.begin(); in != inputs.end(); ++in)
      if (in.value().isArray()) sockets.insert(in.key());
    socketsByNode.insert(it.key(), sockets);
  }

  // Profundidade topologica, para o layout em camadas: um no fica a direita de
  // todos os que o alimentam. O limite de passadas evita laco infinito caso um
  // ciclo apareca - o ComfyUI nao permite, mas depender disso seria descuido.
  QHash<QString, int> depth;
  for (auto it = api.begin(); it != api.end(); ++it) depth.insert(it.key(), 0);
  for (int pass = 0; pass < api.size(); ++pass) {
    bool changed = false;
    for (auto it = api.begin(); it != api.end(); ++it) {
      const QJsonObject inputs =
          it.value().toObject().value(QStringLiteral("inputs")).toObject();
      for (auto in = inputs.begin(); in != inputs.end(); ++in) {
        if (!in.value().isArray()) continue;
        const QString src = in.value().toArray().at(0).toString();
        if (!depth.contains(src)) continue;
        if (depth[it.key()] < depth[src] + 1) {
          depth[it.key()] = depth[src] + 1;
          changed         = true;
        }
      }
    }
    if (!changed) break;
  }

  QStringList ids;
  for (auto it = api.begin(); it != api.end(); ++it) ids << it.key();
  std::sort(ids.begin(), ids.end(), [](const QString &a, const QString &b) {
    return a.toInt() < b.toInt();
  });

  QJsonArray links;
  int nextLinkId = 1;
  int maxNodeId  = 0;
  QHash<int, int> usedInColumn;
  // As ligacoes que PARTEM de um no so se conhecem depois de percorrer as
  // entradas de todos os outros. Por isso os slots de saida ficam para a
  // segunda passada.
  QHash<QString, QHash<int, QJsonArray>> outLinks;
  QHash<QString, QJsonObject> built;

  for (const QString &id : ids) {
    const QJsonObject node = api.value(id).toObject();
    const QString type = node.value(QStringLiteral("class_type")).toString();
    if (!objectInfo.contains(type)) {
      errorOut = QObject::tr(
                     "Node %1 (id %2) is not installed on this ComfyUI server, "
                     "so its graph cannot be laid out.")
                     .arg(type, id);
      return false;
    }
    const QJsonObject classInfo = objectInfo.value(type).toObject();
    const QJsonObject apiInputs =
        node.value(QStringLiteral("inputs")).toObject();
    const QSet<QString> sockets = socketsByNode.value(id);
    const QJsonObject inputSpec =
        classInfo.value(QStringLiteral("input")).toObject();

    QJsonArray nodeInputs;
    // Sockets na ordem declarada, para o indice do slot de destino bater com a
    // posicao no array - e assim que o editor os liga.
    for (const QString &group :
         {QStringLiteral("required"), QStringLiteral("optional")}) {
      const QJsonArray order = classInfo.value(QStringLiteral("input_order"))
                                   .toObject()
                                   .value(group)
                                   .toArray();
      const QJsonObject g = inputSpec.value(group).toObject();
      for (const QJsonValue &nameVal : order) {
        const QString name = nameVal.toString();
        if (!sockets.contains(name)) continue;
        const QJsonArray ref = apiInputs.value(name).toArray();
        if (ref.size() < 2) continue;
        const int linkId       = nextLinkId++;
        const QString srcId    = ref.at(0).toString();
        const int srcSlot      = ref.at(1).toInt();
        const QString slotType = g.value(name).toArray().at(0).toString();

        QJsonObject in;
        in.insert(QStringLiteral("name"), name);
        in.insert(QStringLiteral("type"), slotType);
        in.insert(QStringLiteral("link"), linkId);
        nodeInputs.append(in);

        links.append(QJsonArray{linkId, srcId.toInt(), srcSlot, id.toInt(),
                                nodeInputs.size() - 1, slotType});
        outLinks[srcId][srcSlot].append(linkId);
      }
    }

    // Widgets pela MESMA sequencia da direcao inversa - inclusive o espaco do
    // control_after_generate. Reaproveitar widgetSequence e o que impede as
    // duas direcoes de divergirem com o tempo: se uma passar a contar errado,
    // a outra passa junto, e a trava de contagem acusa.
    QJsonArray widgetValues;
    for (const QString &name : widgetSequence(classInfo, sockets)) {
      if (name.isEmpty()) {
        widgetValues.append(QString::fromLatin1(kControlValue));
        continue;
      }
      widgetValues.append(apiInputs.value(name));
    }

    QJsonObject props;
    props.insert(QStringLiteral("Node name for S&R"), type);

    const int d   = depth.value(id, 0);
    const int row = usedInColumn[d]++;

    QJsonObject wfNode;
    wfNode.insert(QStringLiteral("id"), id.toInt());
    wfNode.insert(QStringLiteral("type"), type);
    wfNode.insert(QStringLiteral("pos"),
                  QJsonArray{80 + d * 400, 80 + row * 240});
    wfNode.insert(QStringLiteral("size"), QJsonArray{320, 120});
    wfNode.insert(QStringLiteral("flags"), QJsonObject());
    wfNode.insert(QStringLiteral("order"), built.size());
    wfNode.insert(QStringLiteral("mode"), 0);
    wfNode.insert(QStringLiteral("inputs"), nodeInputs);
    wfNode.insert(QStringLiteral("properties"), props);
    wfNode.insert(QStringLiteral("widgets_values"), widgetValues);

    const QString title = node.value(QStringLiteral("_meta"))
                              .toObject()
                              .value(QStringLiteral("title"))
                              .toString();
    if (!title.isEmpty()) wfNode.insert(QStringLiteral("title"), title);

    built.insert(id, wfNode);
    maxNodeId = qMax(maxNodeId, id.toInt());
  }

  QJsonArray nodes;
  for (const QString &id : ids) {
    QJsonObject wfNode = built.value(id);
    const QString type =
        api.value(id).toObject().value(QStringLiteral("class_type")).toString();
    const QJsonObject classInfo = objectInfo.value(type).toObject();
    const QStringList types     = outputTypes(classInfo);
    const QStringList names     = outputNames(classInfo, types);

    QJsonArray outputs;
    for (int slot = 0; slot < types.size(); ++slot) {
      QJsonObject o;
      o.insert(QStringLiteral("name"), names.at(slot));
      o.insert(QStringLiteral("type"), types.at(slot));
      const QJsonArray ls = outLinks.value(id).value(slot);
      // Saida sem ligacao guarda null, e nao lista vazia: e o que o editor
      // grava, e divergir aqui faria o grafo parecer editado sem ter sido.
      o.insert(QStringLiteral("links"),
               ls.isEmpty() ? QJsonValue() : QJsonValue(ls));
      o.insert(QStringLiteral("slot_index"), slot);
      outputs.append(o);
    }
    wfNode.insert(QStringLiteral("outputs"), outputs);
    nodes.append(wfNode);
  }

  QJsonObject wf;
  wf.insert(QStringLiteral("last_node_id"), maxNodeId);
  wf.insert(QStringLiteral("last_link_id"), nextLinkId - 1);
  wf.insert(QStringLiteral("nodes"), nodes);
  wf.insert(QStringLiteral("links"), links);
  wf.insert(QStringLiteral("groups"), QJsonArray());
  wf.insert(QStringLiteral("config"), QJsonObject());
  wf.insert(QStringLiteral("extra"), QJsonObject());
  wf.insert(QStringLiteral("version"), 0.4);
  workflowOut = wf;
  return true;
}

}  // namespace GraphConvert
