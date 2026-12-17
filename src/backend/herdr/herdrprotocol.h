#pragma once

#include "model/modeltypes.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace belka::herdr {

std::optional<model::Snapshot> parseSnapshotResponse(const QJsonObject& response, QString* error = nullptr);

enum class EventKind { AgentStatusChanged, Structural, Other };

struct Event {
    EventKind kind = EventKind::Other;
    QString name;
    QString paneId;
    QString workspaceId;
    model::AgentStatus status = model::AgentStatus::Unknown;
};

QString normalizeEventName(const QString& rawName);
Event parseEvent(const QJsonObject& message);

QByteArray encodeRequest(const QString& id, const QString& method, const QJsonObject& params = {});
QJsonObject makeSubscribeParams(const QStringList& agentPaneIds);

}
