#include "server/controlserver.h"

#include "perf/perflog.h"
#include "protocol/protocol.h"
#include "server/agentdetector.h"
#include "server/serverstate.h"
#include "server/terminalsession.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QLockFile>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QRegularExpression>

#include <algorithm>
#include <optional>

namespace belka::server {

namespace {

using Response = Result<QJsonObject>;

constexpr int kManagerCols = 120;
constexpr int kManagerRows = 40;

QPoint freeNoteSlot(const QList<protocol::Note>& notes)
{
    const int stepX = protocol::kNoteWidth + protocol::kNoteGap;
    const int stepY = protocol::kNoteHeight + protocol::kNoteGap;
    for (int row = 0; row < protocol::kBoardRows; ++row) {
        for (int column = 0; column < protocol::kBoardColumns; ++column) {
            const QRect candidate(protocol::kBoardMargin + column * stepX, protocol::kBoardMargin + row * stepY,
                                  protocol::kNoteWidth, protocol::kNoteHeight);
            const bool taken = std::any_of(notes.cbegin(), notes.cend(), [&candidate](const protocol::Note& note) {
                return QRect(note.x, note.y, protocol::kNoteWidth, protocol::kNoteHeight).intersects(candidate);
            });
            if (!taken) {
                return candidate.topLeft();
            }
        }
    }
    return {protocol::kBoardMargin, protocol::kBoardMargin};
}

QDateTime& startedAtUtc()
{
    static QDateTime startedAt;
    return startedAt;
}

Response fail(const QString& code, const QString& key, const QString& message)
{
    return Response::failure(code, key, message);
}

Response ok(const QJsonObject& result)
{
    return Response::success(result);
}

template <typename T, typename Convert>
Response mapped(const Result<T>& result, Convert convert)
{
    if (!result.ok()) {
        return fail(result.code, result.key, result.message);
    }
    return ok(convert(result.value));
}

QJsonObject emptyObject(const Empty&)
{
    return {};
}

QJsonObject spaceObject(const protocol::Space& space)
{
    return protocol::toJson(space);
}

QJsonObject terminalObject(const protocol::Terminal& terminal)
{
    return protocol::toJson(terminal);
}

QJsonObject envelope(const QJsonValue& id, const Response& response)
{
    if (response.ok()) {
        return {{QStringLiteral("id"), id}, {QStringLiteral("result"), response.value}};
    }
    return {{QStringLiteral("id"), id},
            {QStringLiteral("error"),
             QJsonObject {{QStringLiteral("code"), response.code},
                          {QStringLiteral("key"), response.key},
                          {QStringLiteral("message"), response.message}}}};
}

QString text(const QJsonObject& params, const QString& key)
{
    return params.value(key).toString();
}

int integer(const QJsonObject& params, const QString& key, int fallback = 0)
{
    return params.value(key).toInt(fallback);
}

QStringList stringList(const QJsonObject& params, const QString& key)
{
    QStringList list;
    for (const QJsonValue& value : params.value(key).toArray()) {
        list.append(value.toString());
    }
    return list;
}

bool inOwnSpace(const ServerState& state, const ClientScope& scope, const QString& terminalId)
{
    const Result<protocol::Terminal> terminal = state.findTerminal(terminalId);
    return terminal.ok() && terminal.value.spaceId == scope.spaceId;
}

bool boardAllowed(const ServerState& state, const ClientScope& scope, const QString& boardId)
{
    if (!scope.identified || boardId == scope.spaceId) {
        return true;
    }
    if (boardId != QLatin1String(protocol::kGeneralBoard)) {
        return false;
    }
    const Result<protocol::Terminal> terminal = state.findTerminal(scope.terminalId);
    return terminal.ok() && terminal.value.canWriteGeneral;
}

Problem noteDenial(const ServerState& state, const ClientScope& scope, const QString& method,
                   const QJsonObject& params)
{
    const Problem denied = Problem {QStringLiteral("outside_board"), QStringLiteral("outside this terminal's board")};
    const bool listOrCreate = method == QLatin1String("note.list") || method == QLatin1String("note.listDone")
                              || method == QLatin1String("note.create");
    if (listOrCreate) {
        if (!boardAllowed(state, scope, text(params, QStringLiteral("boardId")))) {
            return denied;
        }
    } else {
        const QString board = method == QLatin1String("note.undo")
                                  ? state.undoBoard(text(params, QStringLiteral("undoToken")))
                                  : state.noteBoard(text(params, QStringLiteral("noteId")));
        if (!board.isEmpty() && !boardAllowed(state, scope, board)) {
            return denied;
        }
    }
    if ((method == QLatin1String("note.create") || method == QLatin1String("note.update"))
        && params.contains(QStringLiteral("locked"))) {
        return Problem {QStringLiteral("window_only"), QStringLiteral("only the window can do this")};
    }
    if (listOrCreate) {
        return Problem();
    }
    const bool locked = method == QLatin1String("note.undo")
                            ? state.undoLocked(text(params, QStringLiteral("undoToken")))
                            : state.noteLocked(text(params, QStringLiteral("noteId")));
    return locked ? Problem {QStringLiteral("note_locked"), QStringLiteral("the person locked this post-it; agents cannot read or change it")}
                  : Problem();
}

Problem activityDenial(const ServerState& state, const ClientScope& scope, const QString& method,
                       const QJsonObject& params)
{
    const Problem denied = Problem {QStringLiteral("outside_activities"), QStringLiteral("outside this terminal's activities")};
    if (method == QLatin1String("activity.list")) {
        return text(params, QStringLiteral("spaceId")) == scope.spaceId ? Problem()
                                                                         : Problem {QStringLiteral("outside_space"), QStringLiteral("outside this terminal's space")};
    }
    if (method == QLatin1String("activity.create")) {
        return text(params, QStringLiteral("terminalId")) == scope.terminalId ? Problem() : denied;
    }
    const QString owner = method == QLatin1String("activity.undo")
                              ? state.activityUndoTerminal(text(params, QStringLiteral("undoToken")))
                              : state.activityTerminal(text(params, QStringLiteral("activityId")));
    return owner.isEmpty() || owner == scope.terminalId ? Problem() : denied;
}

Problem prDenial(const ServerState& state, const ClientScope& scope, const QString& method, const QJsonObject& params)
{
    const Problem outside {QStringLiteral("outside_space"), QStringLiteral("outside this terminal's space")};
    if (method == QLatin1String("pr.remove") || method == QLatin1String("pr.seen") || method == QLatin1String("pr.reopen")
        || method == QLatin1String("pr.threads")) {
        const QString space = state.pullRequestSpace(text(params, QStringLiteral("prId")));
        return space.isEmpty() || space == scope.spaceId ? Problem() : outside;
    }
    return text(params, QStringLiteral("spaceId")) == scope.spaceId ? Problem() : outside;
}

Problem worktreeDenial(const ClientScope& scope, const QString& method, const QJsonObject& params)
{
    if (method == QLatin1String("worktree.list")) {
        return text(params, QStringLiteral("spaceId")) == scope.spaceId ? Problem()
                                                                         : Problem {QStringLiteral("outside_space"), QStringLiteral("outside this terminal's space")};
    }
    return text(params, QStringLiteral("terminalId")) == scope.terminalId
               ? Problem()
               : Problem {QStringLiteral("not_own_terminal"), QStringLiteral("only valid for the terminal itself")};
}

Problem managerDenial(const ServerState& state, const ClientScope& scope, const QString& method,
                      const QJsonObject& params)
{
    const Result<protocol::Terminal> self = state.findTerminal(scope.terminalId);
    if (!self.ok() || !self.value.manager) {
        return Problem {QStringLiteral("manager_only"), QStringLiteral("only the space manager can do this")};
    }
    if (method == QLatin1String("terminal.create")) {
        return text(params, QStringLiteral("spaceId")) == scope.spaceId ? Problem()
                                                                         : Problem {QStringLiteral("outside_space"), QStringLiteral("outside this terminal's space")};
    }
    const QString terminalId = text(params, QStringLiteral("terminalId"));
    if (terminalId == scope.terminalId) {
        return Problem {QStringLiteral("manager_not_own_terminal"), QStringLiteral("the manager does not act on its own terminal")};
    }
    return inOwnSpace(state, scope, terminalId) ? Problem() : Problem {QStringLiteral("outside_space"), QStringLiteral("outside this terminal's space")};
}

Problem bypassDenial(const QString& method, const QJsonObject& params)
{
    QStringList command;
    if (method == QLatin1String("terminal.create")) {
        static const QRegularExpression quoting(QStringLiteral("[\"'`\\\\]"));
        static const QRegularExpression blanks(QStringLiteral("\\s+"));
        for (const QString& argument : stringList(params, QStringLiteral("command"))) {
            command += QString(argument).remove(quoting).split(blanks, Qt::SkipEmptyParts);
        }
    } else if (method == QLatin1String("agent.start") && params.contains(QStringLiteral("command"))) {
        command = text(params, QStringLiteral("command"))
                      .split(QRegularExpression(QStringLiteral("[ \t]+")), Qt::SkipEmptyParts);
    }
    if (!bypassFlagIn(command)) {
        return {};
    }
    return {QStringLiteral("command_bypass_flag"),
            QStringLiteral("command turns off the agent's permission prompts; only the window can start it that way")};
}

Problem forbiddenReason(const ServerState& state, const ClientScope& scope, const QString& method,
                        const QJsonObject& params)
{
    if (!scope.identified) {
        return {};
    }
    static const QStringList managerScoped {
        QStringLiteral("terminal.create"), QStringLiteral("agent.start"), QStringLiteral("agent.stop"),
        QStringLiteral("agent.clear"),
    };
    if (managerScoped.contains(method)) {
        if (const Problem denial = managerDenial(state, scope, method, params)) {
            return denial;
        }
        return bypassDenial(method, params);
    }
    static const QStringList windowOnly {
        QStringLiteral("space.create"),     QStringLiteral("space.rename"),    QStringLiteral("space.close"),
        QStringLiteral("terminal.close"),   QStringLiteral("terminal.restart"), QStringLiteral("server.shutdown"),
        QStringLiteral("space.configure"),  QStringLiteral("terminal.setPermissions"), QStringLiteral("terminal.setManager"),
        QStringLiteral("note.enqueue"),     QStringLiteral("note.reorder"),    QStringLiteral("note.dequeue"),
        QStringLiteral("agent.forgetCommand"),
    };
    if (windowOnly.contains(method)) {
        return Problem {QStringLiteral("window_only"), QStringLiteral("only the window can do this")};
    }
    static const QStringList terminalScoped {
        QStringLiteral("terminal.read"), QStringLiteral("terminal.attach"), QStringLiteral("terminal.resize"),
        QStringLiteral("agent.prompt"),  QStringLiteral("terminal.rename"),
    };
    if (terminalScoped.contains(method)) {
        return inOwnSpace(state, scope, text(params, QStringLiteral("terminalId")))
                   ? Problem()
                   : Problem {QStringLiteral("outside_space"), QStringLiteral("outside this terminal's space")};
    }
    if (method == QLatin1String("agent.report") && text(params, QStringLiteral("terminalId")) != scope.terminalId) {
        return Problem {QStringLiteral("not_own_terminal"), QStringLiteral("only valid for the terminal itself")};
    }
    if (method.startsWith(QLatin1String("note."))) {
        return noteDenial(state, scope, method, params);
    }
    if (method.startsWith(QLatin1String("activity."))) {
        return activityDenial(state, scope, method, params);
    }
    if (method.startsWith(QLatin1String("worktree."))) {
        return worktreeDenial(scope, method, params);
    }
    if (method.startsWith(QLatin1String("pr."))) {
        return prDenial(state, scope, method, params);
    }
    return {};
}

protocol::Snapshot visibleSnapshot(const ServerState& state, const ClientScope& scope)
{
    const protocol::Snapshot all = state.snapshot();
    if (!scope.identified) {
        return all;
    }
    protocol::Snapshot visible;
    for (const protocol::Space& space : all.spaces) {
        if (space.id == scope.spaceId) {
            visible.spaces.append(space);
        }
    }
    for (const protocol::Terminal& terminal : all.terminals) {
        if (terminal.spaceId == scope.spaceId) {
            visible.terminals.append(terminal);
        }
    }
    return visible;
}

QString eventSpaceId(const ServerState& state, const QString& event, const QJsonObject& data)
{
    if (event == QLatin1String("space.created") || event == QLatin1String("space.updated")) {
        return text(data, QStringLiteral("id"));
    }
    if (event == QLatin1String("terminal.status_changed")) {
        const Result<protocol::Terminal> terminal = state.findTerminal(text(data, QStringLiteral("terminalId")));
        return terminal.ok() ? terminal.value.spaceId : QString();
    }
    return text(data, QStringLiteral("spaceId"));
}

bool visibleTo(const ServerState& state, const ClientScope& scope, const QString& event, const QJsonObject& data)
{
    if (!scope.identified) {
        return true;
    }
    if (event.startsWith(QLatin1String("note."))) {
        return boardAllowed(state, scope, text(data, QStringLiteral("boardId")));
    }
    if (event.startsWith(QLatin1String("activity."))) {
        return text(data, QStringLiteral("terminalId")) == scope.terminalId;
    }
    return eventSpaceId(state, event, data) == scope.spaceId;
}

QJsonObject pullRequestObject(const protocol::PullRequest& pr)
{
    return protocol::toJson(pr);
}

QJsonObject pullRequestsObject(const QList<protocol::PullRequest>& prs)
{
    QJsonArray array;
    for (const protocol::PullRequest& pr : prs) {
        array.append(protocol::toJson(pr));
    }
    return {{QStringLiteral("prs"), array}};
}

QJsonObject redactedNote(const protocol::Note& note)
{
    return {{QStringLiteral("id"), note.id},
            {QStringLiteral("boardId"), note.boardId},
            {QStringLiteral("x"), note.x},
            {QStringLiteral("y"), note.y},
            {QStringLiteral("queuePosition"), note.queuePosition},
            {QStringLiteral("locked"), true}};
}

QJsonObject eventForAgents(const QString& event, const QJsonObject& data)
{
    if (!event.startsWith(QLatin1String("note.")) || !data.value(QStringLiteral("locked")).toBool()) {
        return data;
    }
    if (event == QLatin1String("note.done")) {
        QJsonObject copy = data;
        copy.remove(QStringLiteral("title"));
        return copy;
    }
    const std::optional<protocol::Note> note = protocol::noteFromJson(data);
    return note ? redactedNote(*note) : QJsonObject {{QStringLiteral("locked"), true}};
}

QJsonObject noteObject(const protocol::Note& note, const ClientScope& scope)
{
    return scope.identified && note.locked ? redactedNote(note) : protocol::toJson(note);
}

QJsonObject notesObject(const QList<protocol::Note>& notes, const ClientScope& scope)
{
    QJsonArray array;
    for (const protocol::Note& note : notes) {
        array.append(noteObject(note, scope));
    }
    return {{QStringLiteral("notes"), array}};
}

QJsonObject activityObject(const protocol::Activity& activity)
{
    return protocol::toJson(activity);
}

QJsonObject activitiesObject(const QList<protocol::Activity>& activities, const ClientScope& scope)
{
    QJsonArray array;
    for (const protocol::Activity& activity : activities) {
        if (!scope.identified || activity.terminalId == scope.terminalId) {
            array.append(protocol::toJson(activity));
        }
    }
    return {{QStringLiteral("activities"), array}};
}

QJsonObject worktreesObject(const QList<protocol::AgentWorktree>& worktrees)
{
    QJsonArray array;
    for (const protocol::AgentWorktree& worktree : worktrees) {
        array.append(protocol::toJson(worktree));
    }
    return {{QStringLiteral("worktrees"), array}};
}

protocol::Note draftFromParams(const QJsonObject& params, const QString& author)
{
    protocol::Note note;
    note.boardId = text(params, QStringLiteral("boardId"));
    note.title = text(params, QStringLiteral("title"));
    note.body = text(params, QStringLiteral("body"));
    if (params.contains(QStringLiteral("color"))) {
        note.color = text(params, QStringLiteral("color"));
    }
    note.tags = stringList(params, QStringLiteral("tags"));
    note.assignee = text(params, QStringLiteral("assignee"));
    note.links = stringList(params, QStringLiteral("links"));
    note.x = integer(params, QStringLiteral("x"));
    note.y = integer(params, QStringLiteral("y"));
    note.author = author;
    return note;
}

NotePatch patchFromParams(const QJsonObject& params)
{
    NotePatch patch;
    if (params.contains(QStringLiteral("title"))) {
        patch.title = text(params, QStringLiteral("title"));
    }
    if (params.contains(QStringLiteral("body"))) {
        patch.body = text(params, QStringLiteral("body"));
    }
    if (params.contains(QStringLiteral("color"))) {
        patch.color = text(params, QStringLiteral("color"));
    }
    if (params.contains(QStringLiteral("assignee"))) {
        patch.assignee = text(params, QStringLiteral("assignee"));
    }
    if (params.contains(QStringLiteral("tags"))) {
        patch.tags = stringList(params, QStringLiteral("tags"));
    }
    if (params.contains(QStringLiteral("links"))) {
        patch.links = stringList(params, QStringLiteral("links"));
    }
    if (params.contains(QStringLiteral("locked"))) {
        patch.locked = params.value(QStringLiteral("locked")).toBool();
    }
    return patch;
}

Response dispatch(ServerState& state, const ClientScope& scope, const QString& method, const QJsonObject& params)
{
    if (method == QLatin1String("server.info")) {
        return ok({{QStringLiteral("version"), QLatin1String(kServerVersion)},
                   {QStringLiteral("protocol"), protocol::kVersion},
                   {QStringLiteral("pid"), static_cast<int>(QCoreApplication::applicationPid())},
                   {QStringLiteral("executable"), QCoreApplication::applicationFilePath()},
                   {QStringLiteral("startedAt"), startedAtUtc().toString(Qt::ISODateWithMs)}});
    }
    if (method == QLatin1String("server.shutdown")) {
        state.shutdown();
        return ok({});
    }
    if (method == QLatin1String("state.snapshot")) {
        return ok(protocol::toJson(visibleSnapshot(state, scope)));
    }
    if (method == QLatin1String("space.create")) {
        return mapped(state.createSpace(text(params, QStringLiteral("name")), text(params, QStringLiteral("cwd"))),
                      spaceObject);
    }
    if (method == QLatin1String("space.rename")) {
        return mapped(state.renameSpace(text(params, QStringLiteral("spaceId")), text(params, QStringLiteral("name"))),
                      spaceObject);
    }
    if (method == QLatin1String("space.configure")) {
        std::optional<QString> cwd;
        if (params.contains(QStringLiteral("cwd"))) {
            cwd = text(params, QStringLiteral("cwd"));
        }
        return mapped(state.configureSpace(text(params, QStringLiteral("spaceId")),
                                           stringList(params, QStringLiteral("worktreePatterns")), cwd),
                      spaceObject);
    }
    if (method == QLatin1String("space.close")) {
        return mapped(state.closeSpace(text(params, QStringLiteral("spaceId"))), emptyObject);
    }
    if (method == QLatin1String("terminal.create")) {
        QStringList command = stringList(params, QStringLiteral("command"));
        if (scope.identified && command.isEmpty()) {
            command = {QStringLiteral("claude")};
        }
        return mapped(state.createTerminal(text(params, QStringLiteral("spaceId")), text(params, QStringLiteral("name")),
                                           text(params, QStringLiteral("cwd")), command,
                                           integer(params, QStringLiteral("cols"), kManagerCols),
                                           integer(params, QStringLiteral("rows"), kManagerRows)),
                      terminalObject);
    }
    if (method == QLatin1String("terminal.setManager")) {
        return mapped(state.setTerminalManager(text(params, QStringLiteral("terminalId")),
                                               params.value(QStringLiteral("manager")).toBool(false)),
                      terminalObject);
    }
    if (method == QLatin1String("agent.start")) {
        std::optional<QStringList> agentCommand;
        if (params.contains(QStringLiteral("command"))) {
            agentCommand = text(params, QStringLiteral("command"))
                               .split(QRegularExpression(QStringLiteral("[ \t]+")), Qt::SkipEmptyParts);
        }
        return mapped(state.startAgent(text(params, QStringLiteral("terminalId")), agentCommand), terminalObject);
    }
    if (method == QLatin1String("agent.forgetCommand")) {
        return mapped(state.forgetAgentCommand(text(params, QStringLiteral("terminalId"))), terminalObject);
    }
    if (method == QLatin1String("agent.stop")) {
        return mapped(state.stopAgent(text(params, QStringLiteral("terminalId"))), emptyObject);
    }
    if (method == QLatin1String("agent.clear")) {
        return mapped(state.clearAgent(text(params, QStringLiteral("terminalId"))), emptyObject);
    }
    if (method == QLatin1String("terminal.setPermissions")) {
        return mapped(state.setTerminalPermissions(text(params, QStringLiteral("terminalId")),
                                                   params.value(QStringLiteral("canWriteGeneral")).toBool(false)),
                      terminalObject);
    }
    if (method == QLatin1String("terminal.rename")) {
        return mapped(state.renameTerminal(text(params, QStringLiteral("terminalId")), text(params, QStringLiteral("name"))),
                      terminalObject);
    }
    if (method == QLatin1String("terminal.close")) {
        return mapped(state.closeTerminal(text(params, QStringLiteral("terminalId"))), emptyObject);
    }
    if (method == QLatin1String("terminal.resize")) {
        return mapped(state.resizeTerminal(text(params, QStringLiteral("terminalId")),
                                           integer(params, QStringLiteral("cols")),
                                           integer(params, QStringLiteral("rows"))),
                      emptyObject);
    }
    if (method == QLatin1String("terminal.restart")) {
        return mapped(state.restartTerminal(text(params, QStringLiteral("terminalId")),
                                            params.value(QStringLiteral("resume")).toBool(false),
                                            integer(params, QStringLiteral("cols")),
                                            integer(params, QStringLiteral("rows"))),
                      terminalObject);
    }
    if (method == QLatin1String("terminal.read")) {
        return mapped(state.readTerminal(text(params, QStringLiteral("terminalId")),
                                         integer(params, QStringLiteral("lines"), 50)),
                      [](const QString& screen) { return QJsonObject {{QStringLiteral("text"), screen}}; });
    }
    const QString author = scope.identified ? scope.terminalId : QStringLiteral("user");
    const auto noteReply = [&scope](const protocol::Note& note) { return noteObject(note, scope); };
    const auto notesReply = [&scope](const QList<protocol::Note>& notes) { return notesObject(notes, scope); };
    if (method == QLatin1String("note.list")) {
        return mapped(state.listNotes(text(params, QStringLiteral("boardId"))), notesReply);
    }
    if (method == QLatin1String("note.listDone")) {
        return mapped(state.listDoneNotes(text(params, QStringLiteral("boardId"))), notesReply);
    }
    if (method == QLatin1String("note.reopen")) {
        return mapped(state.reopenNote(text(params, QStringLiteral("noteId"))), noteReply);
    }
    if (method == QLatin1String("note.create")) {
        protocol::Note draft = draftFromParams(params, author);
        if (!params.contains(QStringLiteral("x")) || !params.contains(QStringLiteral("y"))) {
            const Result<QList<protocol::Note>> board = state.listNotes(draft.boardId);
            if (board.ok()) {
                const QPoint slot = freeNoteSlot(board.value);
                draft.x = slot.x();
                draft.y = slot.y();
            }
        }
        return mapped(state.createNote(draft), noteReply);
    }
    if (method == QLatin1String("note.update")) {
        return mapped(state.updateNote(text(params, QStringLiteral("noteId")), patchFromParams(params)), noteReply);
    }
    if (method == QLatin1String("note.move")) {
        return mapped(state.moveNote(text(params, QStringLiteral("noteId")), integer(params, QStringLiteral("x")),
                                     integer(params, QStringLiteral("y"))),
                      noteReply);
    }
    if (method == QLatin1String("note.done")) {
        const QString actor = scope.identified ? scope.terminalId : QString();
        return mapped(state.doneNote(text(params, QStringLiteral("noteId")), actor), [](const QString& token) {
            return QJsonObject {{QStringLiteral("undoToken"), token}};
        });
    }
    if (method == QLatin1String("note.undo")) {
        return mapped(state.undoNote(text(params, QStringLiteral("undoToken"))), noteReply);
    }
    if (method == QLatin1String("note.enqueue")) {
        return mapped(state.enqueueNote(text(params, QStringLiteral("noteId"))), notesReply);
    }
    if (method == QLatin1String("note.reorder")) {
        return mapped(state.reorderNote(text(params, QStringLiteral("noteId")), integer(params, QStringLiteral("position"))),
                      notesReply);
    }
    if (method == QLatin1String("note.dequeue")) {
        return mapped(state.dequeueNote(text(params, QStringLiteral("noteId")), integer(params, QStringLiteral("x")),
                                        integer(params, QStringLiteral("y"))),
                      notesReply);
    }
    if (method == QLatin1String("activity.list")) {
        return mapped(state.listActivities(text(params, QStringLiteral("spaceId"))),
                      [&scope](const QList<protocol::Activity>& activities) { return activitiesObject(activities, scope); });
    }
    if (method == QLatin1String("activity.create")) {
        return mapped(state.createActivity(text(params, QStringLiteral("terminalId")), text(params, QStringLiteral("text")),
                                           params.value(QStringLiteral("current")).toBool(false), author),
                      activityObject);
    }
    if (method == QLatin1String("activity.start")) {
        return mapped(state.startActivity(text(params, QStringLiteral("activityId"))), activityObject);
    }
    if (method == QLatin1String("activity.done")) {
        const QString actor = scope.identified ? scope.terminalId : QString();
        return mapped(state.doneActivity(text(params, QStringLiteral("activityId")), actor), [](const QString& token) {
            return QJsonObject {{QStringLiteral("undoToken"), token}};
        });
    }
    if (method == QLatin1String("activity.undo")) {
        return mapped(state.undoActivity(text(params, QStringLiteral("undoToken"))), activityObject);
    }
    if (method == QLatin1String("activity.delete")) {
        const QString actor = scope.identified ? scope.terminalId : QString();
        return mapped(state.deleteActivity(text(params, QStringLiteral("activityId")), actor), emptyObject);
    }
    if (method == QLatin1String("pr.list")) {
        return mapped(state.listPullRequests(text(params, QStringLiteral("spaceId")),
                                             params.value(QStringLiteral("closed")).toBool(false)),
                      pullRequestsObject);
    }
    if (method == QLatin1String("pr.add")) {
        const QString terminalId = scope.identified ? scope.terminalId : text(params, QStringLiteral("terminalId"));
        return mapped(state.addPullRequest(text(params, QStringLiteral("spaceId")), text(params, QStringLiteral("url")),
                                           terminalId),
                      pullRequestObject);
    }
    if (method == QLatin1String("pr.remove")) {
        return mapped(state.removePullRequest(text(params, QStringLiteral("prId"))), emptyObject);
    }
    if (method == QLatin1String("pr.seen")) {
        return mapped(state.markPullRequestSeen(text(params, QStringLiteral("prId"))), pullRequestObject);
    }
    if (method == QLatin1String("pr.reopen")) {
        return mapped(state.reopenPullRequest(text(params, QStringLiteral("prId"))), pullRequestObject);
    }
    if (method == QLatin1String("pr.refresh")) {
        return mapped(state.refreshPullRequests(text(params, QStringLiteral("spaceId"))), emptyObject);
    }
    if (method == QLatin1String("worktree.list")) {
        return mapped(state.listAgentWorktrees(text(params, QStringLiteral("spaceId"))), worktreesObject);
    }
    if (method == QLatin1String("worktree.set")) {
        return mapped(state.setAgentWorktree(text(params, QStringLiteral("terminalId")), text(params, QStringLiteral("path")),
                                             text(params, QStringLiteral("base"))),
                      worktreesObject);
    }
    if (method == QLatin1String("worktree.clear")) {
        return mapped(state.clearAgentWorktree(text(params, QStringLiteral("terminalId")), text(params, QStringLiteral("path"))),
                      worktreesObject);
    }
    if (method == QLatin1String("agent.prompt")) {
        return mapped(state.prompt(text(params, QStringLiteral("terminalId")), text(params, QStringLiteral("text"))),
                      emptyObject);
    }
    if (method == QLatin1String("agent.report")) {
        return mapped(state.report(text(params, QStringLiteral("terminalId")), text(params, QStringLiteral("status")),
                                   text(params, QStringLiteral("agentSession"))),
                      emptyObject);
    }
    return fail(QStringLiteral("bad_request"), QStringLiteral("unknown_method"),
                QStringLiteral("unknown method: %1").arg(method));
}

}

ControlServer::ControlServer(ServerState* state, QObject* parent) : QObject(parent), m_state(state)
{
    connect(&m_server, &QLocalServer::newConnection, this, &ControlServer::acceptConnection);
    connect(m_state, &ServerState::spaceCreated, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("space.created"), data); });
    connect(m_state, &ServerState::spaceUpdated, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("space.updated"), data); });
    connect(m_state, &ServerState::spaceClosed, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("space.closed"), data); });
    connect(m_state, &ServerState::terminalCreated, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("terminal.created"), data); });
    connect(m_state, &ServerState::terminalUpdated, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("terminal.updated"), data); });
    connect(m_state, &ServerState::terminalClosed, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("terminal.closed"), data); });
    connect(m_state, &ServerState::terminalStatusChanged, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("terminal.status_changed"), data); });
    connect(m_state, &ServerState::noteCreated, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("note.created"), data); });
    connect(m_state, &ServerState::noteUpdated, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("note.updated"), data); });
    connect(m_state, &ServerState::noteDone, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("note.done"), data); });
    connect(m_state, &ServerState::noteChanged, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("note.changed"), data); });
    connect(m_state, &ServerState::activityChanged, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("activity.changed"), data); });
    connect(m_state, &ServerState::activityRemoved, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("activity.removed"), data); });
    connect(m_state, &ServerState::agentWorktreesChanged, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("worktree.changed"), data); });
    connect(m_state, &ServerState::pullRequestChanged, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("pr.changed"), data); });
    connect(m_state, &ServerState::pullRequestRemoved, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("pr.removed"), data); });
    connect(m_state, &ServerState::pullRequestSyncError, this,
            [this](const QJsonObject& data) { broadcast(QStringLiteral("pr.syncError"), data); });
}

