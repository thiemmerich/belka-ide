#include "mcp/mcpserver.h"

#include "mcp/boardclient.h"
#include "protocol/protocol.h"

#include <QDateTime>
#include <QDir>
#include <QHash>
#include <QJsonDocument>
#include <QStringList>

#include <algorithm>

namespace belka::mcp {

namespace {

const QString kDefaultProtocolVersion = QStringLiteral("2025-06-18");
const QStringList kKnownProtocolVersions {QStringLiteral("2025-06-18"), QStringLiteral("2025-03-26")};
const QString kNotInTerminal = QStringLiteral("O MCP da Belka só funciona dentro de um terminal da Belka.");
const QStringList kColors {QStringLiteral("yellow"), QStringLiteral("blue"), QStringLiteral("green"),
                           QStringLiteral("pink"), QStringLiteral("gray")};
constexpr int kDefaultReadLines = 30;
constexpr int kMaxReadLines = 200;

QJsonObject response(const QJsonValue& id, const QJsonObject& result)
{
    return {{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), id}, {QStringLiteral("result"), result}};
}

QJsonObject rpcError(const QJsonValue& id, int code, const QString& message)
{
    return {{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
            {QStringLiteral("id"), id},
            {QStringLiteral("error"), QJsonObject {{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}}};
}

QJsonObject toolResult(const QString& text, bool isError)
{
    return {{QStringLiteral("content"), QJsonArray {QJsonObject {{QStringLiteral("type"), QStringLiteral("text")},
                                                                 {QStringLiteral("text"), text}}}},
            {QStringLiteral("isError"), isError}};
}

QJsonObject stringProp(const QString& description)
{
    return {{QStringLiteral("type"), QStringLiteral("string")}, {QStringLiteral("description"), description}};
}

QJsonObject boolProp(const QString& description)
{
    return {{QStringLiteral("type"), QStringLiteral("boolean")}, {QStringLiteral("description"), description}};
}

QJsonObject stringArrayProp(const QString& description)
{
    return {{QStringLiteral("type"), QStringLiteral("array")},
            {QStringLiteral("items"), QJsonObject {{QStringLiteral("type"), QStringLiteral("string")}}},
            {QStringLiteral("description"), description}};
}

QJsonObject intProp(const QString& description)
{
    return {{QStringLiteral("type"), QStringLiteral("integer")}, {QStringLiteral("description"), description}};
}

QString statusLabel(protocol::Status status)
{
    switch (status) {
    case protocol::Status::Idle:
        return QStringLiteral("ocioso");
    case protocol::Status::Working:
        return QStringLiteral("trabalhando");
    case protocol::Status::Blocked:
        return QStringLiteral("bloqueado");
    case protocol::Status::Done:
        return QStringLiteral("concluído");
    case protocol::Status::Unknown:
        break;
    }
    return QStringLiteral("desconhecido");
}

QString agentFailure(const QString& code, const QString& message)
{
    if (code == QLatin1String("agent_blocked")) {
        return QStringLiteral("O agente está num diálogo de permissão: quem responde é a pessoa.");
    }
    if (code == QLatin1String("agent_busy")) {
        return QStringLiteral("O agente está trabalhando: espere ele terminar.");
    }
    return message;
}

QJsonObject boardProp()
{
    return {{QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("enum"), QJsonArray {QStringLiteral("space"), QStringLiteral("general")}},
            {QStringLiteral("description"), QStringLiteral("Quadro: \"space\" (padrão, o quadro do próprio space) ou \"general\" (o quadro Geral, só se o terminal tiver permissão).")}};
}

QJsonObject colorProp()
{
    QJsonArray values;
    for (const QString& color : kColors) {
        values.append(color);
    }
    return {{QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("enum"), values},
            {QStringLiteral("description"), QStringLiteral("Cor do post-it.")}};
}

QJsonObject tool(const QString& name, const QString& description, QJsonObject properties, const QJsonArray& required)
{
    return {{QStringLiteral("name"), name},
            {QStringLiteral("description"), description},
            {QStringLiteral("inputSchema"), QJsonObject {{QStringLiteral("type"), QStringLiteral("object")},
                                                         {QStringLiteral("properties"), properties},
                                                         {QStringLiteral("required"), required}}}};
}

QString requiredString(const QJsonObject& args, const QString& key, QString* error)
{
    const QString value = args.value(key).toString().trimmed();
    if (value.isEmpty()) {
        *error = QStringLiteral("%1 é obrigatório").arg(key);
    }
    return value;
}

QStringList stringList(const QJsonObject& args, const QString& key)
{
    QStringList values;
    for (const QJsonValue& item : args.value(key).toArray()) {
        if (item.isString()) {
            values.append(item.toString());
        }
    }
    return values;
}

void copyOptional(const QJsonObject& args, const QString& key, QJsonObject* params)
{
    if (args.contains(key)) {
        params->insert(key, args.value(key));
    }
}

QString absoluteWorktreePath(const QString& path)
{
    return QDir::cleanPath(QDir::current().absoluteFilePath(path));
}

QString ageText(const QString& createdAt)
{
    const QDateTime created = QDateTime::fromString(createdAt, Qt::ISODate);
    if (!created.isValid()) {
        return {};
    }
    const qint64 minutes = created.secsTo(QDateTime::currentDateTimeUtc()) / 60;
    if (minutes < 1) {
        return QStringLiteral("agora");
    }
    if (minutes < 60) {
        return QStringLiteral("há %1 min").arg(minutes);
    }
    if (minutes < 60 * 24) {
        return QStringLiteral("há %1 h").arg(minutes / 60);
    }
    return QStringLiteral("há %1 d").arg(minutes / (60 * 24));
}

QJsonObject notePatch(const QJsonObject& args)
{
    QJsonObject params;
    for (const QString& key : {QStringLiteral("title"), QStringLiteral("body"), QStringLiteral("color")}) {
        copyOptional(args, key, &params);
    }
    for (const QString& key : {QStringLiteral("tags"), QStringLiteral("links")}) {
        if (args.contains(key)) {
            params.insert(key, QJsonArray::fromStringList(stringList(args, key)));
        }
    }
    return params;
}

}

struct McpServer::Actors {
    QHash<QString, QString> names;
    QString self;

    QString name(const QString& id) const
    {
        const QString label = names.value(id, id);
        return id == self ? label + QStringLiteral(" (você)") : label;
    }

    QString author(const QString& id) const
    {
        return id == QLatin1String("user") ? QStringLiteral("pessoa") : name(id);
    }

    QString assignee(const QString& id) const
    {
        return id.isEmpty() ? QStringLiteral("ninguém") : name(id);
    }
};

McpServer::McpServer(BoardClient* board, QString version)
    : m_board(board)
    , m_version(std::move(version))
{
}

std::optional<QJsonObject> McpServer::handleLine(const QByteArray& line)
{
    const QJsonDocument document = QJsonDocument::fromJson(line);
    if (!document.isObject()) {
        return rpcError(QJsonValue(), -32700, QStringLiteral("JSON inválido"));
    }
    const QJsonObject message = document.object();
    const QString method = message.value(QStringLiteral("method")).toString();
    const bool isNotification = !message.contains(QStringLiteral("id"));
    const QJsonValue id = message.value(QStringLiteral("id"));
    const QJsonObject params = message.value(QStringLiteral("params")).toObject();

    if (isNotification) {
        return std::nullopt;
    }
    if (method == QLatin1String("initialize")) {
        return initialize(id, params);
    }
    if (method == QLatin1String("ping")) {
        return response(id, {});
    }
    if (method == QLatin1String("tools/list")) {
        return toolsList(id);
    }
    if (method == QLatin1String("tools/call")) {
        return callTool(id, params);
    }
    return rpcError(id, -32601, QStringLiteral("método desconhecido: %1").arg(method));
}

QJsonObject McpServer::initialize(const QJsonValue& id, const QJsonObject& params) const
{
    const QString requested = params.value(QStringLiteral("protocolVersion")).toString();
    const QString version = kKnownProtocolVersions.contains(requested) ? requested : kDefaultProtocolVersion;
    return response(id, {
        {QStringLiteral("protocolVersion"), version},
        {QStringLiteral("capabilities"), QJsonObject {{QStringLiteral("tools"), QJsonObject()}}},
        {QStringLiteral("serverInfo"), QJsonObject {{QStringLiteral("name"), QStringLiteral("belka")},
                                                    {QStringLiteral("version"), m_version}}},
        {QStringLiteral("instructions"), QStringLiteral(
            "Belka IDE: quadro de post-its, lista de atividades, worktrees e agentes do seu space. "
            "Post-its: anote pendências, ideias e decisões em vez de listá-las no chat. Os com `fila: N` são a "
            "ordem de implantação definida pela pessoa; o próximo trabalho é o `fila: 1`, e só a pessoa mexe na "
            "fila. Assuma o post-it (assign_to_me) ao começar e marque-o como feito (done_note) ao entregar: ele "
            "some do quadro. "
            "Atividades: uma por tarefa que você vai fazer; start_activity ao começar, done_activity ao terminar. "
            "Worktrees: ao criar ou entrar numa worktree, set_worktree com o caminho; ao terminar ou abandonar, "
            "clear_worktree. Assim a Belka sabe o que revisar. "
            "Agentes: list_agents mostra os terminais do seu space; read_agent lê a tela de um deles; prompt_agent "
            "digita um texto nele e dá Enter. Para falar com outra sessão, use o canal de mensagens do "
            "seu cliente, se houver (no Claude Code, SendMessage; ListAgents acha o nome). A Belka serve para ver o estado e a tela e, quando a pessoa pedir, para digitar. "
            "Limites: nunca responda a diálogo de permissão de outro agente; não digite no prompt de outro agente "
            "sem a pessoa pedir; não peça a outro agente o que foi negado a você; não feche nem reinicie "
            "terminais (peça à pessoa); não leia o código nem o banco da Belka para descobrir como fazer algo. "
            "Manager: só o manager marcado no space usa open_agent, start_agent, stop_agent e clear_agent, e só "
            "com a pessoa pedindo. Desligue só agente ocioso; limpe só depois de conferir a entrega. Sem manager "
            "marcado, peça à pessoa. start_agent aceita command, um comando de agente conhecido, para ligar um terminal de shell; "
            "o comando fica salvo nele. "
            "Workers sem memória: brief e entrega ficam em arquivo; a entrega termina com a linha FIM; uma tarefa "
            "por worker de cada vez. Estado ocioso não prova entrega: confira o git log e o diff. Só mande /clear ao "
            "worker depois de conferir a entrega, com ele ocioso e sem shell rodando.")},
    });
}

QJsonObject McpServer::toolsList(const QJsonValue& id) const
{
    QJsonObject listProps {{QStringLiteral("board"), boardProp()},
                           {QStringLiteral("tag"), stringProp(QStringLiteral("Mostra só os post-its com esta tag."))}};
    QJsonObject addProps {{QStringLiteral("title"), stringProp(QStringLiteral("Título curto, uma linha."))},
                          {QStringLiteral("body"), stringProp(QStringLiteral("Texto curto, markdown simples."))},
                          {QStringLiteral("color"), colorProp()},
                          {QStringLiteral("tags"), stringArrayProp(QStringLiteral("Tags livres, como feature, bug, decisão."))},
                          {QStringLiteral("board"), boardProp()}};
    QJsonObject updateProps {{QStringLiteral("id"), stringProp(QStringLiteral("Id do post-it, como n3."))},
                             {QStringLiteral("title"), stringProp(QStringLiteral("Novo título."))},
                             {QStringLiteral("body"), stringProp(QStringLiteral("Novo texto."))},
                             {QStringLiteral("color"), colorProp()},
                             {QStringLiteral("tags"), stringArrayProp(QStringLiteral("Substitui as tags."))},
                             {QStringLiteral("links"), stringArrayProp(QStringLiteral("Substitui os links: caminho de doc, worktree ou URL de PR."))},
                             {QStringLiteral("board"), boardProp()}};
    QJsonObject idProps {{QStringLiteral("id"), stringProp(QStringLiteral("Id do post-it, como n3."))},
                         {QStringLiteral("board"), boardProp()}};
    QJsonObject activityAddProps {{QStringLiteral("text"), stringProp(QStringLiteral("Texto curto da tarefa que você vai fazer."))},
                                  {QStringLiteral("current"), boolProp(QStringLiteral("Marca a atividade como atual já ao criar."))}};
    QJsonObject activityIdProps {{QStringLiteral("id"), stringProp(QStringLiteral("Id da atividade, como a3."))}};
    QJsonObject worktreeSetProps {{QStringLiteral("path"), stringProp(QStringLiteral("Pasta da worktree. Caminho relativo é resolvido pela pasta atual do seu terminal."))},
                                  {QStringLiteral("base"), stringProp(QStringLiteral("Branch base da revisão, como main. Vazio: a Belka descobre a base sozinha."))}};
    QJsonObject worktreePathProps {{QStringLiteral("path"), stringProp(QStringLiteral("Pasta da worktree a tirar da revisão."))}};
    QJsonObject agentNameProps {{QStringLiteral("name"), stringProp(QStringLiteral("Nome do terminal, como agent-belka-worker1, ou o id que list_agents mostra."))}};
    QJsonObject startAgentProps {{QStringLiteral("name"), stringProp(QStringLiteral("Nome do terminal, como agent-belka-worker1, ou o id que list_agents mostra."))},
                                 {QStringLiteral("command"), stringProp(QStringLiteral("Comando do agente para um terminal de shell, como `claude --model haiku`. Fica salvo no terminal; depois basta `start_agent` com o nome."))}};
    QJsonObject readAgentProps {{QStringLiteral("name"), stringProp(QStringLiteral("Nome do terminal, como agent-belka-worker1, ou o id que list_agents mostra."))},
                                {QStringLiteral("lines"), intProp(QStringLiteral("Quantas linhas da tela, de 1 a 200. Padrão: 30."))}};
    QJsonObject promptAgentProps {{QStringLiteral("name"), stringProp(QStringLiteral("Nome do terminal, como agent-belka-worker1, ou o id que list_agents mostra."))},
                                  {QStringLiteral("text"), stringProp(QStringLiteral("Texto a digitar; a Belka dá Enter."))}};
    QJsonObject openAgentProps {{QStringLiteral("name"), stringProp(QStringLiteral("Nome do novo terminal, como agent-belka-worker2."))},
                                {QStringLiteral("cwd"), stringProp(QStringLiteral("Pasta de trabalho. Vazio: a pasta do space."))},
                                {QStringLiteral("command"), stringArrayProp(QStringLiteral("Comando e argumentos. Vazio: claude."))}};

    QJsonArray tools;
    tools.append(tool(QStringLiteral("list_notes"),
        QStringLiteral("Lista os post-its do quadro, um por linha: [id] título · fila: N · tags · responsável: nome · autor: nome. Os priorizados vêm primeiro, na ordem da fila: `fila: N` é a ordem de implantação definida pela pessoa, e o `fila: 1` é o próximo trabalho. Só a pessoa mexe na fila; não há ferramenta para isso. Quem é \"pessoa\" foi criado pela pessoa; \"(você)\" é o seu terminal. Use para ver o que já está anotado antes de criar um post-it repetido."),
        listProps, {}));
    tools.append(tool(QStringLiteral("add_note"),
        QStringLiteral("Cria um post-it. Use para anotar uma pendência, ideia ou decisão que não cabe agora, em vez de listá-la no chat."),
        addProps, QJsonArray {QStringLiteral("title")}));
    tools.append(tool(QStringLiteral("update_note"),
        QStringLiteral("Altera título, texto, cor, tags ou links de um post-it existente."),
        updateProps, QJsonArray {QStringLiteral("id")}));
    tools.append(tool(QStringLiteral("done_note"),
        QStringLiteral("Marca o post-it como feito. Ele é removido do quadro; use ao entregar o que o post-it descrevia."),
        idProps, QJsonArray {QStringLiteral("id")}));
    tools.append(tool(QStringLiteral("assign_to_me"),
        QStringLiteral("Assume o post-it como responsável. Use ao começar a trabalhar nele, para que a pessoa veja quem está nele."),
        idProps, QJsonArray {QStringLiteral("id")}));
    tools.append(tool(QStringLiteral("list_activities"),
        QStringLiteral("Lista as atividades da sua lista, uma por linha: [id] texto · atual · há N min. Use para ver o que já está na lista antes de criar outra atividade."),
        {}, {}));
    tools.append(tool(QStringLiteral("add_activity"),
        QStringLiteral("Adiciona uma atividade à sua lista. Mantenha a lista em dia: uma atividade por tarefa que você vai fazer. Use current=true se já começou essa tarefa."),
        activityAddProps, QJsonArray {QStringLiteral("text")}));
    tools.append(tool(QStringLiteral("start_activity"),
        QStringLiteral("Marca a atividade como atual e desmarca a anterior. Use ao começar a tarefa."),
        activityIdProps, QJsonArray {QStringLiteral("id")}));
    tools.append(tool(QStringLiteral("done_activity"),
        QStringLiteral("Conclui a atividade e a remove da lista. Use ao terminar a tarefa."),
        activityIdProps, QJsonArray {QStringLiteral("id")}));
    tools.append(tool(QStringLiteral("set_worktree"),
        QStringLiteral("Informa à Belka a worktree em que você está trabalhando, para ela mostrar as alterações dela na revisão. Use ao criar ou entrar numa worktree para trabalhar. Pode haver mais de uma."),
        worktreeSetProps, QJsonArray {QStringLiteral("path")}));
    tools.append(tool(QStringLiteral("clear_worktree"),
        QStringLiteral("Tira uma worktree da revisão. Use ao terminar ou abandonar a worktree."),
        worktreePathProps, QJsonArray {QStringLiteral("path")}));
    tools.append(tool(QStringLiteral("list_worktrees"),
        QStringLiteral("Lista as worktrees informadas pelo seu terminal, uma por linha: caminho · base: <base ou automática>."),
        {}, {}));
    tools.append(tool(QStringLiteral("list_agents"),
        QStringLiteral("Lista os terminais do seu space, um por linha: [id] nome · estado · agente · vivo ou parado. Marca \"(você)\" no seu."),
        {}, {}));
    tools.append(tool(QStringLiteral("read_agent"),
        QStringLiteral("Mostra as últimas linhas da tela de um terminal do seu space, sem cor."),
        readAgentProps, QJsonArray {QStringLiteral("name")}));
    tools.append(tool(QStringLiteral("prompt_agent"),
        QStringLiteral("Digita um texto no terminal de um agente do seu space e dá Enter. Recusado se o agente estiver num diálogo de permissão."),
        promptAgentProps, QJsonArray {QStringLiteral("name"), QStringLiteral("text")}));
    tools.append(tool(QStringLiteral("open_agent"),
        QStringLiteral("Abre um terminal novo com um agente no space. Só o manager do space pode usar."),
        openAgentProps, QJsonArray {QStringLiteral("name")}));
    tools.append(tool(QStringLiteral("start_agent"),
        QStringLiteral("Liga o agente de um terminal parado ou sem agente rodando. Só o manager do space pode usar."),
        startAgentProps, QJsonArray {QStringLiteral("name")}));
    tools.append(tool(QStringLiteral("stop_agent"),
        QStringLiteral("Encerra o agente ocioso de um terminal com /exit. Só o manager do space pode usar, e só quando a pessoa pedir."),
        agentNameProps, QJsonArray {QStringLiteral("name")}));
    tools.append(tool(QStringLiteral("clear_agent"),
        QStringLiteral("Manda /clear ao agente ocioso de um terminal, para ele começar a próxima tarefa sem contexto. Só o manager do space pode usar, depois de conferir a entrega."),
        agentNameProps, QJsonArray {QStringLiteral("name")}));
    return response(id, {{QStringLiteral("tools"), tools}});
}

QJsonObject McpServer::callTool(const QJsonValue& id, const QJsonObject& params)
{
    if (!m_board->identified()) {
        return response(id, toolResult(kNotInTerminal, true));
    }
    const QString name = params.value(QStringLiteral("name")).toString();
    const QJsonObject args = params.value(QStringLiteral("arguments")).toObject();
    QString text;
    bool isError = false;
    dispatchTool(name, args, actors(), &text, &isError);
    return response(id, toolResult(text, isError));
}

void McpServer::dispatchTool(const QString& name, const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const
{
    QString error;
    const QString board = boardFor(args, &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    if (name == QLatin1String("list_notes")) {
        listNotes(board, args, actors, text, isError);
    } else if (name == QLatin1String("add_note")) {
        addNote(board, args, actors, text, isError);
    } else if (name == QLatin1String("update_note")) {
        updateNote(args, actors, text, isError);
    } else if (name == QLatin1String("done_note")) {
        doneNote(args, text, isError);
    } else if (name == QLatin1String("assign_to_me")) {
        assignToMe(args, actors, text, isError);
    } else if (name == QLatin1String("list_activities")) {
        listActivities(text, isError);
    } else if (name == QLatin1String("add_activity")) {
        addActivity(args, text, isError);
    } else if (name == QLatin1String("start_activity")) {
        startActivity(args, text, isError);
    } else if (name == QLatin1String("done_activity")) {
        doneActivity(args, text, isError);
    } else if (name == QLatin1String("set_worktree")) {
        setWorktree(args, text, isError);
    } else if (name == QLatin1String("clear_worktree")) {
        clearWorktree(args, text, isError);
    } else if (name == QLatin1String("list_worktrees")) {
        listWorktrees(text, isError);
    } else if (name == QLatin1String("list_agents")) {
        listAgents(text, isError);
    } else if (name == QLatin1String("read_agent")) {
        readAgent(args, text, isError);
    } else if (name == QLatin1String("prompt_agent")) {
        promptAgent(args, text, isError);
    } else if (name == QLatin1String("open_agent")) {
        openAgent(args, text, isError);
    } else if (name == QLatin1String("start_agent")) {
        startAgent(args, text, isError);
    } else if (name == QLatin1String("stop_agent")) {
        stopAgent(args, text, isError);
    } else if (name == QLatin1String("clear_agent")) {
        clearAgent(args, text, isError);
    } else {
        fail(text, isError, QStringLiteral("ferramenta desconhecida: %1").arg(name));
    }
}

void McpServer::listNotes(const QString& board, const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const
{
    const BoardClient::Reply reply = m_board->request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), board}});
    if (!reply.ok) {
        fail(text, isError, reply.errorMessage);
        return;
    }
    const QString tag = args.value(QStringLiteral("tag")).toString();
    QList<protocol::Note> notes;
    for (const QJsonValue& value : reply.result.value(QStringLiteral("notes")).toArray()) {
        const std::optional<protocol::Note> note = protocol::noteFromJson(value.toObject());
        if (note && (tag.isEmpty() || note->tags.contains(tag))) {
            notes.append(*note);
        }
    }
    std::stable_sort(notes.begin(), notes.end(), [](const protocol::Note& a, const protocol::Note& b) {
        if ((a.queuePosition > 0) != (b.queuePosition > 0)) {
            return a.queuePosition > 0;
        }
        return a.queuePosition > 0 && a.queuePosition < b.queuePosition;
    });
    QStringList lines;
    for (const protocol::Note& note : notes) {
        lines.append(noteLine(note, actors));
    }
    *text = lines.isEmpty() ? QStringLiteral("Nenhum post-it.") : lines.join(QLatin1Char('\n'));
}

void McpServer::addNote(const QString& board, const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const
{
    QString error;
    const QString title = requiredString(args, QStringLiteral("title"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    QJsonObject params {{QStringLiteral("boardId"), board}, {QStringLiteral("title"), title},
                        {QStringLiteral("tags"), QJsonArray::fromStringList(stringList(args, QStringLiteral("tags")))}};
    copyOptional(args, QStringLiteral("body"), &params);
    copyOptional(args, QStringLiteral("color"), &params);
    const BoardClient::Reply reply = m_board->request(QStringLiteral("note.create"), params);
    if (!reply.ok) {
        fail(text, isError, reply.errorMessage);
        return;
    }
    const std::optional<protocol::Note> note = protocol::noteFromJson(reply.result);
    *text = note ? QStringLiteral("Post-it criado: %1").arg(noteLine(*note, actors)) : QStringLiteral("Post-it criado.");
}

void McpServer::updateNote(const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const
{
    QString error;
    const QString noteId = requiredString(args, QStringLiteral("id"), &error);
    QJsonObject params = notePatch(args);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    if (params.isEmpty()) {
        fail(text, isError, QStringLiteral("Informe ao menos um campo para alterar."));
        return;
    }
    params.insert(QStringLiteral("noteId"), noteId);
    const BoardClient::Reply reply = m_board->request(QStringLiteral("note.update"), params);
    if (!reply.ok) {
        fail(text, isError, reply.errorMessage);
        return;
    }
    const std::optional<protocol::Note> note = protocol::noteFromJson(reply.result);
    *text = note ? QStringLiteral("Post-it atualizado: %1").arg(noteLine(*note, actors)) : QStringLiteral("Post-it atualizado.");
}

void McpServer::doneNote(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    const QString noteId = requiredString(args, QStringLiteral("id"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const BoardClient::Reply reply = m_board->request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), noteId}});
    if (!reply.ok) {
        fail(text, isError, reply.errorMessage);
        return;
    }
    *text = QStringLiteral("Post-it %1 marcado como feito e removido do quadro.").arg(noteId);
}

void McpServer::assignToMe(const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const
{
    QString error;
    const QString noteId = requiredString(args, QStringLiteral("id"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const BoardClient::Reply reply = m_board->request(
        QStringLiteral("note.update"),
        {{QStringLiteral("noteId"), noteId}, {QStringLiteral("assignee"), m_board->terminalId()}});
    if (!reply.ok) {
        fail(text, isError, reply.errorMessage);
        return;
    }
    *text = QStringLiteral("Post-it %1 é seu agora (%2).").arg(noteId, actors.names.value(actors.self, actors.self));
}

void McpServer::listActivities(QString* text, bool* isError) const
{
    const BoardClient::Reply reply = m_board->request(QStringLiteral("activity.list"), {{QStringLiteral("spaceId"), m_board->spaceId()}});
    if (!reply.ok) {
        fail(text, isError, activityFailure(reply.errorCode, reply.errorMessage));
        return;
    }
    QStringList lines;
    for (const QJsonValue& value : reply.result.value(QStringLiteral("activities")).toArray()) {
        if (const std::optional<protocol::Activity> activity = protocol::activityFromJson(value.toObject())) {
            lines.append(activityLine(*activity));
        }
    }
    *text = lines.isEmpty() ? QStringLiteral("Nenhuma atividade.") : lines.join(QLatin1Char('\n'));
}

void McpServer::addActivity(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    const QString activityText = requiredString(args, QStringLiteral("text"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const BoardClient::Reply reply = m_board->request(
        QStringLiteral("activity.create"),
        {{QStringLiteral("terminalId"), m_board->terminalId()},
         {QStringLiteral("text"), activityText},
         {QStringLiteral("current"), args.value(QStringLiteral("current")).toBool()}});
    if (!reply.ok) {
        fail(text, isError, activityFailure(reply.errorCode, reply.errorMessage));
        return;
    }
    const std::optional<protocol::Activity> activity = protocol::activityFromJson(reply.result);
    *text = activity ? QStringLiteral("Atividade criada: %1").arg(activityLine(*activity)) : QStringLiteral("Atividade criada.");
}

void McpServer::startActivity(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    const QString activityId = requiredString(args, QStringLiteral("id"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const BoardClient::Reply reply = m_board->request(QStringLiteral("activity.start"), {{QStringLiteral("activityId"), activityId}});
    if (!reply.ok) {
        fail(text, isError, activityFailure(reply.errorCode, reply.errorMessage));
        return;
    }
    const std::optional<protocol::Activity> activity = protocol::activityFromJson(reply.result);
    *text = activity ? QStringLiteral("Atividade em andamento: %1").arg(activityLine(*activity))
                     : QStringLiteral("Atividade %1 em andamento.").arg(activityId);
}

void McpServer::doneActivity(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    const QString activityId = requiredString(args, QStringLiteral("id"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const BoardClient::Reply reply = m_board->request(QStringLiteral("activity.done"), {{QStringLiteral("activityId"), activityId}});
    if (!reply.ok) {
        fail(text, isError, activityFailure(reply.errorCode, reply.errorMessage));
        return;
    }
    *text = QStringLiteral("Atividade %1 concluída e removida da lista.").arg(activityId);
}

void McpServer::setWorktree(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    const QString path = requiredString(args, QStringLiteral("path"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const QString absolute = absoluteWorktreePath(path);
    const QString base = args.value(QStringLiteral("base")).toString().trimmed();
    const BoardClient::Reply reply = m_board->request(
        QStringLiteral("worktree.set"),
        {{QStringLiteral("terminalId"), m_board->terminalId()}, {QStringLiteral("path"), absolute}, {QStringLiteral("base"), base}});
    if (!reply.ok) {
        fail(text, isError, worktreeFailure(reply.errorCode, reply.errorMessage, absolute));
        return;
    }
    *text = QStringLiteral("Worktree informada: %1 · base: %2")
                .arg(absolute, base.isEmpty() ? QStringLiteral("automática") : base);
}

void McpServer::clearWorktree(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    const QString path = requiredString(args, QStringLiteral("path"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const QString absolute = absoluteWorktreePath(path);
    const BoardClient::Reply reply = m_board->request(
        QStringLiteral("worktree.clear"), {{QStringLiteral("terminalId"), m_board->terminalId()}, {QStringLiteral("path"), absolute}});
    if (!reply.ok) {
        fail(text, isError, worktreeFailure(reply.errorCode, reply.errorMessage, absolute));
        return;
    }
    *text = QStringLiteral("Worktree tirada da revisão: %1.").arg(absolute);
}

void McpServer::listWorktrees(QString* text, bool* isError) const
{
    const BoardClient::Reply reply = m_board->request(QStringLiteral("worktree.list"), {{QStringLiteral("spaceId"), m_board->spaceId()}});
    if (!reply.ok) {
        fail(text, isError, worktreeFailure(reply.errorCode, reply.errorMessage, {}));
        return;
    }
    QStringList lines;
    for (const QJsonValue& value : reply.result.value(QStringLiteral("worktrees")).toArray()) {
        const std::optional<protocol::AgentWorktree> worktree = protocol::agentWorktreeFromJson(value.toObject());
        if (worktree && worktree->terminalId == m_board->terminalId()) {
            lines.append(worktreeLine(*worktree));
        }
    }
    *text = lines.isEmpty() ? QStringLiteral("Nenhuma worktree informada.") : lines.join(QLatin1Char('\n'));
}

void McpServer::listAgents(QString* text, bool* isError) const
{
    QString error;
    const QList<protocol::Terminal> terminals = spaceTerminals(&error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    QStringList lines;
    for (const protocol::Terminal& terminal : terminals) {
        lines.append(agentLine(terminal));
    }
    *text = lines.isEmpty() ? QStringLiteral("Nenhum terminal neste space.") : lines.join(QLatin1Char('\n'));
}

void McpServer::readAgent(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    requiredString(args, QStringLiteral("name"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const std::optional<protocol::Terminal> agent = findAgent(args.value(QStringLiteral("name")).toString().trimmed(), &error);
    if (!agent) {
        fail(text, isError, error);
        return;
    }
    const int lines = std::clamp(args.value(QStringLiteral("lines")).toInt(kDefaultReadLines), 1, kMaxReadLines);
    const BoardClient::Reply reply = m_board->request(
        QStringLiteral("terminal.read"), {{QStringLiteral("terminalId"), agent->id}, {QStringLiteral("lines"), lines}});
    if (!reply.ok) {
        fail(text, isError, agentFailure(reply.errorCode, reply.errorMessage));
        return;
    }
    const QString screen = reply.result.value(QStringLiteral("text")).toString();
    *text = screen.trimmed().isEmpty() ? QStringLiteral("Tela vazia.") : screen;
}

void McpServer::promptAgent(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    const QString prompt = requiredString(args, QStringLiteral("text"), &error);
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    const std::optional<protocol::Terminal> agent = findAgent(args.value(QStringLiteral("name")).toString().trimmed(), &error);
    if (!agent) {
        fail(text, isError, error);
        return;
    }
    const BoardClient::Reply reply = m_board->request(
        QStringLiteral("agent.prompt"), {{QStringLiteral("terminalId"), agent->id}, {QStringLiteral("text"), prompt}});
    if (!reply.ok) {
        fail(text, isError, agentFailure(reply.errorCode, reply.errorMessage));
        return;
    }
    *text = QStringLiteral("Texto enviado a %1.").arg(agent->name);
}

void McpServer::openAgent(const QJsonObject& args, QString* text, bool* isError) const
{
    QString error;
    const QString name = requiredString(args, QStringLiteral("name"), &error).trimmed();
    if (!error.isEmpty()) {
        fail(text, isError, error);
        return;
    }
    QString lookupError;
    const QList<protocol::Terminal> terminals = spaceTerminals(&lookupError);
    if (!lookupError.isEmpty()) {
        fail(text, isError, lookupError);
        return;
    }
    for (const protocol::Terminal& terminal : terminals) {
        if (terminal.name == name) {
            fail(text, isError, QStringLiteral("Já existe um terminal com o nome %1 neste space.").arg(name));
            return;
        }
    }
    QJsonObject params {{QStringLiteral("spaceId"), m_board->spaceId()}, {QStringLiteral("name"), name}};
    const QString cwd = args.value(QStringLiteral("cwd")).toString().trimmed();
    if (!cwd.isEmpty()) {
        params.insert(QStringLiteral("cwd"), absoluteWorktreePath(cwd));
    }
    if (args.contains(QStringLiteral("command"))) {
        params.insert(QStringLiteral("command"), args.value(QStringLiteral("command")).toArray());
    }
    const BoardClient::Reply reply = m_board->request(QStringLiteral("terminal.create"), params);
    if (!reply.ok) {
        fail(text, isError, agentFailure(reply.errorCode, reply.errorMessage));
        return;
    }
    *text = QStringLiteral("Agente aberto: %1.").arg(name);
}

void McpServer::startAgent(const QJsonObject& args, QString* text, bool* isError) const
{
    QJsonObject extra;
    if (args.contains(QStringLiteral("command")))
        extra.insert(QStringLiteral("command"), args.value(QStringLiteral("command")).toString().trimmed());
    managerAction(QStringLiteral("agent.start"), args, QStringLiteral("Agente ligado: %1."), text, isError, extra);
}

void McpServer::stopAgent(const QJsonObject& args, QString* text, bool* isError) const
{
    managerAction(QStringLiteral("agent.stop"), args, QStringLiteral("/exit enviado a %1."), text, isError);
}

void McpServer::clearAgent(const QJsonObject& args, QString* text, bool* isError) const
{
    managerAction(QStringLiteral("agent.clear"), args, QStringLiteral("/clear enviado a %1."), text, isError);
}

void McpServer::managerAction(const QString& method, const QJsonObject& args, const QString& done, QString* text,
                              bool* isError, const QJsonObject& extra) const
{
    QString error;
    const std::optional<protocol::Terminal> agent = findAgent(args.value(QStringLiteral("name")).toString().trimmed(), &error);
    if (!agent) {
        fail(text, isError, error);
        return;
    }
    QJsonObject params = extra;
    params.insert(QStringLiteral("terminalId"), agent->id);
    const BoardClient::Reply reply = m_board->request(method, params);
    if (!reply.ok) {
        fail(text, isError, agentFailure(reply.errorCode, reply.errorMessage));
        return;
    }
    *text = done.arg(agent->name);
}

QString McpServer::agentLine(const protocol::Terminal& terminal) const
{
    QString name = terminal.id == m_board->terminalId() ? terminal.name + QStringLiteral(" (você)") : terminal.name;
    if (terminal.manager) {
        name += QStringLiteral(" (manager)");
    }
    return QStringLiteral("[%1] %2 · %3 · %4 · %5")
        .arg(terminal.id, name, statusLabel(terminal.status), terminal.agent.isEmpty() ? QStringLiteral("—") : terminal.agent,
             terminal.alive ? QStringLiteral("vivo") : QStringLiteral("parado"));
}

QList<protocol::Terminal> McpServer::spaceTerminals(QString* error) const
{
    QList<protocol::Terminal> terminals;
    const BoardClient::Reply reply = m_board->request(QStringLiteral("state.snapshot"), {});
    if (!reply.ok) {
        *error = reply.errorMessage.isEmpty() ? QStringLiteral("servidor não respondeu") : reply.errorMessage;
        return terminals;
    }
    if (const std::optional<protocol::Snapshot> snapshot = protocol::snapshotFromJson(reply.result)) {
        for (const protocol::Terminal& terminal : snapshot->terminals) {
            if (terminal.spaceId == m_board->spaceId()) {
                terminals.append(terminal);
            }
        }
    }
    return terminals;
}

std::optional<protocol::Terminal> McpServer::findAgent(const QString& name, QString* error) const
{
    if (name.isEmpty()) {
        *error = QStringLiteral("name é obrigatório");
        return std::nullopt;
    }
    const QList<protocol::Terminal> terminals = spaceTerminals(error);
    for (const protocol::Terminal& terminal : terminals) {
        if (terminal.id == name) {
            return terminal;
        }
    }
    std::optional<protocol::Terminal> found;
    for (const protocol::Terminal& terminal : terminals) {
        if (terminal.name != name) {
            continue;
        }
        if (found) {
            *error = QStringLiteral("Há mais de um terminal com o nome %1 neste space; use o id que list_agents mostra.").arg(name);
            return std::nullopt;
        }
        found = terminal;
    }
    if (found) {
        return found;
    }
    if (error->isEmpty()) {
        *error = QStringLiteral("Agente não encontrado neste space: %1").arg(name);
    }
    return std::nullopt;
}

QString McpServer::activityLine(const protocol::Activity& activity) const
{
    QStringList parts {activity.text};
    if (activity.current) {
        parts.append(QStringLiteral("atual"));
    }
    const QString age = ageText(activity.createdAt);
    if (!age.isEmpty()) {
        parts.append(age);
    }
    return QStringLiteral("[%1] %2").arg(activity.id, parts.join(QStringLiteral(" · ")));
}

QString McpServer::activityFailure(const QString& code, const QString& message)
{
    if (code == QLatin1String("forbidden")) {
        return QStringLiteral("Essa atividade não é da sua lista: você só altera as atividades do próprio terminal.");
    }
    return message;
}

QString McpServer::worktreeLine(const protocol::AgentWorktree& worktree) const
{
    return QStringLiteral("%1 · base: %2")
        .arg(worktree.path, worktree.base.isEmpty() ? QStringLiteral("automática") : worktree.base);
}

QString McpServer::worktreeFailure(const QString& code, const QString& message, const QString& path)
{
    if (code == QLatin1String("bad_request")) {
        return QStringLiteral("Essa pasta não é um repositório git: %1").arg(path);
    }
    return message;
}

QString McpServer::noteLine(const protocol::Note& note, const Actors& actors) const
{
    const QString tags = note.tags.isEmpty() ? QStringLiteral("sem tags") : note.tags.join(QStringLiteral(", "));
    const QString title = note.queuePosition > 0
        ? QStringLiteral("%1 · fila: %2").arg(note.title).arg(note.queuePosition)
        : note.title;
    return QStringLiteral("[%1] %2 · %3 · responsável: %4 · autor: %5")
        .arg(note.id, title, tags, actors.assignee(note.assignee), actors.author(note.author));
}

McpServer::Actors McpServer::actors() const
{
    Actors result;
    result.self = m_board->terminalId();
    const BoardClient::Reply reply = m_board->request(QStringLiteral("state.snapshot"), {});
    if (!reply.ok) {
        return result;
    }
    if (const std::optional<protocol::Snapshot> snapshot = protocol::snapshotFromJson(reply.result)) {
        for (const protocol::Terminal& terminal : snapshot->terminals) {
            result.names.insert(terminal.id, terminal.name);
        }
    }
    return result;
}

void McpServer::fail(QString* text, bool* isError, const QString& message)
{
    *text = message;
    *isError = true;
}

QString McpServer::boardFor(const QJsonObject& args, QString* error) const
{
    const QString board = args.value(QStringLiteral("board")).toString(QStringLiteral("space"));
    if (board == QLatin1String("general")) {
        return QString::fromLatin1(protocol::kGeneralBoard);
    }
    if (board == QLatin1String("space")) {
        return m_board->spaceId();
    }
    *error = QStringLiteral("board deve ser \"space\" ou \"general\"");
    return {};
}

}
