#include "perf/perflog.h"
#include "server/serverstate.h"

#include "server/agentdetector.h"
#include "server/serverlog.h"
#include "server/terminalsession.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>

namespace belka::server {

namespace {

constexpr int kMaxTerminalSize = 1000;
constexpr int kCloseGraceMs = 2000;
constexpr int kSubmitDelayMs = 150;
constexpr int kMetaIntervalMs = 1000;
constexpr int kClosedPullRequestDays = 7;

bool validSize(int cols, int rows)
{
    return cols >= 1 && cols <= kMaxTerminalSize && rows >= 1 && rows <= kMaxTerminalSize;
}

QByteArray newToken()
{
    QByteArray bytes(32, Qt::Uninitialized);
    for (char& byte : bytes) {
        byte = static_cast<char>(QRandomGenerator::system()->generate() & 0xFF);
    }
    return bytes.toHex();
}

bool sameToken(const QByteArray& expected, const QByteArray& candidate)
{
    if (expected.size() != candidate.size()) {
        return false;
    }
    unsigned char difference = 0;
    for (qsizetype i = 0; i < expected.size(); ++i) {
        difference |= static_cast<unsigned char>(expected.at(i) ^ candidate.at(i));
    }
    return difference == 0;
}

QString defaultShell()
{
#ifdef Q_OS_WIN
    return QStringLiteral("powershell.exe");
#else
    const QString shell = qEnvironmentVariable("SHELL");
    return shell.isEmpty() ? QStringLiteral("/bin/sh") : shell;
#endif
}

bool isShellName(const QString& name)
{
    static const QStringList shells {QStringLiteral("sh"),   QStringLiteral("bash"), QStringLiteral("zsh"),
                                     QStringLiteral("fish"), QStringLiteral("dash"), QStringLiteral("ksh"),
                                     QStringLiteral("tcsh"), QStringLiteral("csh")};
    return !name.isEmpty() && (name == QFileInfo(defaultShell()).fileName() || shells.contains(name));
}

bool isPlainShell(const QStringList& command)
{
    if (command.isEmpty()) {
        return true;
    }
    return command.size() == 1 && (command.first() == defaultShell() || isShellName(QFileInfo(command.first()).fileName()));
}

Problem agentCommandError(const QStringList& command)
{
    if (command.isEmpty() || command.first().isEmpty()) {
        return {QStringLiteral("command_empty"), QStringLiteral("command is empty")};
    }
    if (agentForProcess(command.first()).isEmpty()) {
        return {QStringLiteral("command_not_known_agent"),
                QStringLiteral("command must start with a known agent, such as claude or codex")};
    }
    static const QString metacharacters = QStringLiteral(";&|`<>\r\n\"'\\");
    for (const QString& argument : command) {
        const bool unsafe = argument.contains(QStringLiteral("$(")) ||
                            std::any_of(argument.cbegin(), argument.cend(),
                                        [](QChar c) { return metacharacters.contains(c); });
        if (unsafe) {
            return {QStringLiteral("command_shell_characters"),
                    QStringLiteral("command contains disallowed shell characters")};
        }
    }
    return {};
}

#ifdef Q_OS_WIN
QString shellQuoted(const QString& argument)
{
    static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9_./:=+-][A-Za-z0-9_./:=@%+-]*$"));
    if (safe.match(argument).hasMatch()) {
        return argument;
    }
    QString quoted;
    for (const QChar c : argument) {
        quoted += c;
        if (c == QLatin1Char('\'') || c == QChar(0x2018) || c == QChar(0x2019) || c == QChar(0x201A)
            || c == QChar(0x201B)) {
            quoted += c;
        }
    }
    return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}
#else
QString shellQuoted(const QString& argument)
{
    static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9_./:=@%+-]+$"));
    if (safe.match(argument).hasMatch()) {
        return argument;
    }
    QString quoted = argument;
    quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}
#endif

QByteArray shellLine(const QStringList& command)
{
    QStringList words;
    words.reserve(command.size());
    for (const QString& argument : command) {
        words.append(shellQuoted(argument));
    }
#ifdef Q_OS_WIN
    if (!words.isEmpty() && words.first() != command.first()) {
        words.first().prepend(QStringLiteral("& "));
    }
#endif
    return words.join(QLatin1Char(' ')).toUtf8() + '\r';
}

QString logPathFor(const QString& dataDir)
{
    return dataDir + QStringLiteral("/server.log");
}

QJsonValue nullableText(const QString& value)
{
    return value.isEmpty() ? QJsonValue() : QJsonValue(value);
}

const QStringList& noteColors()
{
    static const QStringList colors {QStringLiteral("yellow"), QStringLiteral("blue"), QStringLiteral("green"),
                                     QStringLiteral("pink"), QStringLiteral("gray")};
    return colors;
}

QJsonObject visibleJson(const protocol::PullRequest& pr)
{
    QJsonObject json = protocol::toJson(pr);
    json.remove(QStringLiteral("syncedAt"));
    return json;
}

QString nowIso()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

QString worktreeKey(const QString& path)
{
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return canonical.isEmpty() ? path : canonical;
}

bool isGitWorktree(const QString& canonicalPath)
{
    return QFileInfo(canonicalPath).isDir() && QFileInfo::exists(canonicalPath + QStringLiteral("/.git"));
}

QJsonObject worktreeChange(const QString& spaceId)
{
    return {{QStringLiteral("spaceId"), spaceId}};
}

Problem noteProblem(const protocol::Note& note)
{
    if (note.title.trimmed().isEmpty()) {
        return {QStringLiteral("note_title_empty"), QStringLiteral("post-it title is empty")};
    }
    if (!noteColors().contains(note.color)) {
        return {QStringLiteral("note_color_unknown"), QStringLiteral("unknown post-it color: %1").arg(note.color)};
    }
    return {};
}

QStringList queueOrder(const QList<protocol::Note>& board)
{
    QList<protocol::Note> queued;
    for (const protocol::Note& note : board) {
        if (note.queuePosition > 0) {
            queued.append(note);
        }
    }
    std::stable_sort(queued.begin(), queued.end(), [](const protocol::Note& left, const protocol::Note& right) {
        return left.queuePosition < right.queuePosition;
    });
    QStringList order;
    for (const protocol::Note& note : std::as_const(queued)) {
        order.append(note.id);
    }
    return order;
}

void setQueueOrder(QList<protocol::Note>& board, const QStringList& order)
{
    for (protocol::Note& note : board) {
        const qsizetype index = order.indexOf(note.id);
        note.queuePosition = index < 0 ? 0 : static_cast<int>(index) + 1;
    }
}

QStringList cleanList(const QStringList& values)
{
    QStringList cleaned;
    for (const QString& value : values) {
        const QString trimmed = value.trimmed();
        if (!trimmed.isEmpty()) {
            cleaned.append(trimmed);
        }
    }
    return cleaned;
}

}

ServerState::ServerState(const QString& dataDir, const QString& socketPath, QObject* parent)
    : QObject(parent), m_dataDir(dataDir), m_socketPath(socketPath), m_store(std::make_unique<Store>(dataDir))
{
    if (!m_store->isOpen()) {
        m_error = m_store->errorText();
        return;
    }
    for (const protocol::Space& space : m_store->loadSpaces()) {
        m_spaces.insert(space.id, space);
    }
    for (const StoredTerminal& stored : m_store->loadTerminals()) {
        protocol::Terminal terminal = stored.terminal;
        terminal.agentCommand = isPlainShell(stored.command) ? QString() : stored.command.join(QLatin1Char(' '));
        m_terminals.insert(terminal.id, Entry {terminal, stored.command, nullptr, {}, {}, false});
    }
    m_prSync = std::make_unique<PrSync>();
    m_prSync->setJobProvider([this](const QString& spaceId) { return pullRequestJob(spaceId); });
    m_prSync->setSpacesProvider([this] {
        QStringList spaceIds;
        for (auto it = m_spaces.constBegin(); it != m_spaces.constEnd(); ++it) {
            spaceIds.append(it.key());
        }
        return spaceIds;
    });
    m_prSync->setResultHandler([this](const PrSyncOutcome& outcome) { applyPullRequestSync(outcome); });
    m_ready = true;
    log(QStringLiteral("estado carregado: %1 spaces, %2 terminais").arg(m_spaces.size()).arg(m_terminals.size()));
}

