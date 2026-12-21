#pragma once

#include "model/modeltypes.h"
#include "protocol/protocol.h"

#include <QList>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <memory>

class QLabel;
class QLayout;

namespace belka::review {
class ReviewSession;
}

namespace belka::backend {
class AgentBackend;
}

namespace belka::app {

class PrsView : public QWidget {
    Q_OBJECT

public:
    explicit PrsView(QWidget* parent = nullptr);
    ~PrsView() override;

    void setBackend(backend::AgentBackend* agentBackend);
    void setSnapshot(const model::Snapshot& snapshot);
    void selectSpace(const QString& workspaceId);
    void setActive(bool active);
    void selectPullRequest(const QString& prId);
    void addByUrl(const QString& url);
    void setReviewSession(review::ReviewSession* session);

signals:
    void countChanged(int count);
    void statusMessage(const QString& message);
    void sendToAgentRequested(const belka::protocol::PullRequest& pr);
    void commentRequested(const QString& reviewKey, const QString& file, int line, const QString& lineText,
                          const QPoint& globalPos);
    void sendReviewRequested(const belka::protocol::PullRequest& pr);
    void sendThreadToAgentRequested(const belka::protocol::PullRequest& pr, const belka::protocol::PullRequestThread& thread);

private:
    struct Private;

    void buildUi();
    void connectBackend();
    void setUnsupported(bool unsupported);
    void loadPullRequests();
    void loadWorktrees();
    void updateFiles(const protocol::PullRequest& pr);
    void updateTabTexts();
    void refreshCommits();
    void openThreadFile(const QString& path, int rightLine);
    QWidget* makeTabs();
    void applyList(const QList<protocol::PullRequest>& prs, bool closedList);
    void applyChange(const protocol::PullRequest& pr);
    void eraseFromLists(const QString& prId);
    void ensureSelection();
    void afterListChange();
    void updateNotice();
    void updateHeader();
    void updateAges();
    void rebuildLists();
    void rebuildClosed();
    void rebuildDetail();
    QStringList agentNames() const;
    QWidget* makeRow(const protocol::PullRequest& pr, bool selected);
    QWidget* makeClosedRow(const protocol::PullRequest& pr);
    QWidget* makeDetailHead(const protocol::PullRequest& pr);
    QWidget* makeChecksSection(const protocol::PullRequest& pr);
    QWidget* makeReviewsSection(const protocol::PullRequest& pr);
    QWidget* makeCommentsSection(const protocol::PullRequest& pr);
    QWidget* makeCommentCard(const protocol::PullRequestComment& comment);
    QLayout* makeTagsRow(const protocol::PullRequest& pr);
    QLabel* makeAgo(const QString& isoTime);
    void askAddPullRequest();
    void findAgentPullRequests();
    void askCandidates(const QList<protocol::PullRequestCandidate>& candidates);
    void markSeen(const QString& prId);
    void stopTracking(const QString& prId);
    void reopen(const QString& prId);
    QString agentName(const QString& terminalId) const;
    QString agoText(const QString& isoTime) const;
    QString errorText(const QString& error) const;

    std::unique_ptr<Private> d;
};

}