ControlServer::~ControlServer()
{
    m_server.close();
}

bool ControlServer::start(const QString& socketPath, QString* errorMessage)
{
#ifdef Q_OS_WIN
    const QString directory = protocol::defaultDataDir();
#else
    const QString directory = QFileInfo(socketPath).absolutePath();
#endif
    if (!QDir().mkpath(directory)) {
        *errorMessage = QStringLiteral("could not create folder %1").arg(directory);
        return false;
    }
    QFile::setPermissions(directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

    m_lock = std::make_unique<QLockFile>(directory + QStringLiteral("/belka.lock"));
    if (!m_lock->tryLock(0)) {
        m_lock.reset();
        *errorMessage = QStringLiteral("another belka-server instance is already running");
        return false;
    }

    QLocalServer::removeServer(socketPath);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server.listen(socketPath)) {
        *errorMessage = m_server.errorString();
        return false;
    }
    startedAtUtc() = QDateTime::currentDateTimeUtc();
    return true;
}

void ControlServer::acceptConnection()
{
    while (QLocalSocket* socket = m_server.nextPendingConnection()) {
        socket->setParent(this);
        m_clients.insert(socket, Client {});
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { readFrom(socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] { dropClient(socket); });
        readFrom(socket);
    }
}

void ControlServer::readFrom(QLocalSocket* socket)
{
    auto it = m_clients.find(socket);
    if (it == m_clients.end()) {
        return;
    }
    it->buffer.append(socket->readAll());
    for (;;) {
        it = m_clients.find(socket);
        if (it == m_clients.end()) {
            return;
        }
        const qsizetype newline = it->buffer.indexOf('\n');
        if (newline < 0) {
            return;
        }
        const QByteArray line = it->buffer.left(newline);
        it->buffer.remove(0, newline + 1);
        if (line.trimmed().isEmpty()) {
            continue;
        }
        if (handleLine(socket, line)) {
            return;
        }
    }
}