ServerState::~ServerState() = default;

bool ServerState::isReady() const
{
    return m_ready;
}

QString ServerState::errorText() const
{
    return m_error;
}

protocol::Snapshot ServerState::snapshot() const
{
    protocol::Snapshot result;
    result.spaces = m_spaces.values();
    std::sort(result.spaces.begin(), result.spaces.end(),
              [](const protocol::Space& a, const protocol::Space& b) { return a.order < b.order; });
    for (const Entry& entry : m_terminals) {
        result.terminals.append(entry.terminal);
    }
    std::sort(result.terminals.begin(), result.terminals.end(),
              [](const protocol::Terminal& a, const protocol::Terminal& b) { return a.order < b.order; });
    return result;
}

Result<protocol::Space> ServerState::createSpace(const QString& name, const QString& cwd)
{
    using R = Result<protocol::Space>;
    if (name.trimmed().isEmpty()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("space_name_empty"), QStringLiteral("space name is empty"));
    }
    if (!QFileInfo(cwd).isDir()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("space_folder_missing"), QStringLiteral("space folder does not exist"));
    }
    protocol::Space space;
    space.id = m_store->nextId(QStringLiteral("s"));
    if (space.id.isEmpty()) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("id_generation_failed"), QStringLiteral("could not generate an id"));
    }
    space.name = name.trimmed();
    space.cwd = cwd;
    int order = 0;
    for (const protocol::Space& existing : std::as_const(m_spaces)) {
        order = std::max(order, existing.order + 1);
    }
    space.order = order;
    if (!m_store->saveSpace(space)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    m_spaces.insert(space.id, space);
    emit spaceCreated(protocol::toJson(space));
    return R::success(space);
}

Result<protocol::Space> ServerState::renameSpace(const QString& spaceId, const QString& name)
{
    using R = Result<protocol::Space>;
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    if (name.trimmed().isEmpty()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("space_name_empty"), QStringLiteral("space name is empty"));
    }
    protocol::Space space = m_spaces.value(spaceId);
    space.name = name.trimmed();
    if (!m_store->saveSpace(space)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    m_spaces.insert(spaceId, space);
    emit spaceUpdated(protocol::toJson(space));
    return R::success(space);
}

Result<protocol::Space> ServerState::configureSpace(const QString& spaceId, const QStringList& worktreePatterns,
                                                   const std::optional<QString>& cwd)
{
    using R = Result<protocol::Space>;
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    protocol::Space space = m_spaces.value(spaceId);
    if (cwd) {
        const QString folder = QDir::cleanPath(cwd->trimmed());
        if (folder != QDir::cleanPath(space.cwd) && (!QDir::isAbsolutePath(folder) || !QFileInfo(folder).isDir())) {
            return R::failure(QStringLiteral("bad_request"), QStringLiteral("space_folder_missing"),
                              QStringLiteral("space folder does not exist"));
        }
        space.cwd = folder;
    }
    space.worktreePatterns.clear();
    for (const QString& pattern : worktreePatterns) {
        const QString trimmed = pattern.trimmed();
        if (!trimmed.isEmpty()) {
            space.worktreePatterns.append(trimmed);
        }
    }
    if (!m_store->saveSpace(space)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    m_spaces.insert(spaceId, space);
    emit spaceUpdated(protocol::toJson(space));
    return R::success(space);
}

Result<Empty> ServerState::closeSpace(const QString& spaceId)
{
    using R = Result<Empty>;
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    QStringList owned;
    for (const Entry& entry : std::as_const(m_terminals)) {
        if (entry.terminal.spaceId == spaceId) {
            owned.append(entry.terminal.id);
        }
    }
    for (const QString& terminalId : owned) {
        closeTerminal(terminalId);
    }
    const bool hadWorktrees = !m_store->loadAgentWorktreesOfSpace(spaceId).isEmpty();
    if (!m_store->deleteNotesOfBoard(spaceId) || !m_store->deleteActivitiesOfSpace(spaceId)
        || !m_store->deletePullRequestsOfSpace(spaceId) || !m_store->deleteAgentWorktreesOfSpace(spaceId)
        || !m_store->deleteSpace(spaceId)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    if (hadWorktrees) {
        emit agentWorktreesChanged(worktreeChange(spaceId));
    }
    for (auto it = m_undos.begin(); it != m_undos.end();) {
        if (it->note.boardId == spaceId) {
            it = m_undos.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = m_activityUndos.begin(); it != m_activityUndos.end();) {
        if (it->activity.spaceId == spaceId) {
            it = m_activityUndos.erase(it);
        } else {
            ++it;
        }
    }
    m_spaces.remove(spaceId);
    emit spaceClosed(QJsonObject {{QStringLiteral("spaceId"), spaceId}});
    return R::success(Empty {});
}

Result<protocol::Terminal> ServerState::createTerminal(const QString& spaceId, const QString& name, const QString& cwd,
                                                       const QStringList& command, int cols, int rows)
{
    using R = Result<protocol::Terminal>;
    const perf::Span span(QStringLiteral("terminal.open.create"), name);
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    if (!validSize(cols, rows)) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("invalid_terminal_size"), QStringLiteral("invalid terminal size"));
    }
    const QString workDir = cwd.isEmpty() ? m_spaces.value(spaceId).cwd : cwd;
    if (!QFileInfo(workDir).isDir()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_folder_missing"), QStringLiteral("terminal folder does not exist"));
    }
    const QStringList argv = command.isEmpty() ? QStringList {defaultShell()} : command;
    if (argv.first().trimmed().isEmpty()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("command_empty"), QStringLiteral("command is empty"));
    }

    Entry entry;
    entry.terminal.id = m_store->nextId(QStringLiteral("t"));
    if (entry.terminal.id.isEmpty()) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("id_generation_failed"), QStringLiteral("could not generate an id"));
    }
    entry.terminal.spaceId = spaceId;
    entry.terminal.name = name.trimmed().isEmpty() ? QFileInfo(argv.first()).fileName() : name.trimmed();
    entry.terminal.cwd = workDir;
    entry.terminal.cols = cols;
    entry.terminal.rows = rows;
    entry.terminal.alive = true;
    int order = 0;
    for (const Entry& existing : std::as_const(m_terminals)) {
        if (existing.terminal.spaceId == spaceId) {
            order = std::max(order, existing.terminal.order + 1);
        }
    }
    entry.terminal.order = order;
    entry.command = argv;
    entry.terminal.agentCommand = isPlainShell(argv) ? QString() : argv.join(QLatin1Char(' '));

    if (!m_store->saveTerminal({entry.terminal, entry.command})) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    entry.token = newToken();
    entry.session = launch(entry.terminal, argv, entry.token);
    if (!entry.session) {
        m_store->deleteTerminal(entry.terminal.id);
        return R::failure(QStringLiteral("spawn_failed"), QStringLiteral("terminal_spawn_failed"), QStringLiteral("could not open the terminal"));
    }
    m_terminals.insert(entry.terminal.id, entry);
    emit terminalCreated(protocol::toJson(entry.terminal));
    return R::success(entry.terminal);
}

