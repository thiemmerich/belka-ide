#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace belka::protocol {

constexpr int kVersion = 1;

enum class Status { Idle, Working, Blocked, Done, Unknown };

QString statusToString(Status status);
Status statusFromString(QStringView value);

struct Space {
    QString id;
    QString name;
    QString cwd;
    QStringList worktreePatterns;
    int order = 0;
};

struct Terminal {
    QString id;
    QString spaceId;
    QString name;
    QString cwd;
    QString foregroundCwd;
    int cols = 80;
    int rows = 24;
    bool alive = true;
    std::optional<int> exitCode;
    QString agent;
    Status status = Status::Unknown;
    QString blockedReason;
    QString agentSession;
    QString title;
    int order = 0;
    bool canWriteGeneral = false;
    bool mcpConnected = false;
    bool manager = false;
    QString agentCommand;
};

inline constexpr auto kGeneralBoard = "general";

inline constexpr int kNoteWidth = 220;
inline constexpr int kNoteHeight = 160;
inline constexpr int kNoteGap = 20;
inline constexpr int kBoardMargin = 24;
inline constexpr int kBoardColumns = 6;
inline constexpr int kBoardRows = 50;

struct Note {
    QString id;
    QString boardId;
    QString title;
    QString body;
    QString color = QStringLiteral("yellow");
    QStringList tags;
    QString author;
    QString assignee;
    QStringList links;
    int x = 0;
    int y = 0;
    int queuePosition = 0;
    QString createdAt;
    QString updatedAt;
    QString doneAt;
    QString doneBy;
    bool locked = false;
};

struct AgentWorktree {
    QString terminalId;
    QString spaceId;
    QString path;
    QString base;
    QString createdAt;
};

struct Activity {
    QString id;
    QString terminalId;
    QString spaceId;
    QString text;
    QString author;
    bool current = false;
    QString createdAt;
    QString updatedAt;
};

struct PullRequestCheck {
    QString name;
    QString state;
    QString url;
    QString detail;
};

struct PullRequestReview {
    QString author;
    QString state;
    QString submittedAt;
};

struct PullRequestComment {
    QString author;
    QString path;
    int line = 0;
    QString body;
    QString diffHunk;
    QString url;
    QString createdAt;
};

struct PullRequestThreadComment {
    QString author;
    QString body;
    QString createdAt;
    bool isNew = false;
};

struct PullRequestThread {
    QString path;
    int line = 0;
    int originalLine = 0;
    QString side;
    bool resolved = false;
    bool outdated = false;
    QString url;
    QList<PullRequestThreadComment> comments;
};

struct PullRequest {
    QString id;
    QString spaceId;
    QString terminalId;
    QString repo;
    int number = 0;
    QString url;
    QString title;
    QString headRef;
    QString headOid;
    QString baseRef;
    QString state = QStringLiteral("open");
    bool draft = false;
    QString mergeable = QStringLiteral("unknown");
    QString checks = QStringLiteral("none");
    QList<PullRequestCheck> checkList;
    QString review = QStringLiteral("none");
    QList<PullRequestReview> reviews;
    int newComments = 0;
    QList<PullRequestComment> comments;
    QString updatedAt;
    QString syncedAt;
    QString closedAt;
};

struct PullRequestCandidate {
    QString terminalId;
    QString agentName;
    QString repo;
    int number = 0;
    QString url;
    QString title;
    QString headRef;
};

struct Snapshot {
    QList<Space> spaces;
    QList<Terminal> terminals;
};

QJsonObject toJson(const Space& space);
QJsonObject toJson(const Terminal& terminal);
QJsonObject toJson(const Snapshot& snapshot);
std::optional<Space> spaceFromJson(const QJsonObject& object);
std::optional<Terminal> terminalFromJson(const QJsonObject& object);
std::optional<Snapshot> snapshotFromJson(const QJsonObject& object);
QJsonObject toJson(const Note& note);
std::optional<Note> noteFromJson(const QJsonObject& object);
QJsonObject toJson(const AgentWorktree& worktree);
std::optional<AgentWorktree> agentWorktreeFromJson(const QJsonObject& object);
QJsonObject toJson(const Activity& activity);
std::optional<Activity> activityFromJson(const QJsonObject& object);
QJsonObject toJson(const PullRequest& pr);
std::optional<PullRequest> pullRequestFromJson(const QJsonObject& object);
QJsonObject toJson(const PullRequestThreadComment& comment);
QJsonObject toJson(const PullRequestThread& thread);
std::optional<PullRequestThread> pullRequestThreadFromJson(const QJsonObject& object);
bool isFailingCheck(const QString& state);
QJsonObject toJson(const PullRequestCandidate& candidate);
std::optional<PullRequestCandidate> pullRequestCandidateFromJson(const QJsonObject& object);

QString defaultSocketPath();
QString legacySocketPath();
QString defaultDataDir();

QByteArray encodeLine(const QJsonObject& message);

}