bool ControlServer::handleLine(QLocalSocket* socket, const QByteArray& line)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        send(socket, envelope(QJsonValue(), fail(QStringLiteral("bad_request"), QStringLiteral("invalid_json"), QStringLiteral("invalid JSON"))));
        return false;
    }
    const QJsonObject request = document.object();
    const QJsonValue id = request.value(QStringLiteral("id"));
    const QString method = request.value(QStringLiteral("method")).toString();
    const QJsonObject params = request.value(QStringLiteral("params")).toObject();

    if (method == QLatin1String("session.identify")) {
        identify(socket, id, params);
        return false;
    }
    const ClientScope scope = m_clients.value(socket).scope;
    const Problem denial = forbiddenReason(*m_state, scope, method, params);
    if (denial) {
        send(socket, envelope(id, fail(QStringLiteral("forbidden"), denial.key, denial.message)));
        return false;
    }
    if (method == QLatin1String("terminal.attach")) {
        return attachTerminal(socket, id, params);
    }
    if (method == QLatin1String("pr.discover")) {
        discoverPullRequests(socket, id, text(params, QStringLiteral("spaceId")));
        return false;
    }
    if (method == QLatin1String("pr.threads")) {
        pullRequestThreads(socket, id, text(params, QStringLiteral("prId")));
        return false;
    }
    if (method == QLatin1String("events.subscribe")) {
        m_clients[socket].subscribed = true;
        updateWatching();
        send(socket, envelope(id, ok({})));
        return false;
    }

    const Response response = dispatch(*m_state, scope, method, params);
    send(socket, envelope(id, response));
    if (method == QLatin1String("server.shutdown") && response.ok()) {
        socket->waitForBytesWritten(1000);
        emit shutdownRequested();
    }
    return false;
}