Result<protocol::Terminal> ServerState::renameTerminal(const QString& terminalId, const QString& name)
{
    using R = Result<protocol::Terminal>;
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (name.trimmed().isEmpty()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_name_empty"), QStringLiteral("terminal name is empty"));
    }
    it->terminal.name = name.trimmed();
    if (!persist(*it)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit terminalUpdated(protocol::toJson(it->terminal));
    return R::success(it->terminal);
}

Result<Empty> ServerState::closeTerminal(const QString& terminalId)
{
    using R = Result<Empty>;
    const auto it = m_terminals.constFind(terminalId);
    if (it == m_terminals.constEnd()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    const bool hadWorktrees = !m_store->loadAgentWorktrees(terminalId).isEmpty();
    if (!m_store->deleteTerminal(terminalId) || !m_store->deleteActivitiesOfTerminal(terminalId)
        || !m_store->clearPullRequestsTerminal(terminalId) || !m_store->deleteAgentWorktreesOfTerminal(terminalId)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    for (auto undo = m_activityUndos.begin(); undo != m_activityUndos.end();) {
        if (undo->activity.terminalId == terminalId) {
            undo = m_activityUndos.erase(undo);
        } else {
            ++undo;
        }
    }
    TerminalSession* session = it->session;
    const QString spaceId = it->terminal.spaceId;
    m_terminals.remove(terminalId);
    if (session) {
        retire(session);
    }
    emit terminalClosed(QJsonObject {{QStringLiteral("terminalId"), terminalId}, {QStringLiteral("spaceId"), spaceId}});
    if (hadWorktrees) {
        emit agentWorktreesChanged(worktreeChange(spaceId));
    }
    return R::success(Empty {});
}

Result<Empty> ServerState::resizeTerminal(const QString& terminalId, int cols, int rows)
{
    using R = Result<Empty>;
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (!validSize(cols, rows)) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("invalid_terminal_size"), QStringLiteral("invalid terminal size"));
    }
    it->terminal.cols = cols;
    it->terminal.rows = rows;
    if (it->session) {
        it->session->resize(QSize(cols, rows));
    }
    return R::success(Empty {});
}

Result<protocol::Terminal> ServerState::restartTerminal(const QString& terminalId, bool resume, int cols, int rows)
{
    using R = Result<protocol::Terminal>;
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (it->terminal.alive) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_still_running"), QStringLiteral("terminal is still running"));
    }
    if (!validSize(cols, rows)) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("invalid_terminal_size"), QStringLiteral("invalid terminal size"));
    }
    QStringList command = it->command;
    if (resume) {
        if (it->terminal.agentSession.isEmpty()) {
            return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_without_agent_session"), QStringLiteral("terminal has no agent session"));
        }
        command = {QStringLiteral("claude"), QStringLiteral("--resume"), it->terminal.agentSession};
    }
    protocol::Terminal next = it->terminal;
    next.cols = cols;
    next.rows = rows;
    const QByteArray token = newToken();
    TerminalSession* session = launch(next, command, token);
    if (!session) {
        return R::failure(QStringLiteral("spawn_failed"), QStringLiteral("terminal_spawn_failed"), QStringLiteral("could not open the terminal"));
    }
    it->session = session;
    it->token = token;
    it->terminal = next;
    it->terminal.alive = true;
    it->terminal.exitCode.reset();
    it->terminal.status = protocol::Status::Unknown;
    it->terminal.blockedReason.clear();
    emit terminalUpdated(protocol::toJson(it->terminal));
    return R::success(it->terminal);
}

Result<QString> ServerState::readTerminal(const QString& terminalId, int lines) const
{
    using R = Result<QString>;
    const auto it = m_terminals.constFind(terminalId);
    if (it == m_terminals.constEnd()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (!it->session) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_not_running"), QStringLiteral("terminal is not running"));
    }
    return R::success(it->session->readText(qBound(1, lines, 5000)));
}

Result<Empty> ServerState::prompt(const QString& terminalId, const QString& text)
{
    using R = Result<Empty>;
    const auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (it->terminal.agent.isEmpty()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_not_agent"), QStringLiteral("terminal is not an agent"));
    }
    if (it->terminal.status == protocol::Status::Blocked) {
        return R::failure(QStringLiteral("agent_blocked"), QStringLiteral("agent_waiting_confirmation"), QStringLiteral("agent is waiting for confirmation"));
    }
    if (!it->session) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_not_running"), QStringLiteral("terminal is not running"));
    }
    if (it->submitPending) {
        it->queuedPrompts.append(text.toUtf8());
    } else {
        writePrompt(terminalId, text.toUtf8());
    }
    return R::success(Empty {});
}

void ServerState::writePrompt(const QString& terminalId, const QByteArray& text)
{
    Entry& entry = m_terminals[terminalId];
    entry.session->write(text);
    entry.submitPending = true;
    const QPointer<TerminalSession> session = entry.session;
    QTimer::singleShot(kSubmitDelayMs, this, [this, terminalId, session] {
        if (!promptSessionIsCurrent(terminalId, session)) {
            return;
        }
        session->write(QByteArrayLiteral("\r"));
        QTimer::singleShot(kSubmitDelayMs, this, [this, terminalId, session] {
            if (!promptSessionIsCurrent(terminalId, session)) {
                return;
            }
            Entry& submitted = m_terminals[terminalId];
            submitted.submitPending = false;
            if (submitted.terminal.status == protocol::Status::Blocked) {
                submitted.queuedPrompts.clear();
            } else if (!submitted.queuedPrompts.isEmpty()) {
                writePrompt(terminalId, submitted.queuedPrompts.takeFirst());
            }
        });
    });
}

bool ServerState::promptSessionIsCurrent(const QString& terminalId, const QPointer<TerminalSession>& session)
{
    const auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return false;
    }
    if (session && it->session == session.data()) {
        return true;
    }
    it->submitPending = false;
    it->queuedPrompts.clear();
    return false;
}

Result<Empty> ServerState::report(const QString& terminalId, const QString& status, const QString& agentSession)
{
    using R = Result<Empty>;
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    const protocol::Status parsed = protocol::statusFromString(status);
    if (parsed == protocol::Status::Unknown) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("invalid_status"), QStringLiteral("invalid status"));
    }
    if (!it->session) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_not_running"), QStringLiteral("terminal is not running"));
    }
    if (!agentSession.isEmpty() && agentSession != it->terminal.agentSession) {
        it->terminal.agentSession = agentSession;
        if (!persist(*it)) {
            return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
        }
    }
    it->session->report(parsed, QDateTime::currentDateTime());
    return R::success(Empty {});
}

bool ServerState::boardExists(const QString& boardId) const
{
    return boardId == QLatin1String(protocol::kGeneralBoard) || m_spaces.contains(boardId);
}

void ServerState::setUndoWindowMs(int milliseconds)
{
    m_undoWindowMs = milliseconds;
}

Result<QList<protocol::Note>> ServerState::listNotes(const QString& boardId) const
{
    using R = Result<QList<protocol::Note>>;
    if (!boardExists(boardId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("board_not_found"), QStringLiteral("board not found"));
    }
    return R::success(m_store->loadNotes(boardId));
}

Result<protocol::Note> ServerState::createNote(protocol::Note draft)
{
    using R = Result<protocol::Note>;
    if (!boardExists(draft.boardId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("board_not_found"), QStringLiteral("board not found"));
    }
    draft.title = draft.title.trimmed();
    draft.tags = cleanList(draft.tags);
    draft.links = cleanList(draft.links);
    if (const Problem problem = noteProblem(draft)) {
        return R::failure(QStringLiteral("bad_request"), problem.key, problem.message);
    }
    draft.id = m_store->nextId(QStringLiteral("n"));
    if (draft.id.isEmpty()) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("id_generation_failed"), QStringLiteral("could not generate an id"));
    }
    draft.createdAt = nowIso();
    draft.updatedAt = draft.createdAt;
    if (!m_store->saveNote(draft)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit noteCreated(protocol::toJson(draft));
    return R::success(draft);
}

