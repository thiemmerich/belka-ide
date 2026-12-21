#pragma once

#include "protocol/protocol.h"

#include <QList>
#include <QPoint>
#include <QString>
#include <QWidget>

#include <memory>

class QVBoxLayout;

namespace belka::backend {
class AgentBackend;
}

namespace belka::review {
class ReviewSession;
struct ReviewComment;
}

namespace belka::app {

class PrsFilesView : public QWidget {
    Q_OBJECT

public:
    struct Candidate {
        QString path;
        QString agentName;
    };

    explicit PrsFilesView(QWidget* parent = nullptr);
    ~PrsFilesView() override;

    void setBackend(backend::AgentBackend* agentBackend);
    void setPullRequest(const protocol::PullRequest& pr, const QList<Candidate>& candidates);
    void setReviewSession(review::ReviewSession* session);
    void openFile(const QString& path, int rightLine);

    int fileCount() const;
    QString worktreePath() const;
    QString headRef() const;
    QString bandText() const;
    QString messageText() const;
    QString currentPath() const;
    bool showingDiff() const;

signals:
    void changesLoaded(int count);
    void commentRequested(const QString& reviewKey, const QString& file, int line, const QString& lineText,
                          const QPoint& globalPos);
    void sendThreadToAgentRequested(const protocol::PullRequest& pr, const protocol::PullRequestThread& thread);
    void sendReviewRequested(const protocol::PullRequest& pr);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Private;

    void showScan();
    void showFileResult();
    void showFile(int index);
    void showFileStep(int step);
    void selectPendingFile();
    void showDiffMessage(const QString& text);
    void rebuildList();
    void requestComment(int rightLine);
    void updateRowSelection();
    void updateToolbar();
    void setUnified(bool unified);
    void stepChunk(int step);
    void goToChunk(int index);
    int activeChunkCount() const;
    int activeChunk() const;
    void loadThreads();
    void applyThreads();
    void updateThreadNotes();
    void markLines();
    void onMarkerClicked(bool rightSide, int line, QPoint globalPos);
    void openCard(const QList<protocol::PullRequestThread>& threads, const QList<review::ReviewComment>& pending,
                  QPoint anchorGlobal);
    QVBoxLayout* startCard(const QString& title);
    void showCard(QPoint anchorGlobal);
    void closeThread();
    void placeThreadCard(QPoint anchorGlobal);
    void updateReview();
    void updateReviewFooter();
    void removePending(int id);
    bool hasUnresolvedThread(const QString& path) const;
    QString ageText(const QString& isoTime) const;

    std::unique_ptr<Private> d;
};

}
