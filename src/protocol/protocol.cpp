#include "protocol/protocol.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

namespace belka::protocol {

namespace {

struct StatusName {
    Status status;
    const char* name;
};

constexpr StatusName kStatusNames[] = {
    {Status::Idle, "idle"},       {Status::Working, "working"}, {Status::Blocked, "blocked"},
    {Status::Done, "done"},       {Status::Unknown, "unknown"},
};

QString stateBase()
{
#ifdef Q_OS_MACOS
    return QDir::homePath() + QStringLiteral("/Library/Application Support/belka");
#elif defined(Q_OS_WIN)
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/belka");
#else
    return QString();
#endif
}

}

QString statusToString(Status status)
{
    for (const StatusName& entry : kStatusNames) {
        if (entry.status == status)
            return QString::fromLatin1(entry.name);
    }
    return QStringLiteral("unknown");
}

Status statusFromString(QStringView value)
{
    for (const StatusName& entry : kStatusNames) {
        if (value == QLatin1String(entry.name))
            return entry.status;
    }
    return Status::Unknown;
}

QJsonObject toJson(const Space& space)
{
    return {{QStringLiteral("id"), space.id},
            {QStringLiteral("name"), space.name},
            {QStringLiteral("cwd"), space.cwd},
            {QStringLiteral("worktreePatterns"), QJsonArray::fromStringList(space.worktreePatterns)},
            {QStringLiteral("order"), space.order}};
}

QJsonObject toJson(const Terminal& terminal)
{
    auto orNull = [](const QString& value) { return value.isEmpty() ? QJsonValue() : QJsonValue(value); };
    return {{QStringLiteral("id"), terminal.id},
            {QStringLiteral("spaceId"), terminal.spaceId},
            {QStringLiteral("name"), terminal.name},
            {QStringLiteral("cwd"), terminal.cwd},
            {QStringLiteral("foregroundCwd"), orNull(terminal.foregroundCwd)},
            {QStringLiteral("cols"), terminal.cols},
            {QStringLiteral("rows"), terminal.rows},
            {QStringLiteral("alive"), terminal.alive},
            {QStringLiteral("exitCode"), terminal.exitCode ? QJsonValue(*terminal.exitCode) : QJsonValue()},
            {QStringLiteral("agent"), orNull(terminal.agent)},
            {QStringLiteral("status"), statusToString(terminal.status)},
            {QStringLiteral("agentSession"), orNull(terminal.agentSession)},
            {QStringLiteral("title"), terminal.title},
            {QStringLiteral("order"), terminal.order},
            {QStringLiteral("canWriteGeneral"), terminal.canWriteGeneral},
            {QStringLiteral("mcpConnected"), terminal.mcpConnected},
            {QStringLiteral("manager"), terminal.manager},
            {QStringLiteral("agentCommand"), orNull(terminal.agentCommand)}};
}

QJsonObject toJson(const Snapshot& snapshot)
{
    QJsonArray spaces;
    for (const Space& space : snapshot.spaces)
        spaces.append(toJson(space));
    QJsonArray terminals;
    for (const Terminal& terminal : snapshot.terminals)
        terminals.append(toJson(terminal));
    return {{QStringLiteral("spaces"), spaces}, {QStringLiteral("terminals"), terminals}};
}

std::optional<Space> spaceFromJson(const QJsonObject& object)
{
    const QString id = object.value(QStringLiteral("id")).toString();
    if (id.isEmpty())
        return std::nullopt;
    Space space;
    space.id = id;
    space.name = object.value(QStringLiteral("name")).toString();
    space.cwd = object.value(QStringLiteral("cwd")).toString();
    for (const QJsonValue& v : object.value(QStringLiteral("worktreePatterns")).toArray()) {
        space.worktreePatterns.append(v.toString());
    }
    space.order = object.value(QStringLiteral("order")).toInt();
    return space;
}

std::optional<Terminal> terminalFromJson(const QJsonObject& object)
{
    const QString id = object.value(QStringLiteral("id")).toString();
    const QString spaceId = object.value(QStringLiteral("spaceId")).toString();
    if (id.isEmpty() || spaceId.isEmpty())
        return std::nullopt;
    Terminal terminal;
    terminal.id = id;
    terminal.spaceId = spaceId;
    terminal.name = object.value(QStringLiteral("name")).toString();
    terminal.cwd = object.value(QStringLiteral("cwd")).toString();
    terminal.foregroundCwd = object.value(QStringLiteral("foregroundCwd")).toString();
    terminal.cols = object.value(QStringLiteral("cols")).toInt(80);
    terminal.rows = object.value(QStringLiteral("rows")).toInt(24);
    terminal.alive = object.value(QStringLiteral("alive")).toBool(true);
    const QJsonValue exitCode = object.value(QStringLiteral("exitCode"));
    if (exitCode.isDouble())
        terminal.exitCode = exitCode.toInt();
    terminal.agent = object.value(QStringLiteral("agent")).toString();
    terminal.status = statusFromString(object.value(QStringLiteral("status")).toString());
    terminal.agentSession = object.value(QStringLiteral("agentSession")).toString();
    terminal.title = object.value(QStringLiteral("title")).toString();
    terminal.order = object.value(QStringLiteral("order")).toInt();
    terminal.canWriteGeneral = object.value(QStringLiteral("canWriteGeneral")).toBool(false);
    terminal.mcpConnected = object.value(QStringLiteral("mcpConnected")).toBool(false);
    terminal.manager = object.value(QStringLiteral("manager")).toBool(false);
    terminal.agentCommand = object.value(QStringLiteral("agentCommand")).toString();
    return terminal;
}

std::optional<Snapshot> snapshotFromJson(const QJsonObject& object)
{
    if (!object.value(QStringLiteral("spaces")).isArray() || !object.value(QStringLiteral("terminals")).isArray())
        return std::nullopt;
    Snapshot snapshot;
    for (const QJsonValue& value : object.value(QStringLiteral("spaces")).toArray()) {
        if (auto space = spaceFromJson(value.toObject()))
            snapshot.spaces.append(*space);
    }
    for (const QJsonValue& value : object.value(QStringLiteral("terminals")).toArray()) {
        if (auto terminal = terminalFromJson(value.toObject()))
            snapshot.terminals.append(*terminal);
    }
    return snapshot;
}

QString defaultSocketPath()
{
    const QString overridePath = qEnvironmentVariable("BELKA_SOCKET_PATH");
    if (!overridePath.isEmpty())
        return overridePath;
#ifdef Q_OS_WIN
    const QString user = qEnvironmentVariable("USERNAME");
    return QStringLiteral("belka-") + (user.isEmpty() ? QStringLiteral("user") : user);
#else
    QString base = stateBase();
    if (base.isEmpty()) {
        const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
        base = runtime.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/state/belka")
                                 : runtime + QStringLiteral("/belka");
    }
    return base + QStringLiteral("/belka.sock");
#endif
}

QString defaultDataDir()
{
    const QString overrideDir = qEnvironmentVariable("BELKA_DATA_DIR");
    if (!overrideDir.isEmpty())
        return overrideDir;
    const QString base = stateBase();
    if (!base.isEmpty())
        return base;
    return QDir::homePath() + QStringLiteral("/.local/share/belka");
}

QByteArray encodeLine(const QJsonObject& message)
{
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}


QJsonObject toJson(const Note& note)
{
    return {{QStringLiteral("id"), note.id},
            {QStringLiteral("boardId"), note.boardId},
            {QStringLiteral("title"), note.title},
            {QStringLiteral("body"), note.body},
            {QStringLiteral("color"), note.color},
            {QStringLiteral("tags"), QJsonArray::fromStringList(note.tags)},
            {QStringLiteral("author"), note.author},
            {QStringLiteral("assignee"), note.assignee.isEmpty() ? QJsonValue() : QJsonValue(note.assignee)},
            {QStringLiteral("links"), QJsonArray::fromStringList(note.links)},
            {QStringLiteral("x"), note.x},
            {QStringLiteral("y"), note.y},
            {QStringLiteral("queuePosition"), note.queuePosition},
            {QStringLiteral("createdAt"), note.createdAt},
            {QStringLiteral("updatedAt"), note.updatedAt},
            {QStringLiteral("doneAt"), note.doneAt.isEmpty() ? QJsonValue() : QJsonValue(note.doneAt)},
            {QStringLiteral("doneBy"), note.doneBy.isEmpty() ? QJsonValue() : QJsonValue(note.doneBy)}};
}

std::optional<Note> noteFromJson(const QJsonObject& object)
{
    Note note;
    note.id = object.value(QStringLiteral("id")).toString();
    note.boardId = object.value(QStringLiteral("boardId")).toString();
    if (note.id.isEmpty() || note.boardId.isEmpty())
        return std::nullopt;
    note.title = object.value(QStringLiteral("title")).toString();
    note.body = object.value(QStringLiteral("body")).toString();
    note.color = object.value(QStringLiteral("color")).toString(QStringLiteral("yellow"));
    for (const QJsonValue& v : object.value(QStringLiteral("tags")).toArray())
        note.tags.append(v.toString());
    note.author = object.value(QStringLiteral("author")).toString();
    note.assignee = object.value(QStringLiteral("assignee")).toString();
    for (const QJsonValue& v : object.value(QStringLiteral("links")).toArray())
        note.links.append(v.toString());
    note.x = object.value(QStringLiteral("x")).toInt();
    note.y = object.value(QStringLiteral("y")).toInt();
    note.queuePosition = object.value(QStringLiteral("queuePosition")).toInt();
    note.createdAt = object.value(QStringLiteral("createdAt")).toString();
    note.updatedAt = object.value(QStringLiteral("updatedAt")).toString();
    note.doneAt = object.value(QStringLiteral("doneAt")).toString();
    note.doneBy = object.value(QStringLiteral("doneBy")).toString();
    return note;
}

QJsonObject toJson(const Activity& activity)
{
    return {{QStringLiteral("id"), activity.id},
            {QStringLiteral("terminalId"), activity.terminalId},
            {QStringLiteral("spaceId"), activity.spaceId},
            {QStringLiteral("text"), activity.text},
            {QStringLiteral("author"), activity.author},
            {QStringLiteral("current"), activity.current},
            {QStringLiteral("createdAt"), activity.createdAt},
            {QStringLiteral("updatedAt"), activity.updatedAt}};
}

std::optional<Activity> activityFromJson(const QJsonObject& object)
{
    Activity activity;
    activity.id = object.value(QStringLiteral("id")).toString();
    activity.terminalId = object.value(QStringLiteral("terminalId")).toString();
    if (activity.id.isEmpty() || activity.terminalId.isEmpty())
        return std::nullopt;
    activity.spaceId = object.value(QStringLiteral("spaceId")).toString();
    activity.text = object.value(QStringLiteral("text")).toString();
    activity.author = object.value(QStringLiteral("author")).toString();
    activity.current = object.value(QStringLiteral("current")).toBool();
    activity.createdAt = object.value(QStringLiteral("createdAt")).toString();
    activity.updatedAt = object.value(QStringLiteral("updatedAt")).toString();
    return activity;
}

QJsonObject toJson(const AgentWorktree& worktree)
{
    return {{QStringLiteral("terminalId"), worktree.terminalId},
            {QStringLiteral("spaceId"), worktree.spaceId},
            {QStringLiteral("path"), worktree.path},
            {QStringLiteral("base"), worktree.base},
            {QStringLiteral("createdAt"), worktree.createdAt}};
}

std::optional<AgentWorktree> agentWorktreeFromJson(const QJsonObject& object)
{
    AgentWorktree worktree;
    worktree.terminalId = object.value(QStringLiteral("terminalId")).toString();
    worktree.path = object.value(QStringLiteral("path")).toString();
    if (worktree.terminalId.isEmpty() || worktree.path.isEmpty())
        return std::nullopt;
    worktree.spaceId = object.value(QStringLiteral("spaceId")).toString();
    worktree.base = object.value(QStringLiteral("base")).toString();
    worktree.createdAt = object.value(QStringLiteral("createdAt")).toString();
    return worktree;
}

}