Result<protocol::Note> ServerState::updateNote(const QString& noteId, const NotePatch& patch)
{
    using R = Result<protocol::Note>;
    std::optional<protocol::Note> current = m_store->loadNote(noteId);
    if (!current || !current->doneAt.isEmpty()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("note_not_found"), QStringLiteral("post-it not found"));
    }
    protocol::Note note = *current;
    if (patch.title) {
        note.title = patch.title->trimmed();
    }
    if (patch.body) {
        note.body = *patch.body;
    }
    if (patch.color) {
        note.color = *patch.color;
    }
    if (patch.assignee) {
        note.assignee = patch.assignee->trimmed();
    }
    if (patch.tags) {
        note.tags = cleanList(*patch.tags);
    }
    if (patch.links) {
        note.links = cleanList(*patch.links);
    }
    if (patch.locked) {
        note.locked = *patch.locked;
    }
    if (const Problem problem = noteProblem(note)) {
        return R::failure(QStringLiteral("bad_request"), problem.key, problem.message);
    }
    note.updatedAt = nowIso();
    if (!m_store->saveNote(note)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit noteUpdated(protocol::toJson(note));
    return R::success(note);
}

Result<protocol::Note> ServerState::moveNote(const QString& noteId, int x, int y)
{
    using R = Result<protocol::Note>;
    std::optional<protocol::Note> current = m_store->loadNote(noteId);
    if (!current || !current->doneAt.isEmpty()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("note_not_found"), QStringLiteral("post-it not found"));
    }
    protocol::Note note = *current;
    note.x = x;
    note.y = y;
    note.updatedAt = nowIso();
    if (!m_store->saveNote(note)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit noteUpdated(protocol::toJson(note));
    return R::success(note);
}

Result<QList<protocol::Note>> ServerState::enqueueNote(const QString& noteId)
{
    using R = Result<QList<protocol::Note>>;
    const std::optional<protocol::Note> note = m_store->loadNote(noteId);
    if (!note) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("note_not_found"), QStringLiteral("post-it not found"));
    }
    const QList<protocol::Note> before = m_store->loadNotes(note->boardId);
    QStringList order = queueOrder(before);
    if (!order.contains(noteId)) {
        order.append(noteId);
    }
    QList<protocol::Note> after = before;
    setQueueOrder(after, order);
    return commitQueue(before, after, {});
}

Result<QList<protocol::Note>> ServerState::reorderNote(const QString& noteId, int position)
{
    using R = Result<QList<protocol::Note>>;
    const std::optional<protocol::Note> note = m_store->loadNote(noteId);
    if (!note) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("note_not_found"), QStringLiteral("post-it not found"));
    }
    const QList<protocol::Note> before = m_store->loadNotes(note->boardId);
    QStringList order = queueOrder(before);
    if (!order.contains(noteId)) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("note_not_queued"), QStringLiteral("post-it is not in the queue"));
    }
    order.removeAll(noteId);
    const int index = std::clamp(position - 1, 0, static_cast<int>(order.size()));
    order.insert(index, noteId);
    QList<protocol::Note> after = before;
    setQueueOrder(after, order);
    return commitQueue(before, after, {});
}

Result<QList<protocol::Note>> ServerState::dequeueNote(const QString& noteId, int x, int y)
{
    using R = Result<QList<protocol::Note>>;
    const std::optional<protocol::Note> note = m_store->loadNote(noteId);
    if (!note) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("note_not_found"), QStringLiteral("post-it not found"));
    }
    const QList<protocol::Note> before = m_store->loadNotes(note->boardId);
    QStringList order = queueOrder(before);
    order.removeAll(noteId);
    QList<protocol::Note> after = before;
    setQueueOrder(after, order);
    for (protocol::Note& candidate : after) {
        if (candidate.id == noteId) {
            candidate.x = x;
            candidate.y = y;
        }
    }
    return commitQueue(before, after, {});
}

Result<QList<protocol::Note>> ServerState::commitQueue(const QList<protocol::Note>& before,
                                                       const QList<protocol::Note>& after,
                                                       const QString& doneNoteId, const QString& doneBy)
{
    using R = Result<QList<protocol::Note>>;
    const QString now = nowIso();
    QList<protocol::Note> changed;
    for (qsizetype i = 0; i < after.size(); ++i) {
        const protocol::Note& note = after.at(i);
        const protocol::Note& previous = before.at(i);
        if (note.id == doneNoteId) {
            continue;
        }
        if (note.queuePosition != previous.queuePosition || note.x != previous.x || note.y != previous.y) {
            protocol::Note copy = note;
            copy.updatedAt = now;
            changed.append(copy);
        }
    }
    if (changed.isEmpty() && doneNoteId.isEmpty()) {
        return R::success({});
    }
    if (!m_store->beginTransaction()) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    bool saved = doneNoteId.isEmpty() || m_store->markNoteDone(doneNoteId, now, doneBy);
    for (qsizetype i = 0; saved && i < changed.size(); ++i) {
        saved = m_store->saveNote(changed.at(i));
    }
    if (!saved || !m_store->commitTransaction()) {
        m_store->rollbackTransaction();
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    for (const protocol::Note& note : std::as_const(changed)) {
        emit noteChanged(protocol::toJson(note));
    }
    return R::success(changed);
}

Result<QString> ServerState::doneNote(const QString& noteId, const QString& actorTerminalId)
{
    using R = Result<QString>;
    std::optional<protocol::Note> current = m_store->loadNote(noteId);
    if (!current || !current->doneAt.isEmpty()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("note_not_found"), QStringLiteral("post-it not found"));
    }
    const QList<protocol::Note> before = m_store->loadNotes(current->boardId);
    QStringList order = queueOrder(before);
    order.removeAll(noteId);
    QList<protocol::Note> after = before;
    setQueueOrder(after, order);
    const QString doneBy = actorTerminalId.isEmpty() ? QStringLiteral("user") : actorTerminalId;
    const Result<QList<protocol::Note>> compacted = commitQueue(before, after, noteId, doneBy);
    if (!compacted.ok()) {
        return R::failure(compacted.code, compacted.key, compacted.message);
    }
    forgetExpiredUndos();
    const QString token = QString::fromLatin1(newToken());
    m_undos.insert(token, PendingUndo {*current, QDeadlineTimer(m_undoWindowMs)});
    emit noteDone(QJsonObject {{QStringLiteral("noteId"), current->id},
                               {QStringLiteral("boardId"), current->boardId},
                               {QStringLiteral("title"), current->title},
                               {QStringLiteral("locked"), current->locked},
                               {QStringLiteral("byTerminalId"), actorTerminalId}});
    return R::success(token);
}

Result<QList<protocol::Note>> ServerState::listDoneNotes(const QString& boardId) const
{
    using R = Result<QList<protocol::Note>>;
    if (!boardExists(boardId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("board_not_found"), QStringLiteral("board not found"));
    }
    return R::success(m_store->loadDoneNotes(boardId));
}

Result<protocol::Note> ServerState::reopenNote(const QString& noteId)
{
    using R = Result<protocol::Note>;
    std::optional<protocol::Note> current = m_store->loadNote(noteId);
    if (!current || current->doneAt.isEmpty()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("done_note_not_found"), QStringLiteral("done post-it not found"));
    }
    protocol::Note note = *current;
    note.doneAt.clear();
    note.queuePosition = 0;
    note.updatedAt = nowIso();
    if (!m_store->saveNote(note)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit noteCreated(protocol::toJson(note));
    return R::success(note);
}

Result<protocol::Note> ServerState::undoNote(const QString& undoToken)
{
    using R = Result<protocol::Note>;
    forgetExpiredUndos();
    const auto it = m_undos.constFind(undoToken);
    if (it == m_undos.constEnd()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("undo_expired"), QStringLiteral("undo expired or does not exist"));
    }
    protocol::Note note = it->note;
    note.queuePosition = 0;
    m_undos.remove(undoToken);
    const std::optional<protocol::Note> stored = m_store->loadNote(note.id);
    if (stored && stored->doneAt.isEmpty()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("undo_expired"), QStringLiteral("undo expired or does not exist"));
    }
    if (!m_store->saveNote(note)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit noteCreated(protocol::toJson(note));
    return R::success(note);
}

