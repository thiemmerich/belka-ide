#pragma once

#include "backend/herdr/herdrprotocol.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <memory>

namespace belka::backend {
class AgentBackend;
}

namespace belka::app {

class ConsoleView : public QWidget {
    Q_OBJECT

public:
    explicit ConsoleView(QWidget* parent = nullptr);
    ~ConsoleView() override;

    void setAttachEnabled(bool enabled);
    void setAttachCommand(std::function<QStringList(const QString& paneId)> command);
    void setBackend(backend::AgentBackend* agentBackend);
    void setSnapshot(const herdr::Snapshot& snapshot);
    void setAgentsChanged(const herdr::Snapshot& snapshot, const QSet<QString>& paneIds);
    void setAgentStatus(const QString& paneId, herdr::AgentStatus status);
    void setChangeCounts(const QHash<QString, int>& changedFilesByPane);
    void setBranches(const QHash<QString, QString>& branchByPane);
    void setWorktreePaths(const QHash<QString, QString>& worktreeByPane);
    void setActivityCounts(const QHash<QString, int>& activitiesByPane);

    QString currentWorkspaceId() const;
    QString currentPaneId() const;
    void selectWorkspace(const QString& workspaceId);
    void selectAgent(const QString& paneId);

    void setSidebarCollapsed(bool collapsed);
    bool isSidebarCollapsed() const;

signals:
    void newSpaceRequested();
    void newAgentRequested(const QString& workspaceId);
    void renameSpaceRequested(const QString& workspaceId);
    void closeSpaceRequested(const QString& workspaceId);
    void renameAgentRequested(const QString& paneId);
    void configureSpaceRequested(const QString& workspaceId);
    void currentWorkspaceChanged(const QString& workspaceId);
    void currentAgentChanged(const QString& paneId);
    void reviewRequested(const QString& paneId);
    void activitiesRequested(const QString& paneId);
    void mcpPromptRequested(const QString& paneId);
    void sidebarCollapsedChanged(bool collapsed);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

}
