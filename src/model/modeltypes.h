#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

namespace belka::model {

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
    QString blockedReason;
};

struct Snapshot {
    QList<Workspace> workspaces;
    QList<Agent> agents;

    QList<Agent> agentsIn(const QString& workspaceId) const;
    Agent* findAgent(const QString& paneId);
    const Agent* findAgent(const QString& paneId) const;
    QStringList agentPaneIds() const;
};

}
