#include "model/modeltypes.h"

namespace belka::model {

AgentStatus agentStatusFromString(QStringView value)
{
    if (value == u"idle") {
        return AgentStatus::Idle;
    }
    if (value == u"working") {
        return AgentStatus::Working;
    }
    if (value == u"blocked") {
        return AgentStatus::Blocked;
    }
    if (value == u"done") {
        return AgentStatus::Done;
    }
    return AgentStatus::Unknown;
}

QString agentStatusToString(AgentStatus status)
{
    switch (status) {
    case AgentStatus::Idle:
        return QStringLiteral("idle");
    case AgentStatus::Working:
        return QStringLiteral("working");
    case AgentStatus::Blocked:
        return QStringLiteral("blocked");
    case AgentStatus::Done:
        return QStringLiteral("done");
    case AgentStatus::Unknown:
        break;
    }
    return QStringLiteral("unknown");
}

QList<Agent> Snapshot::agentsIn(const QString& workspaceId) const
{
    QList<Agent> result;
    for (const Agent& agent : agents) {
        if (agent.workspaceId == workspaceId) {
            result.append(agent);
        }
    }
    return result;
}

Agent* Snapshot::findAgent(const QString& paneId)
{
    for (Agent& agent : agents) {
        if (agent.paneId == paneId) {
            return &agent;
        }
    }
    return nullptr;
}

const Agent* Snapshot::findAgent(const QString& paneId) const
{
    for (const Agent& agent : agents) {
        if (agent.paneId == paneId) {
            return &agent;
        }
    }
    return nullptr;
}

QStringList Snapshot::agentPaneIds() const
{
    QStringList ids;
    for (const Agent& agent : agents) {
        ids.append(agent.paneId);
    }
    return ids;
}

}