QString ServerState::noteBoard(const QString& noteId) const
{
    const std::optional<protocol::Note> note = m_store->loadNote(noteId);
    return note ? note->boardId : QString();
}

QString ServerState::undoBoard(const QString& undoToken) const
{
    const auto it = m_undos.constFind(undoToken);
    if (it == m_undos.constEnd() || it->deadline.hasExpired()) {
        return {};
    }
    return it->note.boardId;
}

bool ServerState::noteLocked(const QString& noteId) const
{
    const std::optional<protocol::Note> note = m_store->loadNote(noteId);
    return note && note->locked;
}

bool ServerState::undoLocked(const QString& undoToken) const
{
    const auto it = m_undos.constFind(undoToken);
    if (it == m_undos.constEnd() || it->deadline.hasExpired()) {
        return false;
    }
    const std::optional<protocol::Note> stored = m_store->loadNote(it->note.id);
    return stored ? stored->locked : it->note.locked;
}

void ServerState::forgetExpiredUndos()
{
    for (auto it = m_undos.begin(); it != m_undos.end();) {
        if (it->deadline.hasExpired()) {
            it = m_undos.erase(it);
        } else {
            ++it;
        }
    }
}

Result<QList<protocol::Activity>> ServerState::listActivities(const QString& spaceId) const
{
    using R = Result<QList<protocol::Activity>>;
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    return R::success(m_store->loadActivities(spaceId));
}

Result<protocol::Activity> ServerState::createActivity(const QString& terminalId, const QString& text, bool current,
                                                       const QString& author)
{
    using R = Result<protocol::Activity>;
    const auto it = m_terminals.constFind(terminalId);
    if (it == m_terminals.constEnd()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("activity_text_empty"), QStringLiteral("activity text is empty"));
    }
    protocol::Activity activity;
    activity.id = m_store->nextId(QStringLiteral("a"));
    if (activity.id.isEmpty()) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("id_generation_failed"), QStringLiteral("could not generate an id"));
    }
    activity.terminalId = terminalId;
    activity.spaceId = it->terminal.spaceId;
    activity.text = trimmed;
    activity.author = author;
    activity.current = current;
    activity.createdAt = nowIso();
    activity.updatedAt = activity.createdAt;
    if (current) {
        unmarkCurrentActivities(activity.spaceId, terminalId, QString());
    }
    if (!m_store->saveActivity(activity)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit activityChanged(protocol::toJson(activity));
    return R::success(activity);
}

Result<protocol::Activity> ServerState::startActivity(const QString& activityId)
{
    using R = Result<protocol::Activity>;
    const std::optional<protocol::Activity> current = m_store->loadActivity(activityId);
    if (!current) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("activity_not_found"), QStringLiteral("activity not found"));
    }
    protocol::Activity activity = *current;
    unmarkCurrentActivities(activity.spaceId, activity.terminalId, activity.id);
    activity.current = true;
    activity.updatedAt = nowIso();
    if (!m_store->saveActivity(activity)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit activityChanged(protocol::toJson(activity));
    return R::success(activity);
}

Result<QString> ServerState::doneActivity(const QString& activityId, const QString& actorTerminalId)
{
    using R = Result<QString>;
    const std::optional<protocol::Activity> current = m_store->loadActivity(activityId);
    if (!current) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("activity_not_found"), QStringLiteral("activity not found"));
    }
    if (!m_store->deleteActivity(activityId)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    forgetExpiredActivityUndos();
    const QString token = QString::fromLatin1(newToken());
    m_activityUndos.insert(token, PendingActivityUndo {*current, QDeadlineTimer(m_undoWindowMs)});
    emit activityRemoved(QJsonObject {{QStringLiteral("activityId"), current->id},
                                      {QStringLiteral("terminalId"), current->terminalId},
                                      {QStringLiteral("text"), current->text},
                                      {QStringLiteral("byTerminalId"), actorTerminalId}});
    return R::success(token);
}

Result<protocol::Activity> ServerState::undoActivity(const QString& undoToken)
{
    using R = Result<protocol::Activity>;
    forgetExpiredActivityUndos();
    const auto it = m_activityUndos.constFind(undoToken);
    if (it == m_activityUndos.constEnd() || !m_terminals.contains(it->activity.terminalId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("undo_expired"), QStringLiteral("undo expired or does not exist"));
    }
    const protocol::Activity activity = it->activity;
    m_activityUndos.remove(undoToken);
    if (activity.current) {
        unmarkCurrentActivities(activity.spaceId, activity.terminalId, activity.id);
    }
    if (!m_store->saveActivity(activity)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit activityChanged(protocol::toJson(activity));
    return R::success(activity);
}

Result<Empty> ServerState::deleteActivity(const QString& activityId, const QString& actorTerminalId)
{
    using R = Result<Empty>;
    const std::optional<protocol::Activity> current = m_store->loadActivity(activityId);
    if (!current) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("activity_not_found"), QStringLiteral("activity not found"));
    }
    if (!m_store->deleteActivity(activityId)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit activityRemoved(QJsonObject {{QStringLiteral("activityId"), current->id},
                                      {QStringLiteral("terminalId"), current->terminalId},
                                      {QStringLiteral("text"), current->text},
                                      {QStringLiteral("byTerminalId"), actorTerminalId}});
    return R::success(Empty {});
}

QString ServerState::activityTerminal(const QString& activityId) const
{
    const std::optional<protocol::Activity> activity = m_store->loadActivity(activityId);
    return activity ? activity->terminalId : QString();
}

QString ServerState::activityUndoTerminal(const QString& undoToken) const
{
    const auto it = m_activityUndos.constFind(undoToken);
    if (it == m_activityUndos.constEnd() || it->deadline.hasExpired()) {
        return {};
    }
    return it->activity.terminalId;
}

Result<QList<protocol::AgentWorktree>> ServerState::listAgentWorktrees(const QString& spaceId) const
{
    using R = Result<QList<protocol::AgentWorktree>>;
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    return R::success(m_store->loadAgentWorktreesOfSpace(spaceId));
}

Result<QList<protocol::AgentWorktree>> ServerState::setAgentWorktree(const QString& terminalId, const QString& path,
                                                                     const QString& base)
{
    using R = Result<QList<protocol::AgentWorktree>>;
    const auto it = m_terminals.constFind(terminalId);
    if (it == m_terminals.constEnd()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (!QFileInfo(path).isAbsolute()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("worktree_path_not_absolute"), QStringLiteral("worktree path must be absolute"));
    }
    const QString canonical = QFileInfo(path).canonicalFilePath();
    if (canonical.isEmpty() || !isGitWorktree(canonical)) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("worktree_not_git"), QStringLiteral("path is not a git worktree"));
    }
    protocol::AgentWorktree worktree;
    worktree.terminalId = terminalId;
    worktree.spaceId = it->terminal.spaceId;
    worktree.path = canonical;
    worktree.base = base.trimmed();
    worktree.createdAt = nowIso();
    for (const protocol::AgentWorktree& existing : m_store->loadAgentWorktrees(terminalId)) {
        if (existing.path == canonical) {
            worktree.createdAt = existing.createdAt;
        }
    }
    if (!m_store->saveAgentWorktree(worktree)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit agentWorktreesChanged(worktreeChange(worktree.spaceId));
    return R::success(m_store->loadAgentWorktrees(terminalId));
}

Result<QList<protocol::AgentWorktree>> ServerState::clearAgentWorktree(const QString& terminalId, const QString& path)
{
    using R = Result<QList<protocol::AgentWorktree>>;
    const auto it = m_terminals.constFind(terminalId);
    if (it == m_terminals.constEnd()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    const QString key = worktreeKey(path);
    const QList<protocol::AgentWorktree> current = m_store->loadAgentWorktrees(terminalId);
    const bool registered = std::any_of(current.cbegin(), current.cend(),
                                        [&key](const protocol::AgentWorktree& worktree) { return worktree.path == key; });
    if (!registered) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("worktree_not_set"), QStringLiteral("worktree was not set by this terminal"));
    }
    if (!m_store->deleteAgentWorktree(terminalId, key)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit agentWorktreesChanged(worktreeChange(it->terminal.spaceId));
    return R::success(m_store->loadAgentWorktrees(terminalId));
}

