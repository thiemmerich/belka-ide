#include "app/serverrestart.h"

#include "backend/belkabackend.h"
#include "theme/theme.h"

#include <QCoreApplication>

namespace belka::app {

namespace {

QString statusLabel(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working: return QCoreApplication::translate("ServerRestart", "working");
    case model::AgentStatus::Blocked: return QCoreApplication::translate("ServerRestart", "blocked");
    case model::AgentStatus::Done: return QCoreApplication::translate("ServerRestart", "done");
    default: return QCoreApplication::translate("ServerRestart", "idle");
    }
}

QColor statusColor(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working: return theme::statusWorking;
    case model::AgentStatus::Blocked: return theme::statusBlocked;
    case model::AgentStatus::Done: return theme::statusDone;
    default: return theme::statusIdle;
    }
}

QString spaceName(const model::Snapshot& snapshot, const QString& workspaceId)
{
    for (const model::Workspace& workspace : snapshot.workspaces) {
        if (workspace.id == workspaceId)
            return workspace.label;
    }
    return {};
}

}

ServerNotice serverNotice(bool connected, bool restarting, bool outdated, const QString& serverVersion,
                          const QString& windowVersion)
{
    if (restarting)
        return {QCoreApplication::translate("ServerRestart", "Restarting server…"), true};
    if (connected && outdated) {
        const QString running = serverVersion.isEmpty()
            ? QCoreApplication::translate("ServerRestart", "previous")
            : serverVersion;
        return {QCoreApplication::translate("ServerRestart", "Server %1 · restart to use %2")
                    .arg(running, windowVersion),
                false};
    }
    return {};
}

LiveTerminals liveTerminals(const model::Snapshot& snapshot)
{
    LiveTerminals live;
    for (const model::Agent& agent : snapshot.agents) {
        if (!agent.alive)
            continue;
        ++live.alive;
        if (agent.status == model::AgentStatus::Working)
            ++live.working;
    }
    return live;
}

QString restartButtonText(int working)
{
    if (working > 0)
        return QCoreApplication::translate("ServerRestart", "Restart anyway (%1 working)").arg(working);
    return QCoreApplication::translate("ServerRestart", "Restart server");
}

ConfirmRequest restartRequest(const model::Snapshot& snapshot, bool outdated, const QString& serverVersion,
                              const QString& windowVersion)
{
    ConfirmRequest request;
    request.title = QCoreApplication::translate("ServerRestart", "Restart the server");
    request.text = outdated
        ? QCoreApplication::translate("ServerRestart",
                                      "The running server is from an earlier version. Restart to use the new features.")
        : QCoreApplication::translate("ServerRestart",
                                      "Restarts belka-server. Use it to unstick a server with a problem.");
    request.informative = QCoreApplication::translate("ServerRestart", "Running: %1 · This window: %2")
                              .arg(serverVersion.isEmpty()
                                       ? QCoreApplication::translate("ServerRestart", "unknown")
                                       : serverVersion,
                                   windowVersion.isEmpty()
                                       ? QCoreApplication::translate("ServerRestart", "unknown")
                                       : windowVersion);
    request.tone = DialogTone::Warning;
    request.cancelText = QCoreApplication::translate("ServerRestart", "Not now");

    const LiveTerminals live = liveTerminals(snapshot);
    request.listHeading = live.alive == 0
        ? QCoreApplication::translate("ServerRestart", "No open terminal will be closed.")
        : QCoreApplication::translate("ServerRestart", "These terminals will be closed:");
    for (const model::Agent& agent : snapshot.agents) {
        if (!agent.alive)
            continue;
        const QString space = spaceName(snapshot, agent.workspaceId);
        ConfirmRow row;
        row.label = space.isEmpty() ? agent.title : QStringLiteral("%1 · %2").arg(agent.title, space);
        row.color = statusColor(agent.status);
        row.status = statusLabel(agent.status);
        row.highlighted = agent.status == model::AgentStatus::Working;
        request.rows.append(row);
    }

    request.footnote = QCoreApplication::translate("ServerRestart",
        "Files, worktrees, board and activities stay. The agents' conversations can be resumed "
        "(in Claude Code, claude --resume).");
    request.confirmText = restartButtonText(live.working);
    return request;
}

void askRestartServer(QWidget* parent, backend::BelkaBackend* backend)
{
    const ConfirmRequest request = restartRequest(backend->snapshot(), backend->outdated(),
                                                  backend->serverVersion(),
                                                  QCoreApplication::applicationVersion());
    if (askConfirmation(parent, request))
        backend->restartServer();
}

}
