#include "backend/herdr/herdrprotocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>

namespace belka::herdr {

namespace {

const QStringList kStructuralEvents {
    QStringLiteral("pane.created"),
    QStringLiteral("pane.closed"),
    QStringLiteral("pane.updated"),
    QStringLiteral("pane.moved"),
    QStringLiteral("pane.exited"),
    QStringLiteral("pane.agent_detected"),
    QStringLiteral("workspace.created"),
    QStringLiteral("workspace.closed"),
    QStringLiteral("workspace.updated"),
    QStringLiteral("workspace.renamed"),
    QStringLiteral("workspace.moved"),
    QStringLiteral("workspace.reordered"),
    QStringLiteral("workspace.focused"),
    QStringLiteral("tab.created"),
    QStringLiteral("tab.closed"),
    QStringLiteral("tab.moved"),
};

QString idFromEventData(const QJsonObject& data, const char* key)
{
    const QString direct = data.value(QLatin1String(key)).toString();
    if (!direct.isEmpty()) {
        return direct;
    }
    return data.value(QLatin1String("pane")).toObject().value(QLatin1String(key)).toString();
}

}

std::optional<model::Snapshot> parseSnapshotResponse(const QJsonObject& response, QString* error)
{
    if (response.contains(QLatin1String("error"))) {
        if (error) {
            *error = response.value(QLatin1String("error")).toObject().value(QLatin1String("message")).toString();
        }
        return std::nullopt;
    }

    const QJsonValue snapshotValue = response.value(QLatin1String("result")).toObject().value(QLatin1String("snapshot"));
    if (!snapshotValue.isObject()) {
        if (error) {
            *error = QStringLiteral("missing snapshot");
        }
        return std::nullopt;
    }
    const QJsonObject json = snapshotValue.toObject();

    model::Snapshot snapshot;
    for (const QJsonValue& value : json.value(QLatin1String("workspaces")).toArray()) {
        const QJsonObject item = value.toObject();
        model::Workspace workspace;
        workspace.id = item.value(QLatin1String("workspace_id")).toString();
        workspace.label = item.value(QLatin1String("label")).toString();
        workspace.number = item.value(QLatin1String("number")).toInt();
        workspace.focused = item.value(QLatin1String("focused")).toBool();
        workspace.status = model::agentStatusFromString(item.value(QLatin1String("agent_status")).toString());
        snapshot.workspaces.append(workspace);
    }

    for (const QJsonValue& value : json.value(QLatin1String("agents")).toArray()) {
        const QJsonObject item = value.toObject();
        model::Agent agent;
        agent.paneId = item.value(QLatin1String("pane_id")).toString();
        agent.workspaceId = item.value(QLatin1String("workspace_id")).toString();
        agent.tabId = item.value(QLatin1String("tab_id")).toString();
        agent.agent = item.value(QLatin1String("agent")).toString();
        agent.title = item.value(QLatin1String("terminal_title_stripped")).toString();
        const QString foregroundCwd = item.value(QLatin1String("foreground_cwd")).toString();
        agent.cwd = foregroundCwd.isEmpty() ? item.value(QLatin1String("cwd")).toString() : foregroundCwd;
        agent.status = model::agentStatusFromString(item.value(QLatin1String("agent_status")).toString());
        agent.focused = item.value(QLatin1String("focused")).toBool();
        agent.agentSession = item.value(QLatin1String("agent_session")).toString();
        snapshot.agents.append(agent);
    }

    return snapshot;
}

QString normalizeEventName(const QString& rawName)
{
    if (rawName.contains(u'.')) {
        return rawName;
    }
    QString name = rawName;
    const qsizetype underscore = name.indexOf(u'_');
    if (underscore >= 0) {
        name[underscore] = u'.';
    }
    return name;
}

Event parseEvent(const QJsonObject& message)
{
    Event event;
    if (!message.contains(QLatin1String("event"))) {
        return event;
    }

    event.name = normalizeEventName(message.value(QLatin1String("event")).toString());
    const QJsonObject data = message.value(QLatin1String("data")).toObject();

    if (event.name == QLatin1String("pane.agent_status_changed")) {
        event.kind = EventKind::AgentStatusChanged;
        event.paneId = data.value(QLatin1String("pane_id")).toString();
        event.workspaceId = data.value(QLatin1String("workspace_id")).toString();
        event.status = model::agentStatusFromString(data.value(QLatin1String("agent_status")).toString());
    } else if (kStructuralEvents.contains(event.name)) {
        event.kind = EventKind::Structural;
        event.paneId = idFromEventData(data, "pane_id");
        event.workspaceId = idFromEventData(data, "workspace_id");
    }

    return event;
}

QByteArray encodeRequest(const QString& id, const QString& method, const QJsonObject& params)
{
    const QJsonObject request {
        {QLatin1String("id"), id},
        {QLatin1String("method"), method},
        {QLatin1String("params"), params},
    };
    return QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
}

QJsonObject makeSubscribeParams(const QStringList& agentPaneIds)
{
    QJsonArray subscriptions;
    for (const QString& name : kStructuralEvents) {
        subscriptions.append(QJsonObject {{QLatin1String("type"), name}});
    }
    for (const QString& paneId : agentPaneIds) {
        subscriptions.append(QJsonObject {
            {QLatin1String("type"), QStringLiteral("pane.agent_status_changed")},
            {QLatin1String("pane_id"), paneId},
        });
    }
    return QJsonObject {{QLatin1String("subscriptions"), subscriptions}};
}

}
