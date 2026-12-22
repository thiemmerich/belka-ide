#include "backend/belkabackend.h"

#include "backend/installedtools.h"
#include "protocol/winsecurity.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>

#include <utility>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace belka::backend {

namespace {

#ifdef Q_OS_WIN
bool createDetached(const QString& executable, DWORD flags)
{
    std::wstring commandLine = L"\"" + executable.toStdWString() + L"\"";
    STARTUPINFOW startup {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process {};
    const BOOL created = CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, FALSE, flags,
                                        nullptr, nullptr, &startup, &process);
    if (created) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    return created;
}

bool startServerDetached(const QString& executable)
{
    const DWORD flags = DETACHED_PROCESS | CREATE_BREAKAWAY_FROM_JOB;
    if (createDetached(executable, flags)) {
        return true;
    }
    return GetLastError() == ERROR_ACCESS_DENIED
           && createDetached(executable, DETACHED_PROCESS);
}
#endif

constexpr int kFastRetryMs = 100;
constexpr int kReconnectMs = 2000;
constexpr int kRestartTimeoutMs = 15000;
constexpr qint64 kStartupWindowMs = 3000;
constexpr qint64 kLaunchGapMs = 5000;
constexpr int kColumns = 80;
constexpr int kRows = 24;
constexpr int kRestartColumns = 120;
constexpr int kRestartRows = 40;

QString serverExecutable()
{
    return installed::serverExecutable(QCoreApplication::applicationDirPath());
}

QJsonObject failure(const QString& code, const QString& message)
{
    return {{QStringLiteral("error"), QJsonObject {{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}}};
}

struct ErrorText {
    const char* key;
    const char* english;
};

constexpr ErrorText kErrorTexts[] = {
    {"space_name_empty", QT_TRANSLATE_NOOP("BelkaErrors", "space name is empty")},
    {"gh_missing", QT_TRANSLATE_NOOP("BelkaErrors", "the GitHub CLI (gh) was not found")},
    {"gh_auth", QT_TRANSLATE_NOOP("BelkaErrors", "gh is not logged in: run gh auth login")},
    {"space_folder_missing", QT_TRANSLATE_NOOP("BelkaErrors", "space folder does not exist")},
    {"id_generation_failed", QT_TRANSLATE_NOOP("BelkaErrors", "could not generate an id")},
    {"database_write_failed", QT_TRANSLATE_NOOP("BelkaErrors", "could not write to the database")},
    {"space_not_found", QT_TRANSLATE_NOOP("BelkaErrors", "space not found")},
    {"invalid_terminal_size", QT_TRANSLATE_NOOP("BelkaErrors", "invalid terminal size")},
    {"terminal_folder_missing", QT_TRANSLATE_NOOP("BelkaErrors", "terminal folder does not exist")},
    {"command_empty", QT_TRANSLATE_NOOP("BelkaErrors", "command is empty")},
    {"terminal_spawn_failed", QT_TRANSLATE_NOOP("BelkaErrors", "could not open the terminal")},
    {"terminal_not_found", QT_TRANSLATE_NOOP("BelkaErrors", "terminal not found")},
    {"terminal_name_empty", QT_TRANSLATE_NOOP("BelkaErrors", "terminal name is empty")},
    {"terminal_still_running", QT_TRANSLATE_NOOP("BelkaErrors", "terminal is still running")},
    {"terminal_without_agent_session", QT_TRANSLATE_NOOP("BelkaErrors", "terminal has no agent session")},
    {"terminal_not_running", QT_TRANSLATE_NOOP("BelkaErrors", "terminal is not running")},
    {"terminal_not_agent", QT_TRANSLATE_NOOP("BelkaErrors", "terminal is not an agent")},
    {"agent_waiting_confirmation", QT_TRANSLATE_NOOP("BelkaErrors", "agent is waiting for confirmation")},
    {"invalid_status", QT_TRANSLATE_NOOP("BelkaErrors", "invalid status")},
    {"board_not_found", QT_TRANSLATE_NOOP("BelkaErrors", "board not found")},
    {"note_not_found", QT_TRANSLATE_NOOP("BelkaErrors", "post-it not found")},
    {"note_not_queued", QT_TRANSLATE_NOOP("BelkaErrors", "post-it is not in the queue")},
    {"done_note_not_found", QT_TRANSLATE_NOOP("BelkaErrors", "done post-it not found")},
    {"undo_expired", QT_TRANSLATE_NOOP("BelkaErrors", "undo expired or does not exist")},
    {"activity_text_empty", QT_TRANSLATE_NOOP("BelkaErrors", "activity text is empty")},
    {"activity_not_found", QT_TRANSLATE_NOOP("BelkaErrors", "activity not found")},
    {"worktree_path_not_absolute", QT_TRANSLATE_NOOP("BelkaErrors", "worktree path must be absolute")},
    {"worktree_not_git", QT_TRANSLATE_NOOP("BelkaErrors", "path is not a git worktree")},
    {"worktree_not_set", QT_TRANSLATE_NOOP("BelkaErrors", "worktree was not set by this terminal")},
    {"terminal_without_agent_command", QT_TRANSLATE_NOOP("BelkaErrors", "terminal has no agent command")},
    {"agent_already_running", QT_TRANSLATE_NOOP("BelkaErrors", "agent is already running")},
    {"agent_already_starting", QT_TRANSLATE_NOOP("BelkaErrors", "agent is already starting")},
    {"terminal_busy", QT_TRANSLATE_NOOP("BelkaErrors", "another program is running in this terminal")},
    {"agent_stop_before_forget", QT_TRANSLATE_NOOP("BelkaErrors", "stop the agent before forgetting its command")},
    {"agent_not_running", QT_TRANSLATE_NOOP("BelkaErrors", "no agent is running in this terminal")},
    {"agent_working", QT_TRANSLATE_NOOP("BelkaErrors", "agent is working")},
    {"invalid_token", QT_TRANSLATE_NOOP("BelkaErrors", "invalid token")},
    {"command_not_known_agent",
     QT_TRANSLATE_NOOP("BelkaErrors", "command must start with a known agent, such as claude or codex")},
    {"command_shell_characters", QT_TRANSLATE_NOOP("BelkaErrors", "command contains disallowed shell characters")},
    {"command_bypass_flag",
     QT_TRANSLATE_NOOP("BelkaErrors", "command turns off the agent's permission prompts; only the window can start it that way")},
    {"note_title_empty", QT_TRANSLATE_NOOP("BelkaErrors", "post-it title is empty")},
    {"note_color_unknown", QT_TRANSLATE_NOOP("BelkaErrors", "unknown post-it color: %1")},
    {"unknown_method", QT_TRANSLATE_NOOP("BelkaErrors", "unknown method: %1")},
    {"server_already_running", QT_TRANSLATE_NOOP("BelkaErrors", "another belka-server instance is already running")},
    {"invalid_json", QT_TRANSLATE_NOOP("BelkaErrors", "invalid JSON")},
    {"connection_already_identified", QT_TRANSLATE_NOOP("BelkaErrors", "connection is already identified")},
    {"not_own_terminal", QT_TRANSLATE_NOOP("BelkaErrors", "only valid for the terminal itself")},
    {"manager_only", QT_TRANSLATE_NOOP("BelkaErrors", "only the space manager can do this")},
    {"manager_not_own_terminal", QT_TRANSLATE_NOOP("BelkaErrors", "the manager does not act on its own terminal")},
    {"outside_space", QT_TRANSLATE_NOOP("BelkaErrors", "outside this terminal's space")},
    {"window_only", QT_TRANSLATE_NOOP("BelkaErrors", "only the window can do this")},
    {"outside_board", QT_TRANSLATE_NOOP("BelkaErrors", "outside this terminal's board")},
    {"outside_activities", QT_TRANSLATE_NOOP("BelkaErrors", "outside this terminal's activities")},
    {"note_locked", QT_TRANSLATE_NOOP("BelkaErrors", "the person locked this post-it; agents cannot read or change it")},
};

QString translatedError(const char* english, const QString& message)
{
    const QString source = QString::fromLatin1(english);
    const QString translated = QCoreApplication::translate("BelkaErrors", english);
    const qsizetype placeholder = source.indexOf(QStringLiteral("%1"));
    if (placeholder < 0) {
        return translated;
    }
    const QString prefix = source.left(placeholder);
    const QString suffix = source.mid(placeholder + 2);
    if (message.size() < prefix.size() + suffix.size() || !message.startsWith(prefix) || !message.endsWith(suffix)) {
        return message;
    }
    return translated.arg(message.mid(prefix.size(), message.size() - prefix.size() - suffix.size()));
}

bool isUnknownMethodError(const QJsonObject& error)
{
    if (error.value(QStringLiteral("key")).toString() == QLatin1String("unknown_method")) {
        return true;
    }
    return error.value(QStringLiteral("message")).toString().startsWith(QStringLiteral("método desconhecido"));
}

QJsonObject withOutdatedHint(const QJsonObject& response, const QString& outdatedDetail)
{
    if (outdatedDetail.isEmpty()) {
        return response;
    }
    const QJsonObject error = response.value(QStringLiteral("error")).toObject();
    if (!isUnknownMethodError(error)) {
        return response;
    }
    QJsonObject patched = response;
    patched.insert(QStringLiteral("error"),
                   QJsonObject {{QStringLiteral("code"), error.value(QStringLiteral("code"))},
                                {QStringLiteral("message"), outdatedDetail}});
    return patched;
}

QString describe(const QJsonObject& error)
{
    if (error.value(QStringLiteral("code")).toString() == QLatin1String("agent_blocked")) {
        return QCoreApplication::translate("BelkaBackend", "blocked agent");
    }
    const QString key = error.value(QStringLiteral("key")).toString();
    const QString message = error.value(QStringLiteral("message")).toString();
    for (const ErrorText& entry : kErrorTexts) {
        if (key == QLatin1String(entry.key)) {
            return translatedError(entry.english, message);
        }
    }
    return message;
}

void finish(const QJsonObject& response, const Done& done, const QString& id)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, id, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    done(true, id, {});
}

QString resultId(const QJsonObject& response)
{
    return response.value(QStringLiteral("result")).toObject().value(QStringLiteral("id")).toString();
}

QString resultString(const QJsonObject& response, const QString& key)
{
    return response.value(QStringLiteral("result")).toObject().value(key).toString();
}

void finishNote(const QJsonObject& response, const NoteDone& done)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    if (const auto note = protocol::noteFromJson(response.value(QStringLiteral("result")).toObject())) {
        done(true, *note, {});
        return;
    }
    done(false, {}, QCoreApplication::translate("BelkaBackend", "invalid response from belka-server"));
}