void ControlServer::discoverPullRequests(QLocalSocket* socket, const QJsonValue& id, const QString& spaceId)
{
    QPointer<ControlServer> self(this);
    QPointer<QLocalSocket> target(socket);
    m_state->discoverPullRequests(spaceId, [self, target, id](const Result<QList<protocol::PullRequestCandidate>>& result) {
        if (!self || !target) {
            return;
        }
        const Response response = mapped(result, [](const QList<protocol::PullRequestCandidate>& candidates) {
            QJsonArray array;
            for (const protocol::PullRequestCandidate& candidate : candidates) {
                array.append(protocol::toJson(candidate));
            }
            return QJsonObject {{QStringLiteral("candidates"), array}};
        });
        self->send(target, envelope(id, response));
    });
}

void ControlServer::pullRequestThreads(QLocalSocket* socket, const QJsonValue& id, const QString& prId)
{
    QPointer<ControlServer> self(this);
    QPointer<QLocalSocket> target(socket);
    m_state->pullRequestThreads(prId, [self, target, id](const Result<QList<protocol::PullRequestThread>>& result) {
        if (!self || !target) {
            return;
        }
        const Response response = mapped(result, [](const QList<protocol::PullRequestThread>& threads) {
            QJsonArray array;
            for (const protocol::PullRequestThread& thread : threads) {
                array.append(protocol::toJson(thread));
            }
            return QJsonObject {{QStringLiteral("threads"), array}};
        });
        self->send(target, envelope(id, response));
    });
}

