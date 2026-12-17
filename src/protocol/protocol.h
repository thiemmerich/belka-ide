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

QString defaultSocketPath();
QString defaultDataDir();

QByteArray encodeLine(const QJsonObject& message);

}