QList<protocol::Note> notesFrom(const QJsonArray& values)
{
    QList<protocol::Note> notes;
    for (const QJsonValue& value : values) {
        if (const auto note = protocol::noteFromJson(value.toObject())) {
            notes.append(*note);
        }
    }
    return notes;
}

void finishNotes(const QJsonObject& response, const NotesDone& done)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    done(true, notesFrom(response.value(QStringLiteral("result")).toObject().value(QStringLiteral("notes")).toArray()), {});
}

void finishActivity(const QJsonObject& response, const ActivityDone& done)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    if (const auto activity = protocol::activityFromJson(response.value(QStringLiteral("result")).toObject())) {
        done(true, *activity, {});
        return;
    }
    done(false, {}, QCoreApplication::translate("BelkaBackend", "invalid response from belka-server"));
}

void finishPullRequest(const QJsonObject& response, const PullRequestDone& done)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    if (const auto pr = protocol::pullRequestFromJson(response.value(QStringLiteral("result")).toObject())) {
        done(true, *pr, {});
        return;
    }
    done(false, {}, QCoreApplication::translate("BelkaBackend", "invalid response from belka-server"));
}

void finishPullRequests(const QJsonObject& response, const PullRequestsDone& done)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    QList<protocol::PullRequest> prs;
    for (const QJsonValue& value : response.value(QStringLiteral("result")).toObject()
                                       .value(QStringLiteral("prs")).toArray()) {
        if (const auto pr = protocol::pullRequestFromJson(value.toObject())) {
            prs.append(*pr);
        }
    }
    done(true, prs, {});
}