void ServerState::forgetExpiredActivityUndos()
{
    for (auto it = m_activityUndos.begin(); it != m_activityUndos.end();) {
        if (it->deadline.hasExpired()) {
            it = m_activityUndos.erase(it);
        } else {
            ++it;
        }
    }
}

void ServerState::unmarkCurrentActivities(const QString& spaceId, const QString& terminalId, const QString& exceptId)
{
    for (protocol::Activity activity : m_store->loadActivities(spaceId)) {
        if (!activity.current || activity.terminalId != terminalId || activity.id == exceptId) {
            continue;
        }
        activity.current = false;
        activity.updatedAt = nowIso();
        if (m_store->saveActivity(activity)) {
            emit activityChanged(protocol::toJson(activity));
        }
    }
}

Result<protocol::Terminal> ServerState::setTerminalPermissions(const QString& terminalId, bool canWriteGeneral)
{
    using R = Result<protocol::Terminal>;
    const auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    it->terminal.canWriteGeneral = canWriteGeneral;
    if (!persist(*it)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit terminalUpdated(protocol::toJson(it->terminal));
    return R::success(it->terminal);
}

Result<protocol::Terminal> ServerState::setTerminalManager(const QString& terminalId, bool manager)
{
    using R = Result<protocol::Terminal>;
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (it->terminal.manager == manager) {
        return R::success(it->terminal);
    }
    if (manager) {
        for (auto other = m_terminals.begin(); other != m_terminals.end(); ++other) {
            if (other.key() == terminalId || other->terminal.spaceId != it->terminal.spaceId || !other->terminal.manager) {
                continue;
            }
            other->terminal.manager = false;
            if (!persist(*other)) {
                return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
            }
            emit terminalUpdated(protocol::toJson(other->terminal));
        }
    }
    it->terminal.manager = manager;
    if (!persist(*it)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit terminalUpdated(protocol::toJson(it->terminal));
    return R::success(it->terminal);
}

Result<protocol::Terminal> ServerState::startAgent(const QString& terminalId,
                                                   const std::optional<QStringList>& agentCommand)
{
    using R = Result<protocol::Terminal>;
    const auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (agentCommand) {
        const Problem error = agentCommandError(*agentCommand);
        if (error) {
            return R::failure(QStringLiteral("bad_request"), error.key, error.message);
        }
    } else if (isPlainShell(it->command)) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_without_agent_command"), QStringLiteral("terminal has no agent command"));
    }
    if (it->session) {
        if (!it->terminal.agent.isEmpty()) {
            return R::failure(QStringLiteral("bad_request"), QStringLiteral("agent_already_running"), QStringLiteral("agent is already running"));
        }
        if (it->session->hasPendingInput()) {
            return R::failure(QStringLiteral("bad_request"), QStringLiteral("agent_already_starting"), QStringLiteral("agent is already starting"));
        }
        if (!it->session->shellInForeground()) {
            return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_busy"), QStringLiteral("another program is running in this terminal"));
        }
        if (agentCommand && !useAgentCommand(*it, *agentCommand)) {
            return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
        }
        it->session->write(shellLine(it->command));
        return R::success(it->terminal);
    }
    if (agentCommand && !useAgentCommand(*it, *agentCommand)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    const bool resume = !agentCommand && !it->terminal.agentSession.isEmpty();
    return restartTerminal(terminalId, resume, it->terminal.cols, it->terminal.rows);
}

Result<protocol::Terminal> ServerState::forgetAgentCommand(const QString& terminalId)
{
    using R = Result<protocol::Terminal>;
    const auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (!it->terminal.agent.isEmpty()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("agent_stop_before_forget"), QStringLiteral("stop the agent before forgetting its command"));
    }
    if (!useAgentCommand(*it, {defaultShell()})) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    return R::success(it->terminal);
}

bool ServerState::useAgentCommand(Entry& entry, const QStringList& command)
{
    entry.command = command;
    entry.terminal.agentCommand = isPlainShell(command) ? QString() : command.join(QLatin1Char(' '));
    if (!persist(entry)) {
        return false;
    }
    emit terminalUpdated(protocol::toJson(entry.terminal));
    return true;
}

Result<Empty> ServerState::stopAgent(const QString& terminalId)
{
    return typeIntoIdleAgent(terminalId, QStringLiteral("/exit"));
}

Result<Empty> ServerState::clearAgent(const QString& terminalId)
{
    return typeIntoIdleAgent(terminalId, QStringLiteral("/clear"));
}

Result<Empty> ServerState::typeIntoIdleAgent(const QString& terminalId, const QString& text)
{
    using R = Result<Empty>;
    const auto it = m_terminals.constFind(terminalId);
    if (it == m_terminals.constEnd()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    if (!it->session) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("agent_not_running"), QStringLiteral("no agent is running in this terminal"));
    }
    if (it->session->shellInForeground()) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("agent_not_running"), QStringLiteral("no agent is running in this terminal"));
    }
    if (it->terminal.agent.isEmpty() || it->session->foregroundProcess() != it->terminal.agent) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("terminal_busy"), QStringLiteral("another program is running in this terminal"));
    }
    if (it->terminal.status == protocol::Status::Working) {
        return R::failure(QStringLiteral("agent_busy"), QStringLiteral("agent_working"), QStringLiteral("agent is working"));
    }
    if (it->terminal.status == protocol::Status::Blocked) {
        return R::failure(QStringLiteral("agent_blocked"), QStringLiteral("agent_waiting_confirmation"), QStringLiteral("agent is waiting for confirmation"));
    }
    it->session->write(text.toUtf8());
    it->session->write(QByteArrayLiteral("\r"));
    return R::success(Empty {});
}

Result<protocol::Terminal> ServerState::findTerminal(const QString& terminalId) const
{
    using R = Result<protocol::Terminal>;
    const auto it = m_terminals.constFind(terminalId);
    if (it == m_terminals.constEnd()) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("terminal_not_found"), QStringLiteral("terminal not found"));
    }
    return R::success(it->terminal);
}

Result<protocol::Terminal> ServerState::terminalByToken(const QString& token) const
{
    using R = Result<protocol::Terminal>;
    const QByteArray candidate = token.toUtf8();
    const protocol::Terminal* match = nullptr;
    if (!candidate.isEmpty()) {
        for (const Entry& entry : m_terminals) {
            if (sameToken(entry.token, candidate)) {
                match = &entry.terminal;
            }
        }
    }
    if (!match) {
        return R::failure(QStringLiteral("forbidden"), QStringLiteral("invalid_token"), QStringLiteral("invalid token"));
    }
    return R::success(*match);
}

TerminalSession* ServerState::liveSession(const QString& terminalId) const
{
    const auto it = m_terminals.constFind(terminalId);
    return it == m_terminals.constEnd() ? nullptr : it->session;
}

void ServerState::shutdown()
{
    log(QStringLiteral("encerrando terminais"));
    for (auto it = m_terminals.begin(); it != m_terminals.end(); ++it) {
        if (it->session) {
            it->session->terminate();
            it->session->deleteLater();
            it->session = nullptr;
            it->terminal.alive = false;
            it->token.clear();
        }
    }
}