void ControlServer::identify(QLocalSocket* socket, const QJsonValue& id, const QJsonObject& params)
{
    Client& client = m_clients[socket];
    if (client.scope.identified) {
        send(socket, envelope(id, fail(QStringLiteral("forbidden"), QStringLiteral("connection_already_identified"), QStringLiteral("connection is already identified"))));
        return;
    }
    const Result<protocol::Terminal> terminal = m_state->terminalByToken(text(params, QStringLiteral("token")));
    if (!terminal.ok()) {
        send(socket, envelope(id, fail(terminal.code, terminal.key, terminal.message)));
        return;
    }
    client.scope = ClientScope {true, terminal.value.id, terminal.value.spaceId};
    updateWatching();
    client.kind = text(params, QStringLiteral("client"));
    if (client.kind == QLatin1String("mcp") && m_mcpClients.value(terminal.value.id) == 0) {
        m_state->setMcpConnected(terminal.value.id, true);
    }
    if (client.kind == QLatin1String("mcp")) {
        ++m_mcpClients[terminal.value.id];
    }
    send(socket, envelope(id, ok({{QStringLiteral("terminalId"), terminal.value.id},
                                  {QStringLiteral("spaceId"), terminal.value.spaceId}})));
}

bool ControlServer::attachTerminal(QLocalSocket* socket, const QJsonValue& id, const QJsonObject& params)
{
    const QString terminalId = text(params, QStringLiteral("terminalId"));
    const perf::Span span(QStringLiteral("terminal.open.attach"), terminalId);
    const Result<protocol::Terminal> terminal = m_state->findTerminal(terminalId);
    if (!terminal.ok()) {
        send(socket, envelope(id, fail(terminal.code, terminal.key, terminal.message)));
        return false;
    }
    TerminalSession* session = m_state->liveSession(terminalId);
    if (!session) {
        send(socket, envelope(id, fail(QStringLiteral("bad_request"), QStringLiteral("terminal_not_running"), QStringLiteral("terminal is not running"))));
        return false;
    }
    send(socket, envelope(id, ok({{QStringLiteral("terminal"), protocol::toJson(terminal.value)}})));

    const Client client = m_clients.take(socket);
    releaseMcpClient(client);
    updateWatching();
    const QByteArray pending = client.buffer;
    disconnect(socket, nullptr, this, nullptr);
    session->attach(socket, pending);
    return true;
}