void finishPullRequestCandidates(const QJsonObject& response, const PullRequestCandidatesDone& done)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    QList<protocol::PullRequestCandidate> candidates;
    for (const QJsonValue& value : response.value(QStringLiteral("result")).toObject()
                                       .value(QStringLiteral("candidates")).toArray()) {
        if (const auto candidate = protocol::pullRequestCandidateFromJson(value.toObject())) {
            candidates.append(*candidate);
        }
    }
    done(true, candidates, {});
}

void finishPullRequestThreads(const QJsonObject& response, const PullRequestThreadsDone& done)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    QList<protocol::PullRequestThread> threads;
    for (const QJsonValue& value : response.value(QStringLiteral("result")).toObject()
                                       .value(QStringLiteral("threads")).toArray()) {
        if (const auto thread = protocol::pullRequestThreadFromJson(value.toObject())) {
            threads.append(*thread);
        }
    }
    done(true, threads, {});
}

void finishWorktrees(const QJsonObject& response, const WorktreesDone& done)
{
    if (response.contains(QStringLiteral("error"))) {
        done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
        return;
    }
    QList<protocol::AgentWorktree> worktrees;
    for (const QJsonValue& value : response.value(QStringLiteral("result")).toObject()
                                       .value(QStringLiteral("worktrees")).toArray()) {
        if (const auto worktree = protocol::agentWorktreeFromJson(value.toObject())) {
            worktrees.append(*worktree);
        }
    }
    done(true, worktrees, {});
}

QJsonObject noteFields(const protocol::Note& note)
{
    return {{QStringLiteral("title"), note.title},
            {QStringLiteral("body"), note.body},
            {QStringLiteral("color"), note.color},
            {QStringLiteral("tags"), QJsonArray::fromStringList(note.tags)},
            {QStringLiteral("assignee"), note.assignee},
            {QStringLiteral("links"), QJsonArray::fromStringList(note.links)}};
}

template <typename Item>
void upsert(QList<Item>& items, const Item& item)
{
    for (Item& existing : items) {
        if (existing.id == item.id) {
            existing = item;
            return;
        }
    }
    items.append(item);
}

template <typename Item>
void removeById(QList<Item>& items, const QString& id)
{
    items.removeIf([&id](const Item& item) { return item.id == id; });
}

QString outdatedDetailText()
{
    return QCoreApplication::translate("BelkaBackend", "The running belka-server is from an earlier version. Restart the server to use the new features; "
                          "open terminals will be closed.");
}

model::Agent toModelAgent(const protocol::Terminal& terminal)
{
    model::Agent agent;
    agent.paneId = terminal.id;
    agent.workspaceId = terminal.spaceId;
    agent.agent = terminal.agent;
    agent.title = terminal.name;
    agent.cwd = terminal.foregroundCwd.isEmpty() ? terminal.cwd : terminal.foregroundCwd;
    agent.status = model::agentStatusFromString(protocol::statusToString(terminal.status));
    agent.alive = terminal.alive;
    agent.agentSession = terminal.agentSession;
    agent.mcpConnected = terminal.mcpConnected;
    agent.canWriteGeneral = terminal.canWriteGeneral;
    agent.manager = terminal.manager;
    agent.agentCommand = terminal.agentCommand;
    agent.blockedReason = terminal.blockedReason;
    return agent;
}

bool sameLayout(const protocol::Terminal& a, const protocol::Terminal& b)
{
    return a.spaceId == b.spaceId && a.name == b.name && a.order == b.order;
}

model::Snapshot toModelSnapshot(const protocol::Snapshot& state)
{
    model::Snapshot snapshot;
    for (const protocol::Space& space : state.spaces) {
        model::Workspace workspace;
        workspace.id = space.id;
        workspace.label = space.name;
        workspace.number = space.order + 1;
        workspace.cwd = space.cwd;
        workspace.worktreePatterns = space.worktreePatterns;
        snapshot.workspaces.append(workspace);
    }
    for (const protocol::Terminal& terminal : state.terminals)
        snapshot.agents.append(toModelAgent(terminal));
    return snapshot;
}

}

bool isServerOutdated(const QJsonObject& serverInfo, const QString& localExecutable)
{
    const QDateTime startedAt =
        QDateTime::fromString(serverInfo.value(QStringLiteral("startedAt")).toString(), Qt::ISODateWithMs);
    if (!startedAt.isValid()) {
        return true;
    }
    const QFileInfo local(localExecutable);
    if (!local.exists()) {
        return false;
    }
    if (local.lastModified() > startedAt) {
        return true;
    }
    const QString serverPath = serverInfo.value(QStringLiteral("executable")).toString();
    if (serverPath.isEmpty()) {
        return false;
    }
    const QFileInfo server(serverPath);
    if (server.canonicalFilePath() == local.canonicalFilePath()) {
        return false;
    }
    return !server.exists() || server.lastModified() < local.lastModified();
}

BelkaBackend::BelkaBackend(QObject* parent, const QString& legacySocketPath)
    : AgentBackend(parent), m_socket(new QLocalSocket(this)), m_legacySocketPath(legacySocketPath)
{
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &BelkaBackend::connectSocket);
    m_restartTimer.setSingleShot(true);
    connect(&m_restartTimer, &QTimer::timeout, this, &BelkaBackend::handleRestartTimeout);
    connect(m_socket, &QLocalSocket::connected, this, &BelkaBackend::handleConnected);
    connect(m_socket, &QLocalSocket::disconnected, this, &BelkaBackend::handleDisconnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &BelkaBackend::handleReadyRead);
    connect(m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) { handleSocketError(); });
}