TerminalSession* ServerState::launch(const protocol::Terminal& terminal, const QStringList& command,
                                     const QByteArray& token)
{
    const QString terminalId = terminal.id;
    auto* session = new TerminalSession(this);
    connect(session, &TerminalSession::exited, this,
            [this, terminalId, session](int exitCode) { onExited(terminalId, session, exitCode); });
    connect(session, &TerminalSession::statusChanged, this,
            [this, terminalId, session](const QString& agent, protocol::Status status, const QString& blockedReason) {
                onStatusChanged(terminalId, session, agent, status, blockedReason);
            });
    connect(session, &TerminalSession::titleChanged, this,
            [this, terminalId, session](const QString& title) { onTitleChanged(terminalId, session, title); });
    connect(session, &TerminalSession::foregroundCwdChanged, this,
            [this, terminalId, session](const QString& cwd) { onForegroundCwdChanged(terminalId, session, cwd); });

    const QStringList environment {QStringLiteral("BELKA_TERMINAL_ID=") + terminalId,
                                   QStringLiteral("BELKA_SOCKET_PATH=") + m_socketPath,
                                   QStringLiteral("BELKA_TERMINAL_TOKEN=") + QString::fromLatin1(token)};
    const perf::Span spawnSpan(QStringLiteral("terminal.open.spawn"), terminalId);
    if (!session->start({defaultShell()}, terminal.cwd, QSize(terminal.cols, terminal.rows), environment)) {
        delete session;
        log(QStringLiteral("falha ao abrir terminal %1").arg(terminalId));
        return nullptr;
    }
    if (!isPlainShell(command)) {
        session->typeWhenReady(shellLine(command));
    }
    log(QStringLiteral("terminal %1 aberto").arg(terminalId));
    return session;
}

void ServerState::retire(TerminalSession* session)
{
    session->terminate();
    QTimer::singleShot(kCloseGraceMs, session, [session] { session->deleteLater(); });
}

bool ServerState::persist(const Entry& entry)
{
    return m_store->saveTerminal({entry.terminal, entry.command});
}

void ServerState::onStatusChanged(const QString& terminalId, TerminalSession* session, const QString& agent,
                                  protocol::Status status, const QString& blockedReason)
{
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end() || it->session != session) {
        return;
    }
    const bool agentChanged = it->terminal.agent != agent;
    const bool statusChanged = it->terminal.status != status;
    const bool reasonChanged = it->terminal.blockedReason != blockedReason;
    if (!agentChanged && !statusChanged && !reasonChanged) {
        return;
    }
    it->terminal.agent = agent;
    it->terminal.status = status;
    it->terminal.blockedReason = blockedReason;
    if (agentChanged && !persist(*it)) {
        log(QStringLiteral("falha ao gravar agente do terminal %1").arg(terminalId));
    }
    if (agentChanged || statusChanged) {
        emit terminalStatusChanged(QJsonObject {
            {QStringLiteral("terminalId"), terminalId},
            {QStringLiteral("status"), protocol::statusToString(status)},
            {QStringLiteral("agent"), nullableText(agent)},
        });
    }
    if (reasonChanged) {
        emit terminalUpdated(protocol::toJson(it->terminal));
    }
}

void ServerState::setMcpConnected(const QString& terminalId, bool connected)
{
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end() || it->terminal.mcpConnected == connected) {
        return;
    }
    it->terminal.mcpConnected = connected;
    emit terminalUpdated(protocol::toJson(it->terminal));
}

void ServerState::onTitleChanged(const QString& terminalId, TerminalSession* session, const QString& title)
{
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end() || it->session != session) {
        return;
    }
    it->terminal.title = title;
    publishMeta(terminalId);
}

void ServerState::onForegroundCwdChanged(const QString& terminalId, TerminalSession* session, const QString& cwd)
{
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end() || it->session != session) {
        return;
    }
    it->terminal.foregroundCwd = cwd;
    publishMeta(terminalId);
}

void ServerState::publishMeta(const QString& terminalId)
{
    MetaThrottle& throttle = m_metaThrottle[terminalId];
    if (!throttle.emitted || throttle.sinceEmit.elapsed() >= kMetaIntervalMs) {
        emitMeta(terminalId);
        return;
    }
    if (!throttle.trailing) {
        throttle.trailing = new QTimer(this);
        throttle.trailing->setSingleShot(true);
        connect(throttle.trailing, &QTimer::timeout, this, [this, terminalId] { emitMeta(terminalId); });
    }
    if (!throttle.trailing->isActive()) {
        throttle.trailing->start(kMetaIntervalMs - static_cast<int>(throttle.sinceEmit.elapsed()));
    }
}

void ServerState::emitMeta(const QString& terminalId)
{
    auto it = m_terminals.find(terminalId);
    if (it == m_terminals.end()) {
        return;
    }
    MetaThrottle& throttle = m_metaThrottle[terminalId];
    if (throttle.emitted && throttle.title == it->terminal.title && throttle.cwd == it->terminal.foregroundCwd) {
        return;
    }
    throttle.emitted = true;
    throttle.title = it->terminal.title;
    throttle.cwd = it->terminal.foregroundCwd;
    throttle.sinceEmit.restart();
    emit terminalUpdated(protocol::toJson(it->terminal));
}

void ServerState::onExited(const QString& terminalId, TerminalSession* session, int exitCode)
{
    auto it = m_terminals.find(terminalId);
    if (it != m_terminals.end() && it->session == session) {
        it->session = nullptr;
        it->token.clear();
        it->terminal.alive = false;
        it->terminal.exitCode = exitCode;
        it->terminal.status = protocol::Status::Unknown;
        it->terminal.blockedReason.clear();
        emit terminalUpdated(protocol::toJson(it->terminal));
        log(QStringLiteral("terminal %1 encerrou com código %2").arg(terminalId).arg(exitCode));
    }
    session->deleteLater();
}

void ServerState::log(const QString& message) const
{
    appendLog(logPathFor(m_dataDir), message);
}

Result<QList<protocol::PullRequest>> ServerState::listPullRequests(const QString& spaceId, bool closed) const
{
    using R = Result<QList<protocol::PullRequest>>;
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    QList<protocol::PullRequest> prs;
    for (const StoredPullRequest& stored : m_store->loadPullRequests(spaceId, closed)) {
        prs.append(stored.pullRequest);
    }
    return R::success(prs);
}

Result<protocol::PullRequest> ServerState::addPullRequest(const QString& spaceId, const QString& url,
                                                          const QString& terminalId)
{
    using R = Result<protocol::PullRequest>;
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    const std::optional<PullRequestRef> ref = parsePullRequestRef(url);
    if (!ref) {
        return R::failure(QStringLiteral("bad_request"), QStringLiteral("invalid_pr_ref"), QStringLiteral("not a GitHub pull request reference"));
    }
    if (m_store->findPullRequest(spaceId, ref->repo, ref->number)) {
        return R::failure(QStringLiteral("conflict"), QStringLiteral("already_tracked"), QStringLiteral("pull request is already tracked"));
    }
    const QString id = m_store->nextId(QStringLiteral("p"));
    if (id.isEmpty()) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("id_generation_failed"), QStringLiteral("could not generate an id"));
    }
    const auto owner = m_terminals.constFind(terminalId);
    StoredPullRequest stored;
    protocol::PullRequest& pr = stored.pullRequest;
    pr.id = id;
    pr.spaceId = spaceId;
    pr.terminalId = owner != m_terminals.constEnd() && owner->terminal.spaceId == spaceId ? terminalId : QString();
    pr.repo = ref->repo;
    pr.number = ref->number;
    pr.url = QStringLiteral("https://github.com/%1/pull/%2").arg(ref->repo).arg(ref->number);
    stored.lastSeenAt = nowIso();
    if (!m_store->savePullRequest(stored)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit pullRequestChanged(protocol::toJson(pr));
    if (m_prSync) {
        m_prSync->request(spaceId);
    }
    return R::success(pr);
}

Result<Empty> ServerState::removePullRequest(const QString& prId)
{
    using R = Result<Empty>;
    const std::optional<StoredPullRequest> stored = m_store->loadPullRequest(prId);
    if (!stored) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("pull_request_not_found"), QStringLiteral("pull request not found"));
    }
    if (!m_store->deletePullRequest(prId)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit pullRequestRemoved(QJsonObject {{QStringLiteral("prId"), prId}, {QStringLiteral("spaceId"), stored->pullRequest.spaceId}});
    return R::success({});
}

