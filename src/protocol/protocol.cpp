#include "protocol/protocol.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

#include "protocol/winsecurity.h"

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
            {QStringLiteral("blockedReason"), terminal.blockedReason},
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
    terminal.blockedReason = object.value(QStringLiteral("blockedReason")).toString();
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
    const QString sid = currentUserSid();
    if (!sid.isEmpty())
        return QStringLiteral("belka-") + sid;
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

QString legacySocketPath()
{
#ifdef Q_OS_WIN
    const QString user = qEnvironmentVariable("USERNAME");
    const QString legacy = QStringLiteral("belka-") + (user.isEmpty() ? QStringLiteral("user") : user);
    if (qEnvironmentVariableIsEmpty("BELKA_SOCKET_PATH") && legacy != defaultSocketPath())
        return legacy;
#endif
    return {};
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
            {QStringLiteral("doneBy"), note.doneBy.isEmpty() ? QJsonValue() : QJsonValue(note.doneBy)},
            {QStringLiteral("locked"), note.locked}};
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
    note.locked = object.value(QStringLiteral("locked")).toBool(false);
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

QJsonObject toJson(const PullRequest& pr)
{
    QJsonArray checks;
    for (const PullRequestCheck& check : pr.checkList)
        checks.append(QJsonObject{{QStringLiteral("name"), check.name},
                                  {QStringLiteral("state"), check.state},
                                  {QStringLiteral("url"), check.url},
                                  {QStringLiteral("detail"), check.detail}});
    QJsonArray reviews;
    for (const PullRequestReview& review : pr.reviews)
        reviews.append(QJsonObject{{QStringLiteral("author"), review.author},
                                   {QStringLiteral("state"), review.state},
                                   {QStringLiteral("submittedAt"), review.submittedAt}});
    QJsonArray comments;
    for (const PullRequestComment& comment : pr.comments)
        comments.append(QJsonObject{{QStringLiteral("author"), comment.author},
                                    {QStringLiteral("path"), comment.path},
                                    {QStringLiteral("line"), comment.line},
                                    {QStringLiteral("body"), comment.body},
                                    {QStringLiteral("diffHunk"), comment.diffHunk},
                                    {QStringLiteral("url"), comment.url},
                                    {QStringLiteral("createdAt"), comment.createdAt}});
    return {{QStringLiteral("id"), pr.id},
            {QStringLiteral("spaceId"), pr.spaceId},
            {QStringLiteral("terminalId"), pr.terminalId},
            {QStringLiteral("repo"), pr.repo},
            {QStringLiteral("number"), pr.number},
            {QStringLiteral("url"), pr.url},
            {QStringLiteral("title"), pr.title},
            {QStringLiteral("headRef"), pr.headRef},
            {QStringLiteral("headOid"), pr.headOid},
            {QStringLiteral("baseRef"), pr.baseRef},
            {QStringLiteral("state"), pr.state},
            {QStringLiteral("draft"), pr.draft},
            {QStringLiteral("mergeable"), pr.mergeable},
            {QStringLiteral("checks"), pr.checks},
            {QStringLiteral("checkList"), checks},
            {QStringLiteral("review"), pr.review},
            {QStringLiteral("reviews"), reviews},
            {QStringLiteral("newComments"), pr.newComments},
            {QStringLiteral("comments"), comments},
            {QStringLiteral("updatedAt"), pr.updatedAt},
            {QStringLiteral("syncedAt"), pr.syncedAt},
            {QStringLiteral("closedAt"), pr.closedAt}};
}

bool isFailingCheck(const QString& state)
{
    return state == QLatin1String("failure") || state == QLatin1String("failing");
}