BelkaBackend::~BelkaBackend() = default;

QString BelkaBackend::name() const
{
    return QStringLiteral("belka");
}

void BelkaBackend::start()
{
    connectSocket();
}

bool BelkaBackend::isConnected() const
{
    return m_connected;
}

const model::Snapshot& BelkaBackend::snapshot() const
{
    return m_snapshot;
}

QStringList BelkaBackend::attachCommand(const QString& paneId) const
{
    return {serverExecutable(), QStringLiteral("attach"), paneId};
}

void BelkaBackend::createSpace(const QString& name, const QString& cwd, Done done)
{
    request(QStringLiteral("space.create"),
            {{QStringLiteral("name"), name}, {QStringLiteral("cwd"), cwd}},
            [done](const QJsonObject& response) { finish(response, done, resultId(response)); });
}

void BelkaBackend::renameSpace(const QString& workspaceId, const QString& name, Done done)
{
    request(QStringLiteral("space.rename"),
            {{QStringLiteral("spaceId"), workspaceId}, {QStringLiteral("name"), name}},
            [done, workspaceId](const QJsonObject& response) { finish(response, done, workspaceId); });
}

bool BelkaBackend::supportsSpaceConfig() const
{
    return true;
}

void BelkaBackend::configureSpace(const QString& workspaceId, const QStringList& worktreePatterns, const QString& cwd,
                                  Done done)
{
    QJsonObject params {{QStringLiteral("spaceId"), workspaceId},
                        {QStringLiteral("worktreePatterns"), QJsonArray::fromStringList(worktreePatterns)}};
    if (!cwd.isEmpty()) {
        params.insert(QStringLiteral("cwd"), cwd);
    }
    request(QStringLiteral("space.configure"), params,
            [done, workspaceId, cwd](const QJsonObject& response) {
                if (!cwd.isEmpty() && !response.contains(QStringLiteral("error"))
                    && resultString(response, QStringLiteral("cwd")) != cwd) {
                    done(false, workspaceId,
                         QCoreApplication::translate(
                             "BelkaBackend", "the terminal server is outdated; restart it to change the folder"));
                    return;
                }
                finish(response, done, workspaceId);
            });
}

void BelkaBackend::createTerminal(const QString& workspaceId, const QString& name, const QString& cwd,
                                  const QString& agentKind, Done done)
{
    QJsonObject params {{QStringLiteral("spaceId"), workspaceId},
                        {QStringLiteral("cols"), kColumns},
                        {QStringLiteral("rows"), kRows}};
    if (!name.isEmpty()) {
        params.insert(QStringLiteral("name"), name);
    }
    if (!cwd.isEmpty()) {
        params.insert(QStringLiteral("cwd"), cwd);
    }
    if (!agentKind.isEmpty()) {
        params.insert(QStringLiteral("command"), QJsonArray::fromStringList(QProcess::splitCommand(agentKind)));
    }
    request(QStringLiteral("terminal.create"), params,
            [done](const QJsonObject& response) { finish(response, done, resultId(response)); });
}

void BelkaBackend::renameTerminal(const QString& paneId, const QString& name, Done done)
{
    request(QStringLiteral("terminal.rename"),
            {{QStringLiteral("terminalId"), paneId}, {QStringLiteral("name"), name}},
            [done, paneId](const QJsonObject& response) { finish(response, done, paneId); });
}

void BelkaBackend::prompt(const QString& paneId, const QString& text, Done done)
{
    request(QStringLiteral("agent.prompt"),
            {{QStringLiteral("terminalId"), paneId}, {QStringLiteral("text"), text}},
            [done, paneId](const QJsonObject& response) { finish(response, done, paneId); });
}

bool BelkaBackend::supportsPlainTerminals() const
{
    return true;
}

void BelkaBackend::restartTerminal(const QString& paneId, bool resume, Done done)
{
    request(QStringLiteral("terminal.restart"),
            {{QStringLiteral("terminalId"), paneId},
             {QStringLiteral("resume"), resume},
             {QStringLiteral("cols"), kRestartColumns},
             {QStringLiteral("rows"), kRestartRows}},
            [this, done, paneId](const QJsonObject& response) {
                finish(response, done, paneId);
                if (response.contains(QStringLiteral("error"))) {
                    return;
                }
                if (const auto terminal = protocol::terminalFromJson(response.value(QStringLiteral("result")).toObject())) {
                    upsert(m_state.terminals, *terminal);
                    rebuildSnapshot();
                    emit snapshotChanged();
                }
            });
}

void BelkaBackend::closeTerminal(const QString& paneId, Done done)
{
    request(QStringLiteral("terminal.close"), {{QStringLiteral("terminalId"), paneId}},
            [this, done, paneId](const QJsonObject& response) {
                finish(response, done, paneId);
                if (response.contains(QStringLiteral("error"))) {
                    return;
                }
                removeById(m_state.terminals, paneId);
                rebuildSnapshot();
                emit snapshotChanged();
            });
}

void BelkaBackend::setTerminalPermissions(const QString& paneId, bool canWriteGeneral, Done done)
{
    request(QStringLiteral("terminal.setPermissions"),
            {{QStringLiteral("terminalId"), paneId}, {QStringLiteral("canWriteGeneral"), canWriteGeneral}},
            [this, done, paneId](const QJsonObject& response) {
                finish(response, done, paneId);
                if (response.contains(QStringLiteral("error"))) {
                    return;
                }
                if (const auto terminal = protocol::terminalFromJson(response.value(QStringLiteral("result")).toObject())) {
                    upsert(m_state.terminals, *terminal);
                    rebuildSnapshot();
                    emit snapshotChanged();
                }
            });
}

bool BelkaBackend::supportsAgentManager() const
{
    return true;
}