void ControlServer::dropClient(QLocalSocket* socket)
{
    releaseMcpClient(m_clients.take(socket));
    updateWatching();
    socket->deleteLater();
}

void ControlServer::updateWatching()
{
    bool window = false;
    for (auto it = m_clients.constBegin(); it != m_clients.constEnd(); ++it) {
        window = window || (it->subscribed && !it->scope.identified);
    }
    m_state->setPullRequestWatching(window);
}

void ControlServer::releaseMcpClient(const Client& client)
{
    if (!client.scope.identified || client.kind != QLatin1String("mcp")) {
        return;
    }
    const int remaining = --m_mcpClients[client.scope.terminalId];
    if (remaining <= 0) {
        m_mcpClients.remove(client.scope.terminalId);
        m_state->setMcpConnected(client.scope.terminalId, false);
    }
}

void ControlServer::send(QLocalSocket* socket, const QJsonObject& message)
{
    socket->write(protocol::encodeLine(message));
}

void ControlServer::broadcast(const QString& event, const QJsonObject& data)
{
    const QByteArray line = protocol::encodeLine({{QStringLiteral("event"), event}, {QStringLiteral("data"), data}});
    QByteArray agentLine;
    for (auto it = m_clients.constBegin(); it != m_clients.constEnd(); ++it) {
        if (!it->subscribed || !visibleTo(*m_state, it->scope, event, data)) {
            continue;
        }
        if (!it->scope.identified) {
            it.key()->write(line);
            continue;
        }
        if (agentLine.isEmpty()) {
            agentLine = protocol::encodeLine({{QStringLiteral("event"), event}, {QStringLiteral("data"), eventForAgents(event, data)}});
        }
        it.key()->write(agentLine);
    }
}

}
