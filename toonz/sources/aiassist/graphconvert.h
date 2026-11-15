#pragma once
#ifndef AIASSIST_GRAPHCONVERT_H
#define AIASSIST_GRAPHCONVERT_H

#include <QJsonObject>
#include <QString>

//! Converte um grafo do formato do EDITOR do ComfyUI para o formato de API.
//!
//! Por que isto existe. O painel manda o grafo para o editor em formato de API,
//! e o frontend do ComfyUI sabe importar isso sozinho (app.loadApiJson). Mas o
//! Save do editor grava no formato dele - nodes, links, widgets_values - e para
//! gerar o painel precisa de formato de API de volta. Nao ha conversao no
//! servidor nesta direcao, entao ela e feita aqui.
//!
//! O que torna a conversao nao-trivial: no formato de API cada entrada tem
//! nome, e no formato do editor os valores de widget sao um ARRAY POSICIONAL
//! sem nomes. Para reassociar nome e valor e preciso a ordem das entradas
//! declarada em /object_info - por isso objectInfo e parametro obrigatorio.
//!
//! A armadilha, medida e tratada: o editor insere widgets que NAO existem em
//! /object_info. O caso conhecido e control_after_generate, acrescentado logo
//! depois de um widget inteiro chamado seed ou noise_seed. Um KSampler declara
//! seis widgets e serializa sete valores. Mapear posicionalmente sem saber
//! disso desloca tudo depois do seed - steps viraria "randomize", cfg viraria
//! steps, e o grafo resultante RODARIA, gerando a imagem errada em silencio.
//!
//! Por isso a funcao compara o tamanho da sequencia esperada com o numero de
//! valores e FALHA quando divergem, em vez de mapear o que der. Se uma versao
//! futura do frontend acrescentar outro widget sintetico, o resultado e um erro
//! nomeando o no - nao um grafo silenciosamente errado.
namespace GraphConvert {

//! workflow: o JSON gravado pelo Save do editor (tem "nodes" e "links").
//! objectInfo: a resposta de GET /object_info, usada para a ordem das entradas.
//! apiOut: recebe o grafo em formato de API, com _meta.title preservado.
//! Devolve false e preenche errorOut quando algo impede uma conversao segura.
bool workflowToApi(const QJsonObject &workflow, const QJsonObject &objectInfo,
                   QJsonObject &apiOut, QString &errorOut);

//! A direcao inversa: formato de API para formato de editor.
//!
//! Por que ela e necessaria, apesar de o frontend saber importar formato de
//! API. Ele so sabe pelo caminho do botao Load, que passa por handleFile e
//! chama isApiJson antes de decidir. A barra lateral de Workflows usa
//! loadGraphData, que ASSUME formato de editor e nao valida - dar a ela um
//! grafo de API produz, em silencio, um grafo destrocado. Medido: um grafo de
//! 14 nos com seis marcadores virou 7 nos sem marcador nenhum.
//!
//! Como o painel nao tem como impedir o usuario de usar a barra lateral, a
//! unica forma segura e gravar no formato que ela espera.
//!
//! O que precisa ser inventado, porque o formato de API nao guarda: as posicoes
//! dos nos. Usa-se um layout em camadas por profundidade topologica - nao imita
//! o arranjo original, mas fica legivel e as ligacoes correm da esquerda para a
//! direita.
bool apiToWorkflow(const QJsonObject &api, const QJsonObject &objectInfo,
                   QJsonObject &workflowOut, QString &errorOut);

}  // namespace GraphConvert

#endif  // AIASSIST_GRAPHCONVERT_H