void BelkaBackend::forgetAgentCommand(const QString& paneId, Done done)
{
    request(QStringLiteral("agent.forgetCommand"), {{QStringLiteral("terminalId"), paneId}},
            [this, done, paneId](const QJsonObject& response) {
                finish(response, done, paneId);
                if (response.contains(QStringLiteral("error"))) {
                    return;
                }
                if (const auto terminal = protocol::terminalFromJson(response.value(QStringLiteral("result")).toObject())) {
                    upsert(m_state.terminals, *terminal);
                    rebuildSnapshot();
                    emit snapshotChanged();
                }
            });
}

void BelkaBackend::setTerminalManager(const QString& paneId, bool manager, Done done)
{
    request(QStringLiteral("terminal.setManager"),
            {{QStringLiteral("terminalId"), paneId}, {QStringLiteral("manager"), manager}},
            [this, done, paneId](const QJsonObject& response) {
                finish(response, done, paneId);
                if (response.contains(QStringLiteral("error"))) {
                    return;
                }
                if (const auto terminal = protocol::terminalFromJson(response.value(QStringLiteral("result")).toObject())) {
                    upsert(m_state.terminals, *terminal);
                    rebuildSnapshot();
                    emit snapshotChanged();
                }
            });
}

bool BelkaBackend::supportsSpaceClose() const
{
    return true;
}

void BelkaBackend::closeSpace(const QString& workspaceId, Done done)
{
    request(QStringLiteral("space.close"), {{QStringLiteral("spaceId"), workspaceId}},
            [this, done, workspaceId](const QJsonObject& response) {
                finish(response, done, workspaceId);
                if (response.contains(QStringLiteral("error")))
                    return;
                removeById(m_state.spaces, workspaceId);
                m_state.terminals.removeIf(
                    [&workspaceId](const protocol::Terminal& terminal) { return terminal.spaceId == workspaceId; });
                rebuildSnapshot();
                emit snapshotChanged();
            });
}

void BelkaBackend::shutdownServer(Done done)
{
    request(QStringLiteral("server.shutdown"), {},
            [done](const QJsonObject& response) { finish(response, done, {}); });
}

void BelkaBackend::restartServer()
{
    if (!m_connected || m_restarting) {
        return;
    }
    m_restarting = true;
    m_restartTimer.start(kRestartTimeoutMs);
    emit serverStateChanged();
    request(QStringLiteral("server.shutdown"), {}, [this](const QJsonObject& response) {
        const QJsonObject error = response.value(QStringLiteral("error")).toObject();
        if (!error.isEmpty() && error.value(QStringLiteral("code")).toString() != QLatin1String("disconnected")) {
            cancelRestart(describe(error));
        }
    });
}

QString BelkaBackend::serverVersion() const
{
    return m_serverVersion;
}

bool BelkaBackend::outdated() const
{
    return m_outdated;
}

bool BelkaBackend::isRestarting() const
{
    return m_restarting;
}

void BelkaBackend::handleRestartTimeout()
{
    cancelRestart(QCoreApplication::translate("BelkaBackend", "belka-server did not come back after the restart; trying again"));
}

void BelkaBackend::cancelRestart(const QString& message)
{
    if (!m_restarting) {
        return;
    }
    m_restarting = false;
    m_restartTimer.stop();
    emit serverStateChanged();
    if (!message.isEmpty()) {
        emit errorOccurred(message);
    }
}

bool BelkaBackend::supportsNotes() const
{
    return true;
}

void BelkaBackend::listNotes(const QString& boardId, NotesDone done)
{
    request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), boardId}},
            [done](const QJsonObject& response) { finishNotes(response, done); });
}

void BelkaBackend::listDoneNotes(const QString& boardId, NotesDone done)
{
    request(QStringLiteral("note.listDone"), {{QStringLiteral("boardId"), boardId}},
            [done](const QJsonObject& response) { finishNotes(response, done); });
}

void BelkaBackend::reopenNote(const QString& noteId, NoteDone done)
{
    request(QStringLiteral("note.reopen"), {{QStringLiteral("noteId"), noteId}},
            [done](const QJsonObject& response) { finishNote(response, done); });
}

void BelkaBackend::createNote(const protocol::Note& note, NoteDone done)
{
    QJsonObject params = noteFields(note);
    params.insert(QStringLiteral("boardId"), note.boardId);
    params.insert(QStringLiteral("x"), note.x);
    params.insert(QStringLiteral("y"), note.y);
    request(QStringLiteral("note.create"), params,
            [done](const QJsonObject& response) { finishNote(response, done); });
}

void BelkaBackend::updateNote(const protocol::Note& note, NoteDone done)
{
    QJsonObject params = noteFields(note);
    params.insert(QStringLiteral("noteId"), note.id);
    request(QStringLiteral("note.update"), params,
            [done](const QJsonObject& response) { finishNote(response, done); });
}

void BelkaBackend::setNoteLocked(const protocol::Note& note, bool locked, NoteDone done)
{
    QJsonObject params = noteFields(note);
    params.insert(QStringLiteral("noteId"), note.id);
    params.insert(QStringLiteral("locked"), locked);
    request(QStringLiteral("note.update"), params,
            [locked, done](const QJsonObject& response) {
                finishNote(response, [locked, done](bool ok, const protocol::Note& note, const QString& error) {
                    if (ok && note.locked != locked) {
                        done(false, {},
                             QCoreApplication::translate("BelkaBackend",
                                                         "The terminal server is outdated. Restart it to lock post-its."));
                        return;
                    }
                    done(ok, note, error);
                });
            });
}

void BelkaBackend::moveNote(const QString& noteId, int x, int y, NoteDone done)
{
    request(QStringLiteral("note.move"),
            {{QStringLiteral("noteId"), noteId}, {QStringLiteral("x"), x}, {QStringLiteral("y"), y}},
            [done](const QJsonObject& response) { finishNote(response, done); });
}

void BelkaBackend::doneNote(const QString& noteId, Done done)
{
    request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), noteId}},
            [done](const QJsonObject& response) {
                finish(response, done, resultString(response, QStringLiteral("undoToken")));
            });
}

