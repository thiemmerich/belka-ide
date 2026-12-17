#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringList>

#include <optional>

namespace belka::herdr {

enum class AgentStatus { Idle, Working, Blocked, Done, Unknown };

AgentStatus agentStatusFromString(QStringView value);
QString agentStatusToString(AgentStatus status);

struct Workspace {
    QString id;
    QString label;
    int number = 0;
    QString cwd;
    QStringList worktreePatterns;
    bool focused = false;
    AgentStatus status = AgentStatus::Unknown;
};

struct Agent {
    QString paneId;
    QString workspaceId;
    QString tabId;
    QString agent;
    QString title;
    QString cwd;
    AgentStatus status = AgentStatus::Unknown;
    bool focused = false;
    bool alive = true;
    QString agentSession;
    bool canWriteGeneral = false;
    bool mcpConnected = false;
    bool manager = false;
    QString agentCommand;
};

struct Snapshot {
    QList<Workspace> workspaces;
    QList<Agent> agents;

    QList<Agent> agentsIn(const QString& workspaceId) const;
    Agent* findAgent(const QString& paneId);
    const Agent* findAgent(const QString& paneId) const;
    QStringList agentPaneIds() const;
};

std::optional<Snapshot> parseSnapshotResponse(const QJsonObject& response, QString* error = nullptr);

enum class EventKind { AgentStatusChanged, Structural, Other };

struct Event {
    EventKind kind = EventKind::Other;
    QString name;
    QString paneId;
    QString workspaceId;
    AgentStatus status = AgentStatus::Unknown;
};

QString normalizeEventName(const QString& rawName);
Event parseEvent(const QJsonObject& message);

QByteArray encodeRequest(const QString& id, const QString& method, const QJsonObject& params = {});
QJsonObject makeSubscribeParams(const QStringList& agentPaneIds);

}
