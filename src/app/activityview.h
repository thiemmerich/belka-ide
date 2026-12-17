#pragma once

#include "backend/herdr/herdrprotocol.h"
#include "protocol/protocol.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QWidget>

#include <memory>

namespace belka::backend {
class AgentBackend;
}

namespace belka::app {

struct WorktreeState {
    QString path;
    QString branch;
    int changedFiles = 0;
};

class ActivityView : public QWidget {
    Q_OBJECT

public:
    explicit ActivityView(QWidget* parent = nullptr);
    ~ActivityView() override;

    void setBackend(backend::AgentBackend* agentBackend);
    void setSnapshot(const herdr::Snapshot& snapshot);
    void setAgentsChanged(const herdr::Snapshot& snapshot, const QSet<QString>& paneIds);
    void setWorktrees(const QHash<QString, WorktreeState>& worktrees);
    void selectSpace(const QString& workspaceId);
    void setActive(bool active);
    bool hasAttention() const;
    void focusAgent(const QString& paneId);

signals:
    void attentionChanged(bool attention);
    void countChanged(int count);
    void agentCountsChanged(const QHash<QString, int>& activitiesByAgent);
    void statusMessage(const QString& message);
    void agentActivityDone(const QString& message);
    void terminalRequested(const QString& paneId);
    void reviewRequested(const QString& paneId);
    void activityPromptRequested(const QString& paneId);

private:
    struct Private;

    void buildUi();
    void connectBackend();
    void loadActivities();
    void applyActivities(const QList<protocol::Activity>& activities);
    void upsertActivity(const protocol::Activity& activity);
    void removeActivity(const QString& activityId);
    void setUnsupported(bool unsupported);
    void rebuild();
    void ensureCard(const QString& paneId);
    void updateHeaders();
    void updateCount();
    void showToast(const QString& text, bool withUndo);
    void hideToast();
    void markAttention();
    void createActivity(const QString& paneId, const QString& text);
    void doneActivity(const QString& activityId);
    void deleteActivity(const QString& activityId);
    void undoDone();
    QWidget* makeRow(const protocol::Activity& activity, QWidget* parent);
    QWidget* makeAgentRow(const herdr::Agent& agent, const QList<protocol::Activity>& items, QWidget* parent);

    std::unique_ptr<Private> d;
};

}