void BelkaBackend::undoNote(const QString& undoToken, NoteDone done)
{
    request(QStringLiteral("note.undo"), {{QStringLiteral("undoToken"), undoToken}},
            [done](const QJsonObject& response) { finishNote(response, done); });
}

void BelkaBackend::enqueueNote(const QString& noteId, NotesDone done)
{
    request(QStringLiteral("note.enqueue"), {{QStringLiteral("noteId"), noteId}},
            [done](const QJsonObject& response) { finishNotes(response, done); });
}

void BelkaBackend::reorderNote(const QString& noteId, int position, NotesDone done)
{
    request(QStringLiteral("note.reorder"),
            {{QStringLiteral("noteId"), noteId}, {QStringLiteral("position"), position}},
            [done](const QJsonObject& response) { finishNotes(response, done); });
}

void BelkaBackend::dequeueNote(const QString& noteId, int x, int y, NotesDone done)
{
    request(QStringLiteral("note.dequeue"),
            {{QStringLiteral("noteId"), noteId}, {QStringLiteral("x"), x}, {QStringLiteral("y"), y}},
            [done](const QJsonObject& response) { finishNotes(response, done); });
}

bool BelkaBackend::supportsActivities() const
{
    return true;
}

void BelkaBackend::listActivities(const QString& spaceId, ActivitiesDone done)
{
    request(QStringLiteral("activity.list"), {{QStringLiteral("spaceId"), spaceId}},
            [done](const QJsonObject& response) {
                if (response.contains(QStringLiteral("error"))) {
                    done(false, {}, describe(response.value(QStringLiteral("error")).toObject()));
                    return;
                }
                QList<protocol::Activity> activities;
                for (const QJsonValue& value : response.value(QStringLiteral("result")).toObject()
                                                   .value(QStringLiteral("activities")).toArray()) {
                    if (const auto activity = protocol::activityFromJson(value.toObject())) {
                        activities.append(*activity);
                    }
                }
                done(true, activities, {});
            });
}

void BelkaBackend::createActivity(const QString& terminalId, const QString& text, ActivityDone done)
{
    request(QStringLiteral("activity.create"),
            {{QStringLiteral("terminalId"), terminalId}, {QStringLiteral("text"), text}},
            [done](const QJsonObject& response) { finishActivity(response, done); });
}

void BelkaBackend::startActivity(const QString& activityId, ActivityDone done)
{
    request(QStringLiteral("activity.start"), {{QStringLiteral("activityId"), activityId}},
            [done](const QJsonObject& response) { finishActivity(response, done); });
}

void BelkaBackend::doneActivity(const QString& activityId, Done done)
{
    request(QStringLiteral("activity.done"), {{QStringLiteral("activityId"), activityId}},
            [done](const QJsonObject& response) {
                finish(response, done, resultString(response, QStringLiteral("undoToken")));
            });
}

void BelkaBackend::undoActivity(const QString& undoToken, ActivityDone done)
{
    request(QStringLiteral("activity.undo"), {{QStringLiteral("undoToken"), undoToken}},
            [done](const QJsonObject& response) { finishActivity(response, done); });
}

bool BelkaBackend::supportsPullRequests() const
{
    return true;
}

void BelkaBackend::listPullRequests(const QString& spaceId, bool closed, PullRequestsDone done)
{
    request(QStringLiteral("pr.list"),
            {{QStringLiteral("spaceId"), spaceId}, {QStringLiteral("closed"), closed}},
            [done](const QJsonObject& response) { finishPullRequests(response, done); });
}

void BelkaBackend::discoverPullRequests(const QString& spaceId, PullRequestCandidatesDone done)
{
    request(QStringLiteral("pr.discover"), {{QStringLiteral("spaceId"), spaceId}},
            [done](const QJsonObject& response) { finishPullRequestCandidates(response, done); });
}

void BelkaBackend::pullRequestThreads(const QString& prId, PullRequestThreadsDone done)
{
    request(QStringLiteral("pr.threads"), {{QStringLiteral("prId"), prId}},
            [done](const QJsonObject& response) { finishPullRequestThreads(response, done); });
}

void BelkaBackend::addPullRequest(const QString& spaceId, const QString& url, PullRequestDone done,
                                  const QString& terminalId)
{
    QJsonObject params {{QStringLiteral("spaceId"), spaceId}, {QStringLiteral("url"), url}};
    if (!terminalId.isEmpty()) {
        params.insert(QStringLiteral("terminalId"), terminalId);
    }
    request(QStringLiteral("pr.add"), params,
            [done](const QJsonObject& response) { finishPullRequest(response, done); });
}

void BelkaBackend::removePullRequest(const QString& prId, Done done)
{
    request(QStringLiteral("pr.remove"), {{QStringLiteral("prId"), prId}},
            [done, prId](const QJsonObject& response) { finish(response, done, prId); });
}

void BelkaBackend::markPullRequestSeen(const QString& prId, PullRequestDone done)
{
    request(QStringLiteral("pr.seen"), {{QStringLiteral("prId"), prId}},
            [done](const QJsonObject& response) { finishPullRequest(response, done); });
}

void BelkaBackend::reopenPullRequest(const QString& prId, PullRequestDone done)
{
    request(QStringLiteral("pr.reopen"), {{QStringLiteral("prId"), prId}},
            [done](const QJsonObject& response) { finishPullRequest(response, done); });
}

void BelkaBackend::refreshPullRequests(const QString& spaceId, Done done)
{
    request(QStringLiteral("pr.refresh"), {{QStringLiteral("spaceId"), spaceId}},
            [done, spaceId](const QJsonObject& response) { finish(response, done, spaceId); });
}

void BelkaBackend::deleteActivity(const QString& activityId, Done done)
{
    request(QStringLiteral("activity.delete"), {{QStringLiteral("activityId"), activityId}},
            [done, activityId](const QJsonObject& response) { finish(response, done, activityId); });
}

bool BelkaBackend::supportsAgentWorktrees() const
{
    return true;
}