Result<protocol::PullRequest> ServerState::markPullRequestSeen(const QString& prId)
{
    using R = Result<protocol::PullRequest>;
    std::optional<StoredPullRequest> stored = m_store->loadPullRequest(prId);
    if (!stored) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("pull_request_not_found"), QStringLiteral("pull request not found"));
    }
    stored->pullRequest.newComments = 0;
    stored->pullRequest.comments.clear();
    stored->lastSeenAt = nowIso();
    if (!m_store->savePullRequest(*stored)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit pullRequestChanged(protocol::toJson(stored->pullRequest));
    return R::success(stored->pullRequest);
}

Result<protocol::PullRequest> ServerState::reopenPullRequest(const QString& prId)
{
    using R = Result<protocol::PullRequest>;
    std::optional<StoredPullRequest> stored = m_store->loadPullRequest(prId);
    if (!stored) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("pull_request_not_found"), QStringLiteral("pull request not found"));
    }
    if (stored->pullRequest.state == QLatin1String("open")) {
        return R::success(stored->pullRequest);
    }
    stored->reopened = true;
    if (!m_store->savePullRequest(*stored)) {
        return R::failure(QStringLiteral("internal"), QStringLiteral("database_write_failed"), QStringLiteral("could not write to the database"));
    }
    emit pullRequestChanged(protocol::toJson(stored->pullRequest));
    return R::success(stored->pullRequest);
}

Result<Empty> ServerState::refreshPullRequests(const QString& spaceId)
{
    using R = Result<Empty>;
    if (!m_spaces.contains(spaceId)) {
        return R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found"));
    }
    if (m_prSync) {
        m_prSync->request(spaceId);
    }
    return R::success({});
}

void ServerState::discoverPullRequests(const QString& spaceId, PullRequestCandidatesDone done)
{
    using R = Result<QList<protocol::PullRequestCandidate>>;
    if (!m_spaces.contains(spaceId)) {
        done(R::failure(QStringLiteral("not_found"), QStringLiteral("space_not_found"), QStringLiteral("space not found")));
        return;
    }
    if (!m_prSync) {
        done(R::failure(QStringLiteral("internal"), QStringLiteral("sync_unavailable"), QStringLiteral("pull request sync is not running")));
        return;
    }
    QList<PrSyncWorktree> worktrees;
    for (const protocol::AgentWorktree& worktree : m_store->loadAgentWorktreesOfSpace(spaceId)) {
        const auto owner = m_terminals.constFind(worktree.terminalId);
        QString agentName;
        if (owner != m_terminals.constEnd()) {
            agentName = owner->terminal.name.isEmpty() ? owner->terminal.agent : owner->terminal.name;
        }
        worktrees.append(PrSyncWorktree {worktree.terminalId, agentName, worktree.path});
    }
    m_prSync->findCandidates(worktrees, [this, spaceId, done](const PrSyncCandidates& found) {
        if (!found.errorCode.isEmpty()) {
            done(R::failure(QStringLiteral("unavailable"), found.errorCode, found.errorMessage));
            return;
        }
        QList<protocol::PullRequestCandidate> candidates;
        for (const protocol::PullRequestCandidate& candidate : found.candidates) {
            if (!m_store->findPullRequest(spaceId, candidate.repo, candidate.number)) {
                candidates.append(candidate);
            }
        }
        done(R::success(candidates));
    });
}

void ServerState::pullRequestThreads(const QString& prId, PullRequestThreadsDone done)
{
    using R = Result<QList<protocol::PullRequestThread>>;
    const std::optional<StoredPullRequest> stored = m_store->loadPullRequest(prId);
    if (!stored) {
        done(R::failure(QStringLiteral("not_found"), QStringLiteral("pull_request_not_found"), QStringLiteral("pull request not found")));
        return;
    }
    if (!m_prSync) {
        done(R::failure(QStringLiteral("internal"), QStringLiteral("sync_unavailable"), QStringLiteral("pull request sync is not running")));
        return;
    }
    m_prSync->fetchThreads(stored->pullRequest.repo, stored->pullRequest.number, stored->lastSeenAt,
                           [done](const PrSyncThreads& fetched) {
        if (!fetched.errorCode.isEmpty()) {
            done(R::failure(QStringLiteral("unavailable"), fetched.errorCode, fetched.errorMessage));
            return;
        }
        if (!fetched.found) {
            done(R::failure(QStringLiteral("not_found"), QStringLiteral("pull_request_not_found"), QStringLiteral("pull request not found")));
            return;
        }
        done(R::success(fetched.threads));
    });
}

void ServerState::setPullRequestWatching(bool watching)
{
    if (m_prSync) {
        m_prSync->setWindowWatching(watching);
    }
}

QString ServerState::pullRequestSpace(const QString& prId) const
{
    const std::optional<StoredPullRequest> stored = m_store->loadPullRequest(prId);
    return stored ? stored->pullRequest.spaceId : QString();
}

std::optional<PrSyncJob> ServerState::pullRequestJob(const QString& spaceId) const
{
    if (!m_spaces.contains(spaceId)) {
        return std::nullopt;
    }
    PrSyncJob job;
    job.spaceId = spaceId;
    for (const bool closed : {false, true}) {
        for (const StoredPullRequest& stored : m_store->loadPullRequests(spaceId, closed)) {
            job.targets.append(PrSyncTarget {stored.pullRequest.repo, stored.pullRequest.number});
        }
    }
    return job;
}

void ServerState::applyPullRequestSync(const PrSyncOutcome& outcome)
{
    const QString& spaceId = outcome.spaceId;
    if (!m_spaces.contains(spaceId)) {
        return;
    }
    const bool hadError = m_prSyncErrors.remove(spaceId);
    if (!outcome.errorCode.isEmpty()) {
        m_prSyncErrors.insert(spaceId);
    }
    if (hadError || !outcome.errorCode.isEmpty()) {
        emit pullRequestSyncError(QJsonObject {{QStringLiteral("spaceId"), spaceId},
                                               {QStringLiteral("code"), outcome.errorCode},
                                               {QStringLiteral("message"), outcome.errorMessage}});
    }
    const QString now = nowIso();
    for (const protocol::PullRequest& fetched : outcome.pullRequests) {
        const std::optional<StoredPullRequest> existing = m_store->findPullRequest(spaceId, fetched.repo, fetched.number);
        if (!existing) {
            continue;
        }
        protocol::PullRequest pr = fetched;
        pr.id = existing->pullRequest.id;
        pr.spaceId = spaceId;
        pr.terminalId = existing->pullRequest.terminalId;
        pr.syncedAt = now;
        pr.comments.erase(std::remove_if(pr.comments.begin(), pr.comments.end(),
                                         [&existing](const protocol::PullRequestComment& comment) {
                                             return !isAfterIso(comment.createdAt, existing->lastSeenAt);
                                         }),
                          pr.comments.end());
        pr.newComments = static_cast<int>(pr.comments.size());
        const bool changed = visibleJson(existing->pullRequest) != visibleJson(pr);
        const StoredPullRequest next {pr, existing->lastSeenAt, false};
        if (!m_store->savePullRequest(next)) {
            continue;
        }
        if (changed || existing->reopened) {
            emit pullRequestChanged(protocol::toJson(pr));
        }
    }
    purgeClosedPullRequests(spaceId);
}

void ServerState::purgeClosedPullRequests(const QString& spaceId)
{
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addDays(-kClosedPullRequestDays);
    for (const StoredPullRequest& stored : m_store->loadPullRequests(spaceId, true)) {
        const QDateTime closedAt = parseIso(stored.pullRequest.closedAt);
        if (!closedAt.isValid() || closedAt >= cutoff || !m_store->deletePullRequest(stored.pullRequest.id)) {
            continue;
        }
        emit pullRequestRemoved(QJsonObject {{QStringLiteral("prId"), stored.pullRequest.id},
                                             {QStringLiteral("spaceId"), spaceId}});
    }
}

}
