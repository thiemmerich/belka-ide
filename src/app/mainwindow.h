#pragma once

#include "git/worktreescanner.h"
#include "model/modeltypes.h"
#include "protocol/protocol.h"

#include <QElapsedTimer>
#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <QStringList>

class QLabel;
class QStackedWidget;
class QTimer;

namespace belka::backend {
class AgentBackend;
}

namespace belka::review {
class CommentPopover;
class ReviewSender;
class ReviewSession;
}

namespace belka::app {

class ActivityView;
class BoardView;
class ConsoleView;
class GitToolView;
class IssuesView;
class PrsView;
class SettingsView;
class ToolRail;
class TopBar;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    enum class Tool { Console, Git, Activity, Board, Settings, PullRequests, Issues };

    explicit MainWindow(QWidget* parent = nullptr);
    MainWindow(backend::AgentBackend* backend, QWidget* parent);
    ~MainWindow() override;

    void showTool(Tool tool);
    void showStatus(const QString& message, int timeoutMs = 0);
    backend::AgentBackend* backend() const { return m_backend; }

protected:
    void changeEvent(QEvent* event) override;

private:
    void buildStatusBar();
    void connectBackend();
    void connectReview();
    void connectChrome();
    void showSpaceMenu(const QPoint& globalPos);
    void showAbout();
    void sendMcpPrompt(const QString& paneId);
    void createSpace();
    void renameSpace(const QString& workspaceId);
    void closeSpace(const QString& workspaceId);
    void renameAgent(const QString& paneId);
    void createAgent(const QString& workspaceId);
    void configureSpace(const QString& workspaceId);

    void onSnapshotChanged();
    void queueTerminalChange(const QString& terminalId);
    void flushTerminalChanges();
    void onScanFinished(const QList<git::WorktreeInfo>& results);
    void scanWorktrees();
    bool isScanDue(const QString& key, bool visible) const;
    void syncAgentWorktrees();
    void refreshAgentWorktrees(const QString& spaceId);
    void publishWorktrees();
    void updateTopBar();
    void updateGitTargets();
    void updateSpaceControls();
    QString primaryWorktree(const QString& terminalId) const;
    QString terminalOfWorktree(const QString& worktree) const;
    QString ownerName(const QString& worktree) const;
    void addWorktree();
    void clearWorktree(const QString& worktree);
    void updatePendingCount();
    void showCounterMenu(model::AgentStatus status);
    void sendReview(const QString& paneId);
    void sendPullRequestToAgent(const belka::protocol::PullRequest& pr);
    void sendPullRequestReview(const belka::protocol::PullRequest& pr);
    void sendPullRequestThread(const belka::protocol::PullRequest& pr, const belka::protocol::PullRequestThread& thread);
    const model::Agent* pullRequestAgent(const belka::protocol::PullRequest& pr);
    QString agentName(const QString& paneId) const;
    QString connectionText() const;
    void updateConnectionLabel();
    void updateServerNotice();

    backend::AgentBackend* m_backend = nullptr;
    bool m_serverStarting = false;
    git::WorktreeScanner* m_scanner = nullptr;
    QTimer* m_scanTimer = nullptr;
    QHash<QString, QList<protocol::AgentWorktree>> m_agentWorktrees;
    QHash<QString, git::WorktreeInfo> m_worktrees;
    QHash<QString, QElapsedTimer> m_scannedAt;
    QSet<QString> m_scanKeys;
    QString m_pendingAgentPane;
    QString m_commentKey;
    QSet<QString> m_pendingTerminals;
    QTimer* m_terminalTimer = nullptr;

    review::ReviewSession* m_review = nullptr;
    review::CommentPopover* m_popover = nullptr;
    review::ReviewSender* m_sender = nullptr;

    ConsoleView* m_console = nullptr;
    ActivityView* m_activity = nullptr;
    BoardView* m_board = nullptr;
    PrsView* m_prs = nullptr;
    IssuesView* m_issues = nullptr;
    GitToolView* m_git = nullptr;
    SettingsView* m_settings = nullptr;
    Tool m_tool = Tool::Console;
    Tool m_toolBeforeSettings = Tool::Console;
    QStackedWidget* m_tools = nullptr;
    TopBar* m_topBar = nullptr;
    ToolRail* m_rail = nullptr;
    QLabel* m_connectionLabel = nullptr;
    QLabel* m_messageLabel = nullptr;
    QLabel* m_agentsLabel = nullptr;
    QTimer* m_messageTimer = nullptr;
    QLabel* m_worktreeLabel = nullptr;
};

}