void BelkaBackend::listAgentWorktrees(const QString& spaceId, WorktreesDone done)
{
    request(QStringLiteral("worktree.list"), {{QStringLiteral("spaceId"), spaceId}},
            [done](const QJsonObject& response) { finishWorktrees(response, done); });
}

void BelkaBackend::setAgentWorktree(const QString& terminalId, const QString& path, const QString& base, WorktreesDone done)
{
    request(QStringLiteral("worktree.set"),
            {{QStringLiteral("terminalId"), terminalId}, {QStringLiteral("path"), path}, {QStringLiteral("base"), base}},
            [done](const QJsonObject& response) { finishWorktrees(response, done); });
}

void BelkaBackend::clearAgentWorktree(const QString& terminalId, const QString& path, WorktreesDone done)
{
    request(QStringLiteral("worktree.clear"),
            {{QStringLiteral("terminalId"), terminalId}, {QStringLiteral("path"), path}},
            [done](const QJsonObject& response) { finishWorktrees(response, done); });
}

void BelkaBackend::connectSocket()
{
    if (m_socket->state() != QLocalSocket::UnconnectedState) {
        return;
    }
    m_socket->connectToServer(m_onLegacySocket ? m_legacySocketPath : protocol::defaultSocketPath());
}

void BelkaBackend::handleConnected()
{
    if (!protocol::serverOwnedByCurrentUser(*m_socket)) {
        m_socket->abort();
        if (!m_warned) {
            m_warned = true;
            emit errorOccurred(QCoreApplication::translate("BelkaBackend", "belka-server pipe is owned by another user"));
        }
        handleConnectFailed();
        return;
    }
    if (m_onLegacySocket) {
        qputenv("BELKA_SOCKET_PATH", m_legacySocketPath.toLocal8Bit());
    }
    m_connected = true;
    m_warned = false;
    m_outdatedDetail.clear();
    m_outdated = false;
    m_serverVersion.clear();
    m_restarting = false;
    m_restartTimer.stop();
    emit connectedChanged(true);
    request(QStringLiteral("events.subscribe"), {}, [](const QJsonObject&) {});
    request(QStringLiteral("state.snapshot"), {}, [this](const QJsonObject& response) {
        if (response.contains(QStringLiteral("error"))) {
            emit errorOccurred(describe(response.value(QStringLiteral("error")).toObject()));
            return;
        }
        applySnapshot(response.value(QStringLiteral("result")).toObject());
    });
    request(QStringLiteral("server.info"), {}, [this](const QJsonObject& response) { checkServerInfo(response); });
}

void BelkaBackend::checkServerInfo(const QJsonObject& response)
{
    const QJsonObject info = response.contains(QStringLiteral("error"))
                                 ? QJsonObject()
                                 : response.value(QStringLiteral("result")).toObject();
    m_serverVersion = info.value(QStringLiteral("version")).toString();
    m_outdated = isServerOutdated(info, installed::serverBinary(QCoreApplication::applicationDirPath()));
    if (m_outdated) {
        m_outdatedDetail = outdatedDetailText();
        emit serverOutdated(m_outdatedDetail);
    }
    emit serverStateChanged();
}

void BelkaBackend::handleDisconnected()
{
    if (!m_connected) {
        return;
    }
    m_connected = false;
    if (m_onLegacySocket) {
        m_onLegacySocket = false;
        qunsetenv("BELKA_SOCKET_PATH");
    }
    m_pending.clear();
    failPending();
    emit connectedChanged(false);
    m_retryTimer.start(kReconnectMs);
}

void BelkaBackend::handleSocketError()
{
    if (!m_connected) {
        handleConnectFailed();
    }
}

void BelkaBackend::handleConnectFailed()
{
    m_onLegacySocket = !m_onLegacySocket && !m_legacySocketPath.isEmpty();
    if (m_onLegacySocket) {
        m_retryTimer.start(0);
        return;
    }
    if (!m_lastLaunch.isValid() || m_lastLaunch.elapsed() >= kLaunchGapMs) {
        m_lastLaunch.start();
#ifdef Q_OS_WIN
        const bool started = startServerDetached(serverExecutable());
#else
        const bool started = QProcess::startDetached(serverExecutable(), {});
#endif
        if (!started) {
            emit errorOccurred(QCoreApplication::translate("BelkaBackend", "could not start belka-server"));
        }
        if (installed::serverOutsideInstall() && !m_installWarned) {
            m_installWarned = true;
            emit errorOccurred(QCoreApplication::translate("BelkaBackend", "belka-server is running from inside the AppImage: it stops when the window closes. "
                                              "Run install.sh to fix it."));
        }
    }
    const bool inWindow = m_lastLaunch.elapsed() < kStartupWindowMs;
    if (!inWindow && !m_warned) {
        m_warned = true;
        emit errorOccurred(QCoreApplication::translate("BelkaBackend", "belka-server is not responding; trying again"));
    }
    m_retryTimer.start(inWindow ? kFastRetryMs : kReconnectMs);
}

void BelkaBackend::handleReadyRead()
{
    m_pending.append(m_socket->readAll());
    for (qsizetype newline = m_pending.indexOf('\n'); newline >= 0; newline = m_pending.indexOf('\n')) {
        const QByteArray line = m_pending.left(newline);
        m_pending.remove(0, newline + 1);
        handleLine(line);
    }
}

void BelkaBackend::handleLine(const QByteArray& line)
{
    const QJsonObject message = QJsonDocument::fromJson(line).object();
    if (message.contains(QStringLiteral("event"))) {
        handleEvent(message.value(QStringLiteral("event")).toString(),
                    message.value(QStringLiteral("data")).toObject());
        return;
    }
    const auto it = m_replies.find(message.value(QStringLiteral("id")).toInt());
    if (it == m_replies.end()) {
        return;
    }
    const Reply reply = it.value();
    m_replies.erase(it);
    reply(message);
}