std::optional<PullRequest> pullRequestFromJson(const QJsonObject& object)
{
    PullRequest pr;
    pr.id = object.value(QStringLiteral("id")).toString();
    pr.spaceId = object.value(QStringLiteral("spaceId")).toString();
    if (pr.id.isEmpty() || pr.spaceId.isEmpty())
        return std::nullopt;
    pr.terminalId = object.value(QStringLiteral("terminalId")).toString();
    pr.repo = object.value(QStringLiteral("repo")).toString();
    pr.number = object.value(QStringLiteral("number")).toInt();
    pr.url = object.value(QStringLiteral("url")).toString();
    pr.title = object.value(QStringLiteral("title")).toString();
    pr.headRef = object.value(QStringLiteral("headRef")).toString();
    pr.headOid = object.value(QStringLiteral("headOid")).toString();
    pr.baseRef = object.value(QStringLiteral("baseRef")).toString();
    pr.state = object.value(QStringLiteral("state")).toString(QStringLiteral("open"));
    pr.draft = object.value(QStringLiteral("draft")).toBool();
    pr.mergeable = object.value(QStringLiteral("mergeable")).toString(QStringLiteral("unknown"));
    pr.checks = object.value(QStringLiteral("checks")).toString(QStringLiteral("none"));
    for (const QJsonValue& value : object.value(QStringLiteral("checkList")).toArray()) {
        const QJsonObject item = value.toObject();
        pr.checkList.append({item.value(QStringLiteral("name")).toString(),
                             item.value(QStringLiteral("state")).toString(),
                             item.value(QStringLiteral("url")).toString(),
                             item.value(QStringLiteral("detail")).toString()});
    }
    pr.review = object.value(QStringLiteral("review")).toString(QStringLiteral("none"));
    for (const QJsonValue& value : object.value(QStringLiteral("reviews")).toArray()) {
        const QJsonObject item = value.toObject();
        pr.reviews.append({item.value(QStringLiteral("author")).toString(),
                           item.value(QStringLiteral("state")).toString(),
                           item.value(QStringLiteral("submittedAt")).toString()});
    }
    pr.newComments = object.value(QStringLiteral("newComments")).toInt();
    for (const QJsonValue& value : object.value(QStringLiteral("comments")).toArray()) {
        const QJsonObject item = value.toObject();
        pr.comments.append({item.value(QStringLiteral("author")).toString(),
                            item.value(QStringLiteral("path")).toString(),
                            item.value(QStringLiteral("line")).toInt(),
                            item.value(QStringLiteral("body")).toString(),
                            item.value(QStringLiteral("diffHunk")).toString(),
                            item.value(QStringLiteral("url")).toString(),
                            item.value(QStringLiteral("createdAt")).toString()});
    }
    pr.updatedAt = object.value(QStringLiteral("updatedAt")).toString();
    pr.syncedAt = object.value(QStringLiteral("syncedAt")).toString();
    pr.closedAt = object.value(QStringLiteral("closedAt")).toString();
    return pr;
}

QJsonObject toJson(const PullRequestThreadComment& comment)
{
    return {{QStringLiteral("author"), comment.author},
            {QStringLiteral("body"), comment.body},
            {QStringLiteral("createdAt"), comment.createdAt},
            {QStringLiteral("new"), comment.isNew}};
}

QJsonObject toJson(const PullRequestThread& thread)
{
    QJsonArray comments;
    for (const PullRequestThreadComment& comment : thread.comments)
        comments.append(toJson(comment));
    return {{QStringLiteral("path"), thread.path},
            {QStringLiteral("line"), thread.line},
            {QStringLiteral("originalLine"), thread.originalLine},
            {QStringLiteral("side"), thread.side},
            {QStringLiteral("resolved"), thread.resolved},
            {QStringLiteral("outdated"), thread.outdated},
            {QStringLiteral("url"), thread.url},
            {QStringLiteral("comments"), comments}};
}

std::optional<PullRequestThread> pullRequestThreadFromJson(const QJsonObject& object)
{
    PullRequestThread thread;
    thread.path = object.value(QStringLiteral("path")).toString();
    thread.line = object.value(QStringLiteral("line")).toInt();
    thread.originalLine = object.value(QStringLiteral("originalLine")).toInt();
    thread.side = object.value(QStringLiteral("side")).toString();
    thread.resolved = object.value(QStringLiteral("resolved")).toBool();
    thread.outdated = object.value(QStringLiteral("outdated")).toBool();
    thread.url = object.value(QStringLiteral("url")).toString();
    for (const QJsonValue& value : object.value(QStringLiteral("comments")).toArray()) {
        const QJsonObject item = value.toObject();
        PullRequestThreadComment comment;
        comment.author = item.value(QStringLiteral("author")).toString();
        comment.body = item.value(QStringLiteral("body")).toString();
        comment.createdAt = item.value(QStringLiteral("createdAt")).toString();
        comment.isNew = item.value(QStringLiteral("new")).toBool();
        thread.comments.append(comment);
    }
    return thread;
}

QJsonObject toJson(const PullRequestCandidate& candidate)
{
    return {{QStringLiteral("terminalId"), candidate.terminalId},
            {QStringLiteral("agentName"), candidate.agentName},
            {QStringLiteral("repo"), candidate.repo},
            {QStringLiteral("number"), candidate.number},
            {QStringLiteral("url"), candidate.url},
            {QStringLiteral("title"), candidate.title},
            {QStringLiteral("headRef"), candidate.headRef}};
}

std::optional<PullRequestCandidate> pullRequestCandidateFromJson(const QJsonObject& object)
{
    PullRequestCandidate candidate;
    candidate.terminalId = object.value(QStringLiteral("terminalId")).toString();
    candidate.agentName = object.value(QStringLiteral("agentName")).toString();
    candidate.repo = object.value(QStringLiteral("repo")).toString();
    candidate.number = object.value(QStringLiteral("number")).toInt();
    candidate.url = object.value(QStringLiteral("url")).toString();
    candidate.title = object.value(QStringLiteral("title")).toString();
    candidate.headRef = object.value(QStringLiteral("headRef")).toString();
    if (candidate.repo.isEmpty() || candidate.number <= 0)
        return std::nullopt;
    return candidate;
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