void BelkaBackend::handleEvent(const QString& name, const QJsonObject& data)
{
    if (name == QLatin1String("space.created") || name == QLatin1String("space.updated")) {
        const auto space = protocol::spaceFromJson(data);
        if (!space) {
            return;
        }
        upsert(m_state.spaces, *space);
    } else if (name == QLatin1String("space.closed")) {
        const QString spaceId = data.value(QStringLiteral("spaceId")).toString();
        removeById(m_state.spaces, spaceId);
        m_state.terminals.removeIf([&spaceId](const protocol::Terminal& terminal) { return terminal.spaceId == spaceId; });
    } else if (name == QLatin1String("terminal.created")) {
        const auto terminal = protocol::terminalFromJson(data);
        if (!terminal) {
            return;
        }
        upsert(m_state.terminals, *terminal);
    } else if (name == QLatin1String("terminal.updated")) {
        const auto terminal = protocol::terminalFromJson(data);
        if (!terminal) {
            return;
        }
        if (updateTerminalOnly(*terminal)) {
            emit terminalChanged(terminal->id);
            return;
        }
        upsert(m_state.terminals, *terminal);
    } else if (name == QLatin1String("terminal.closed")) {
        removeById(m_state.terminals, data.value(QStringLiteral("terminalId")).toString());
    } else if (name == QLatin1String("terminal.status_changed")) {
        const QString terminalId = data.value(QStringLiteral("terminalId")).toString();
        const QString status = data.value(QStringLiteral("status")).toString();
        for (protocol::Terminal& terminal : m_state.terminals) {
            if (terminal.id != terminalId) {
                continue;
            }
            terminal.status = protocol::statusFromString(status);
            terminal.agent = data.value(QStringLiteral("agent")).toString();
            emit agentStatusChanged(terminalId, model::agentStatusFromString(status));
            if (!patchAgent(terminal)) {
                break;
            }
            emit terminalChanged(terminalId);
            return;
        }
    } else if (name == QLatin1String("note.created") || name == QLatin1String("note.updated")) {
        if (const auto note = protocol::noteFromJson(data)) {
            emit noteChanged(*note);
        }
        return;
    } else if (name == QLatin1String("note.done")) {
        emit noteDone(data.value(QStringLiteral("noteId")).toString(), data.value(QStringLiteral("boardId")).toString(),
                      data.value(QStringLiteral("title")).toString(),
                      data.value(QStringLiteral("byTerminalId")).toString());
        return;
    } else if (name == QLatin1String("activity.changed")) {
        if (const auto activity = protocol::activityFromJson(data.value(QStringLiteral("activity")).toObject())) {
            emit activityChanged(*activity);
        }
        return;
    } else if (name == QLatin1String("activity.removed")) {
        emit activityRemoved(data.value(QStringLiteral("activityId")).toString(),
                             data.value(QStringLiteral("terminalId")).toString(),
                             data.value(QStringLiteral("text")).toString(),
                             data.value(QStringLiteral("byTerminalId")).toString());
        return;
    } else if (name == QLatin1String("pr.changed")) {
        if (const auto pr = protocol::pullRequestFromJson(data.value(QStringLiteral("pr")).toObject())) {
            emit pullRequestChanged(*pr);
        }
        return;
    } else if (name == QLatin1String("pr.removed")) {
        emit pullRequestRemoved(data.value(QStringLiteral("prId")).toString(),
                                data.value(QStringLiteral("spaceId")).toString());
        return;
    } else if (name == QLatin1String("pr.syncError")) {
        emit pullRequestSyncError(data.value(QStringLiteral("spaceId")).toString(),
                                  data.value(QStringLiteral("code")).toString(),
                                  data.value(QStringLiteral("message")).toString());
        return;
    } else if (name == QLatin1String("worktree.changed")) {
        emit agentWorktreesChanged(data.value(QStringLiteral("spaceId")).toString());
        return;
    } else {
        return;
    }
    rebuildSnapshot();
    emit snapshotChanged();
}

void BelkaBackend::applySnapshot(const QJsonObject& state)
{
    if (const auto snapshot = protocol::snapshotFromJson(state)) {
        m_state = *snapshot;
    }
    rebuildSnapshot();
    emit snapshotChanged();
}

void BelkaBackend::rebuildSnapshot()
{
    m_snapshot = toModelSnapshot(m_state);
}

bool BelkaBackend::updateTerminalOnly(const protocol::Terminal& terminal)
{
    for (protocol::Terminal& current : m_state.terminals) {
        if (current.id != terminal.id) {
            continue;
        }
        if (!sameLayout(current, terminal) || !patchAgent(terminal)) {
            return false;
        }
        current = terminal;
        return true;
    }
    return false;
}

bool BelkaBackend::patchAgent(const protocol::Terminal& terminal)
{
    for (model::Agent& agent : m_snapshot.agents) {
        if (agent.paneId == terminal.id) {
            agent = toModelAgent(terminal);
            return true;
        }
    }
    return false;
}

void BelkaBackend::request(const QString& method, const QJsonObject& params, Reply reply)
{
    if (!m_connected) {
        reply(failure(QStringLiteral("not_connected"), QCoreApplication::translate("BelkaBackend", "belka-server is not connected")));
        return;
    }
    const int id = ++m_nextId;
    m_replies.insert(id, [this, reply = std::move(reply)](const QJsonObject& response) {
        reply(withOutdatedHint(response, m_outdatedDetail));
    });
    m_socket->write(protocol::encodeLine({{QStringLiteral("id"), id},
                                          {QStringLiteral("method"), method},
                                          {QStringLiteral("params"), params}}));
}

void BelkaBackend::failPending()
{
    const QHash<int, Reply> replies = std::exchange(m_replies, {});
    for (const Reply& reply : replies) {
        reply(failure(QStringLiteral("disconnected"), QCoreApplication::translate("BelkaBackend", "connection to belka-server dropped")));
    }
}

QString serverErrorText(const QJsonObject& error)
{
    return describe(error);
}

}
