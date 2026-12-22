#include "mainwindow.h"

#include "activityview.h"
#include "issuesview.h"
#include "prsview.h"
#include "agentinstructions.h"
#include "closespacedialog.h"
#include "boardview.h"
#include "consoleview.h"
#include "frameless.h"
#include "messagedialog.h"
#include "newspacedialog.h"
#include "icons.h"
#include "settingsview.h"
#include "toolrail.h"
#include "topbar.h"
#include "gittoolview.h"
#include "dialogframe.h"
#include "namedialog.h"
#include "newagentdialog.h"
#include "spaceconfigdialog.h"
#include "serverrestart.h"
#include "theme/theme.h"

#include "app/mcpsetup.h"
#include "backend/belkabackend.h"
#include "protocol/protocol.h"
#include "review/commentpopover.h"
#include "review/prprompt.h"
#include "review/reviewsender.h"
#include "review/reviewsession.h"
#include "review/sendprdialog.h"
#include "review/sendreviewdialog.h"

#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QCursor>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QEvent>
#include <QFileInfo>
#include <QMenu>
#include "app/menustyle.h"
#include <QSet>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

namespace belka::app {

namespace {

constexpr int kScanIntervalMs = 15000;
constexpr int kBackgroundScanMs = 60000;
constexpr int kStatusMessageMs = 8000;
constexpr int kBulletSize = 10;
constexpr int kTerminalBatchMs = 50;

QString hex(const QColor& color)
{
    return color.name(QColor::HexRgb);
}

QString workspaceLabel(const model::Snapshot& snapshot, const QString& workspaceId)
{
    for (const model::Workspace& workspace : snapshot.workspaces) {
        if (workspace.id == workspaceId)
            return workspace.label;
    }
    return workspaceId;
}

QColor counterColor(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working: return theme::statusWorking;
    case model::AgentStatus::Blocked: return theme::statusBlocked;
    case model::AgentStatus::Done: return theme::statusDone;
    default: return theme::statusIdle;
    }
}

QIcon bulletIcon(const QColor& color)
{
    QPixmap pixmap(kBulletSize, kBulletSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(0, 0, kBulletSize, kBulletSize);
    return QIcon(pixmap);
}

QString appStyleSheet()
{
    return QStringLiteral(R"(
        QMainWindow, QWidget#central { background: #26282C; }
        QLabel { color: %1; }
        QLabel[dim="true"] { color: %2; }
        QStatusBar { background: #26282C; color: %2; border: none; }
        QStatusBar QLabel { color: %2; padding: 0 8px; }
        QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
        QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
        QScrollBar::handle { background: #4E5157; border-radius: 4px; min-height: 24px; min-width: 24px; }
        QScrollBar::handle:hover { background: #5F636B; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        QAbstractScrollArea::corner { background: transparent; }
    )")
        .arg(hex(theme::text), hex(theme::textDim));
}

QLabel* makeLabel(const QString& text, bool dim = false)
{
    auto* label = new QLabel(text);
    if (dim)
        label->setProperty("dim", true);
    return label;
}

}

MainWindow::MainWindow(QWidget* parent) : MainWindow(new backend::BelkaBackend, parent)
{
}

MainWindow::MainWindow(backend::AgentBackend* backend, QWidget* parent) : QMainWindow(parent), m_backend(backend)
{
    m_backend->setParent(this);
    setWindowTitle(QStringLiteral("Belka IDE"));
    setWindowIcon(icons::appIcon());
    setWindowFlag(Qt::FramelessWindowHint);
    new FramelessResizer(this);
    resize(1400, 900);
    setFont(theme::uiFont());
    setStyleSheet(appStyleSheet());
    qApp->setStyleSheet(QStringLiteral("QToolTip { background: #2B2D30; color: %1; border: 1px solid #43454A; padding: 4px 8px; }")
                            .arg(hex(theme::text)));

    m_serverStarting = true;
    m_scanner = new git::WorktreeScanner(this);
    m_review = new review::ReviewSession(this);
    m_sender = new review::ReviewSender(this);
    m_sender->setBackend(m_backend);

    auto* central = new QWidget;
    central->setObjectName(QStringLiteral("central"));
    auto* outer = new QVBoxLayout(central);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    m_topBar = new TopBar;
    outer->addWidget(m_topBar);

    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    m_rail = new ToolRail;
    body->addWidget(m_rail);

    m_console = new ConsoleView;
    m_console->setAttachEnabled(qEnvironmentVariableIsEmpty("BELKA_NO_ATTACH"));
    m_console->setBackend(m_backend);
    m_git = new GitToolView;
    m_git->setUnsupported(!m_backend->supportsAgentWorktrees());
    m_tools = new QStackedWidget;
    m_tools->addWidget(m_console);
    m_tools->addWidget(m_git);
    m_activity = new ActivityView;
    m_activity->setBackend(m_backend);
    m_activity->setSnapshot(m_backend->snapshot());
    m_tools->addWidget(m_activity);
    m_board = new BoardView;
    m_board->setBackend(m_backend);
    m_board->setSnapshot(m_backend->snapshot());
    m_tools->addWidget(m_board);
    m_settings = new SettingsView(m_backend, nullptr);
    m_tools->addWidget(m_settings);
    m_prs = new PrsView;
    m_prs->setBackend(m_backend);
    m_prs->setSnapshot(m_backend->snapshot());
    m_tools->addWidget(m_prs);
    m_issues = new IssuesView;
    m_issues->setBackend(m_backend);
    m_issues->setSnapshot(m_backend->snapshot());
    m_tools->addWidget(m_issues);
    body->addWidget(m_tools, 1);
    body->setContentsMargins(0, 0, theme::islandGap, 0);
    outer->addLayout(body, 1);

    setCentralWidget(central);
    buildStatusBar();
    m_popover = new review::CommentPopover(this);

    connectBackend();
    connectReview();
    connectChrome();
    updateTopBar();
    showTool(Tool::Console);

    m_scanTimer = new QTimer(this);
    m_scanTimer->setInterval(kScanIntervalMs);
    connect(m_scanTimer, &QTimer::timeout, this, &MainWindow::scanWorktrees);
    m_scanTimer->start();
    m_backend->start();
}

MainWindow::~MainWindow() = default;

void MainWindow::showTool(Tool tool)
{
    if (tool == Tool::Settings && m_tool != Tool::Settings)
        m_toolBeforeSettings = m_tool;
    const bool gitOpened = tool == Tool::Git && m_tool != Tool::Git;
    m_tool = tool;
    const int index = static_cast<int>(tool);
    m_tools->setCurrentIndex(index);
    m_rail->setCurrent(static_cast<ToolRail::Tool>(index));
    m_activity->setActive(tool == Tool::Activity);
    m_board->setActive(tool == Tool::Board);
    m_prs->setActive(tool == Tool::PullRequests);
    m_issues->setActive(tool == Tool::Issues);
    if (gitOpened) {
        m_scannedAt.clear();
        scanWorktrees();
    }
}

QString MainWindow::connectionText() const
{
    const auto* belka = qobject_cast<const backend::BelkaBackend*>(m_backend);
    if (belka && belka->isRestarting())
        return tr("Reconnecting to belka-server…");
    if (!m_backend->isConnected())
        return m_serverStarting ? tr("Belka server · starting…")
                                : tr("Belka server · disconnected");
    if (!belka)
        return tr("Belka server · connected");
    QString text = belka->serverVersion().isEmpty()
        ? tr("belka-server connected")
        : tr("belka-server %1 connected").arg(belka->serverVersion());
    if (belka->outdated()) {
        const QString running = belka->serverVersion().isEmpty() ? tr("older") : belka->serverVersion();
        text += tr(" <span style='color:#E5A23B'>· server %1 · window %2</span>")
                    .arg(running, QCoreApplication::applicationVersion());
    }
    return text;
}

void MainWindow::updateConnectionLabel()
{
    m_connectionLabel->setText(connectionText());
}

void MainWindow::updateServerNotice()
{
    auto* belka = qobject_cast<backend::BelkaBackend*>(m_backend);
    if (!belka)
        return;
    const ServerNotice notice = serverNotice(belka->isConnected(), belka->isRestarting(), belka->outdated(),
                                             belka->serverVersion(), QCoreApplication::applicationVersion());
    m_topBar->setServerNotice(notice.text, notice.busy);
}

void MainWindow::connectBackend()
{
    connect(m_backend, &backend::AgentBackend::connectedChanged, this, [this](bool) {
        m_serverStarting = false;
        updateConnectionLabel();
        updateServerNotice();
    });
    if (auto* belka = qobject_cast<backend::BelkaBackend*>(m_backend)) {
        connect(belka, &backend::BelkaBackend::serverStateChanged, this, [this] {
            updateConnectionLabel();
            updateServerNotice();
        });
    }
    connect(m_topBar, &TopBar::serverNoticeClicked, this, [this] {
        if (auto* belka = qobject_cast<backend::BelkaBackend*>(m_backend))
            askRestartServer(this, belka);
    });
    connect(m_backend, &backend::AgentBackend::snapshotChanged, this, &MainWindow::onSnapshotChanged);
    m_terminalTimer = new QTimer(this);
    m_terminalTimer->setSingleShot(true);
    m_terminalTimer->setInterval(kTerminalBatchMs);
    connect(m_terminalTimer, &QTimer::timeout, this, &MainWindow::flushTerminalChanges);
    connect(m_backend, &backend::AgentBackend::terminalChanged, this, &MainWindow::queueTerminalChange);
    connect(m_backend, &backend::AgentBackend::agentStatusChanged, this,
            [this](const QString& paneId, model::AgentStatus status) {
                m_console->setAgentStatus(paneId, status);
                updateTopBar();
            });
    connect(m_backend, &backend::AgentBackend::errorOccurred, this, [this](const QString& message) {
        m_serverStarting = false;
        updateConnectionLabel();
        showStatus(m_backend->name() + QStringLiteral(": ") + message, kStatusMessageMs);
    });

    connect(m_backend, &backend::AgentBackend::serverOutdated, this, [this](const QString& detail) {
        showStatus(detail, kStatusMessageMs);
    });

    connect(m_scanner, &git::WorktreeScanner::finished, this, &MainWindow::onScanFinished);

    connect(m_backend, &backend::AgentBackend::agentWorktreesChanged, this,
            [this](const QString& spaceId) { refreshAgentWorktrees(spaceId); });
    connect(m_console, &ConsoleView::currentWorkspaceChanged, this, [this] {
        updateTopBar();
        refreshAgentWorktrees(m_console->currentWorkspaceId());
        scanWorktrees();
        updateGitTargets();
        updateSpaceControls();
    });
    connect(m_console, &ConsoleView::currentAgentChanged, this, [this] { updateTopBar(); });
    connect(m_console, &ConsoleView::currentWorkspaceChanged, this, [this] {
        m_board->selectSpace(m_console->currentWorkspaceId());
        m_activity->selectSpace(m_console->currentWorkspaceId());
        m_prs->selectSpace(m_console->currentWorkspaceId());
        m_issues->selectSpace(m_console->currentWorkspaceId());
    });
    connect(m_issues, &IssuesView::statusMessage, this, [this](const QString& message) {
        showStatus(message);
    });
    connect(m_prs, &PrsView::countChanged, this, [this](int count) {
        m_rail->setBadge(ToolRail::Tool::PullRequests, count, theme::accent());
    });
    connect(m_prs, &PrsView::statusMessage, this, [this](const QString& message) {
        showStatus(message);
    });
    connect(m_prs, &PrsView::sendToAgentRequested, this, &MainWindow::sendPullRequestToAgent);
    connect(m_activity, &ActivityView::attentionChanged, this, [this](bool attention) {
        m_rail->setDot(ToolRail::Tool::Activity, attention, theme::statusDone);
    });
    connect(m_activity, &ActivityView::countChanged, this, [this](int count) {
        m_rail->setBadge(ToolRail::Tool::Activity, count, theme::accent());
    });
    connect(m_activity, &ActivityView::statusMessage, this, [this](const QString& message) {
        showStatus(message);
    });
    connect(m_activity, &ActivityView::agentActivityDone, this, [this](const QString& message) {
        showStatus(message, kStatusMessageMs);
    });
    connect(m_activity, &ActivityView::terminalRequested, this, [this](const QString& paneId) {
        m_console->selectAgent(paneId);
        showTool(Tool::Console);
    });
    connect(m_console, &ConsoleView::mcpPromptRequested, this, [this](const QString& paneId) { sendMcpPrompt(paneId); });
    connect(m_settings, &SettingsView::mcpPromptRequested, this, [this](const QString& paneId) {
        sendMcpPrompt(paneId);
        showTool(Tool::Console);
        m_console->selectAgent(paneId);
    });
    connect(m_activity, &ActivityView::activityPromptRequested, this, [this](const QString& paneId) {
        m_backend->prompt(paneId, agentinstructions::activityPromptText(), [this](bool ok, const QString&, const QString& error) {
            if (!ok)
                showStatus(tr("Failed to send to the agent: %1").arg(error), kStatusMessageMs);
        });
        showTool(Tool::Console);
        m_console->selectAgent(paneId);
    });
    connect(m_activity, &ActivityView::reviewRequested, this, [this](const QString& paneId) {
        updateGitTargets();
        showTool(Tool::Git);
        m_git->showTarget(primaryWorktree(paneId));
    });
    connect(m_board, &BoardView::attentionChanged, this, [this](bool attention) {
        m_rail->setDot(ToolRail::Tool::Board, attention, theme::statusDone);
    });
    connect(m_board, &BoardView::statusMessage, this, [this](const QString& message) {
        showStatus(message);
    });
    connect(m_board, &BoardView::agentNoteDone, this, [this](const QString& message) {
        showStatus(message, kStatusMessageMs);
    });
    connect(m_board, &BoardView::worktreeRequested, this, [this](const QString&) { showTool(Tool::Git); });
    connect(m_board, &BoardView::terminalRequested, this, [this](const QString& paneId) {
        m_console->selectAgent(paneId);
        showTool(Tool::Console);
    });
    connect(m_console, &ConsoleView::reviewRequested, this, [this](const QString& paneId) {
        updateGitTargets();
        showTool(Tool::Git);
        m_git->showTarget(primaryWorktree(paneId));
    });
    connect(m_activity, &ActivityView::agentCountsChanged, m_console, &ConsoleView::setActivityCounts);
    connect(m_console, &ConsoleView::activitiesRequested, this, [this](const QString& paneId) {
        showTool(Tool::Activity);
        m_activity->focusAgent(paneId);
    });
}

void MainWindow::connectReview()
{
    connect(m_git, &GitToolView::commentRequested, this,
            [this](const QString& file, int line, const QString& lineText, const QPoint& globalPos) {
                m_commentKey = m_git->currentPaneId();
                m_popover->open(file, line, lineText, globalPos);
            });
    connect(m_prs, &PrsView::commentRequested, this,
            [this](const QString& reviewKey, const QString& file, int line, const QString& lineText, const QPoint& globalPos) {
                m_commentKey = reviewKey;
                m_popover->open(file, line, lineText, globalPos);
            });
    connect(m_popover, &review::CommentPopover::submitted, this,
            [this](const QString& file, int line, const QString& lineText, const QString& body) {
                m_review->add(m_commentKey, file, line, lineText, body);
            });
    m_prs->setReviewSession(m_review);
    connect(m_prs, &PrsView::sendReviewRequested, this, &MainWindow::sendPullRequestReview);
    connect(m_prs, &PrsView::sendThreadToAgentRequested, this, &MainWindow::sendPullRequestThread);
    connect(m_review, &review::ReviewSession::changed, this, &MainWindow::updatePendingCount);
    connect(m_git, &GitToolView::currentTargetChanged, this, &MainWindow::updatePendingCount);
    connect(m_git, &GitToolView::sendReviewRequested, this, &MainWindow::sendReview);
    connect(m_git, &GitToolView::approveRequested, this, [this](const QString& paneId) {
        showStatus(tr("Review of %1 approved").arg(ownerName(paneId)), kStatusMessageMs);
    });
    connect(m_sender, &review::ReviewSender::finished, this,
            [this](bool, const QString& message) { showStatus(message, kStatusMessageMs); });
    connect(m_git, &GitToolView::addWorktreeRequested, this, &MainWindow::addWorktree);
    connect(m_git, &GitToolView::setWorktreePromptRequested, this, [this](const QString& paneId) {
        m_backend->prompt(paneId, agentinstructions::promptText(), [this](bool ok, const QString&, const QString& error) {
            if (!ok)
                showStatus(tr("Failed to send to the agent: %1").arg(error), kStatusMessageMs);
        });
        showTool(Tool::Console);
        m_console->selectAgent(paneId);
    });
    connect(m_git, &GitToolView::clearWorktreeRequested, this, &MainWindow::clearWorktree);
}

void MainWindow::onSnapshotChanged()
{
    m_console->setSnapshot(m_backend->snapshot());
    m_board->setSnapshot(m_backend->snapshot());
    m_activity->setSnapshot(m_backend->snapshot());
    m_prs->setSnapshot(m_backend->snapshot());
    m_issues->setSnapshot(m_backend->snapshot());
    m_activity->selectSpace(m_console->currentWorkspaceId());
    updateTopBar();
    syncAgentWorktrees();
    scanWorktrees();
    updateSpaceControls();
    if (!m_pendingAgentPane.isEmpty() && m_backend->snapshot().findAgent(m_pendingAgentPane)) {
        m_console->selectAgent(m_pendingAgentPane);
        m_pendingAgentPane.clear();
    }
}

void MainWindow::queueTerminalChange(const QString& terminalId)
{
    m_pendingTerminals.insert(terminalId);
    if (!m_terminalTimer->isActive())
        m_terminalTimer->start();
}

void MainWindow::flushTerminalChanges()
{
    const QSet<QString> panes = std::exchange(m_pendingTerminals, {});
    const model::Snapshot& snapshot = m_backend->snapshot();
    m_console->setAgentsChanged(snapshot, panes);
    m_board->setAgentsChanged(snapshot, panes);
    m_activity->setAgentsChanged(snapshot, panes);
    updateTopBar();
    updateSpaceControls();
}

void MainWindow::syncAgentWorktrees()
{
    if (!m_backend->supportsAgentWorktrees())
        return;
    QSet<QString> spaces;
    for (const model::Workspace& workspace : m_backend->snapshot().workspaces) {
        spaces.insert(workspace.id);
        if (!m_agentWorktrees.contains(workspace.id))
            refreshAgentWorktrees(workspace.id);
    }
    for (auto it = m_agentWorktrees.begin(); it != m_agentWorktrees.end();) {
        if (spaces.contains(it.key()))
            ++it;
        else
            it = m_agentWorktrees.erase(it);
    }
}

void MainWindow::refreshAgentWorktrees(const QString& spaceId)
{
    if (!m_backend->supportsAgentWorktrees())
        return;
    m_backend->listAgentWorktrees(spaceId, [this, spaceId](bool ok, const QList<protocol::AgentWorktree>& worktrees,
                                                           const QString& error) {
        if (!ok) {
            showStatus(tr("Failed to read the worktrees: %1").arg(error), kStatusMessageMs);
            return;
        }
        m_agentWorktrees.insert(spaceId, worktrees);
        scanWorktrees();
    });
}

bool MainWindow::isScanDue(const QString& key, bool visible) const
{
    const auto it = m_scannedAt.constFind(key);
    if (it == m_scannedAt.constEnd() || !it->isValid())
        return true;
    return it->elapsed() >= (visible ? kScanIntervalMs : kBackgroundScanMs);
}

void MainWindow::scanWorktrees()
{
    const QString workspaceId = m_console->currentWorkspaceId();
    QList<git::ScanRequest> requests;
    QSet<QString> keys;
    for (auto it = m_agentWorktrees.constBegin(); it != m_agentWorktrees.constEnd(); ++it) {
        const bool visible = it.key() == workspaceId;
        for (const protocol::AgentWorktree& worktree : it.value()) {
            if (keys.contains(worktree.path))
                continue;
            keys.insert(worktree.path);
            if (isScanDue(worktree.path, visible))
                requests.append({worktree.path, worktree.path, worktree.base});
        }
    }
    const bool keysChanged = keys != m_scanKeys;
    if (m_tool != Tool::Git && !keysChanged)
        return;
    m_scanKeys = std::move(keys);
    for (auto it = m_worktrees.begin(); it != m_worktrees.end();) {
        if (m_scanKeys.contains(it.key())) {
            ++it;
        } else {
            m_scannedAt.remove(it.key());
            it = m_worktrees.erase(it);
        }
    }
    if (requests.isEmpty())
        publishWorktrees();
    else
        m_scanner->scan(requests);
}

void MainWindow::onScanFinished(const QList<git::WorktreeInfo>& results)
{
    for (const git::WorktreeInfo& info : results) {
        m_worktrees.insert(info.paneId, info);
        m_scannedAt[info.paneId].restart();
    }
    publishWorktrees();
}

void MainWindow::publishWorktrees()
{
    QHash<QString, WorktreeState> states;
    for (auto spaceIt = m_agentWorktrees.constBegin(); spaceIt != m_agentWorktrees.constEnd(); ++spaceIt) {
        for (const protocol::AgentWorktree& worktree : spaceIt.value()) {
            const auto info = m_worktrees.constFind(worktree.path);
            if (info == m_worktrees.constEnd() || !info->error.isEmpty())
                continue;
            if (!states.contains(worktree.terminalId))
                states.insert(worktree.terminalId, WorktreeState{worktree.path, info->branch, 0});
            states[worktree.terminalId].changedFiles += info->changedFiles;
        }
    }
    QSet<QString> thisSpace;
    for (const protocol::AgentWorktree& worktree : m_agentWorktrees.value(m_console->currentWorkspaceId()))
        thisSpace.insert(worktree.terminalId);
    QHash<QString, int> counts;
    QHash<QString, QString> branches;
    QHash<QString, QString> paths;
    int agentsWithChanges = 0;
    for (auto it = states.constBegin(); it != states.constEnd(); ++it) {
        counts.insert(it.key(), it.value().changedFiles);
        branches.insert(it.key(), it.value().branch);
        paths.insert(it.key(), it.value().path);
        if (it.value().changedFiles > 0 && thisSpace.contains(it.key()))
            ++agentsWithChanges;
    }
    m_console->setChangeCounts(counts);
    m_console->setBranches(branches);
    m_console->setWorktreePaths(paths);
    m_activity->setWorktrees(states);
    m_rail->setBadge(ToolRail::Tool::Git, agentsWithChanges, theme::accent());
    updateTopBar();
    updateGitTargets();
}

void MainWindow::updateGitTargets()
{
    QList<ReviewTarget> targets;
    for (const protocol::AgentWorktree& worktree : m_agentWorktrees.value(m_console->currentWorkspaceId())) {
        const auto it = m_worktrees.constFind(worktree.path);
        const bool scanned = it != m_worktrees.constEnd();
        QString base = worktree.base;
        if (base.isEmpty() && scanned)
            base = it->baseRef;
        targets.append({worktree.path, agentName(worktree.terminalId), worktree.path, base,
                        scanned ? it->branch : QString(), scanned ? it->changedFiles : 0});
    }
    std::stable_sort(targets.begin(), targets.end(), [](const ReviewTarget& a, const ReviewTarget& b) {
        return (a.changedFiles > 0) > (b.changedFiles > 0);
    });
    m_git->setTargets(targets);
}

void MainWindow::updateSpaceControls()
{
    const QString workspaceId = m_console->currentWorkspaceId();
    const model::Snapshot& snapshot = m_backend->snapshot();
    QList<PromptAgent> agents;
    for (const model::Agent& agent : snapshot.agents) {
        if (agent.workspaceId == workspaceId)
            agents.append({agent.paneId, agent.title, agent.status == model::AgentStatus::Blocked});
    }
    m_git->setPromptAgents(agents);
    QString folder;
    for (const model::Workspace& workspace : snapshot.workspaces) {
        if (workspace.id == workspaceId)
            folder = workspace.cwd;
    }
    m_settings->setSpaceFolder(folder);
}

QString MainWindow::primaryWorktree(const QString& terminalId) const
{
    for (auto it = m_agentWorktrees.constBegin(); it != m_agentWorktrees.constEnd(); ++it) {
        for (const protocol::AgentWorktree& worktree : it.value()) {
            if (worktree.terminalId == terminalId)
                return worktree.path;
        }
    }
    return {};
}

QString MainWindow::terminalOfWorktree(const QString& worktree) const
{
    for (auto it = m_agentWorktrees.constBegin(); it != m_agentWorktrees.constEnd(); ++it) {
        for (const protocol::AgentWorktree& informed : it.value()) {
            if (informed.path == worktree)
                return informed.terminalId;
        }
    }
    return {};
}

QString MainWindow::ownerName(const QString& worktree) const
{
    const QString terminal = terminalOfWorktree(worktree);
    return terminal.isEmpty() ? worktree : agentName(terminal);
}

void MainWindow::addWorktree()
{
    const QString spaceId = m_console->currentWorkspaceId();
    const model::Snapshot snapshot = m_backend->snapshot();
    QList<model::Agent> terminals;
    for (const model::Agent& agent : snapshot.agents) {
        if (agent.workspaceId == spaceId)
            terminals.append(agent);
    }
    if (terminals.isEmpty()) {
        showStatus(tr("This space has no agents"), kStatusMessageMs);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Add worktree"));
    auto* form = new QFormLayout(&dialog);
    auto* agents = new QComboBox;
    for (const model::Agent& agent : std::as_const(terminals))
        agents->addItem(agent.title, agent.paneId);
    auto* folder = new QLineEdit;
    folder->setPlaceholderText(tr("Worktree folder"));
    auto* browse = new QPushButton(tr("Choose…"));
    connect(browse, &QPushButton::clicked, &dialog, [&dialog, folder] {
        const QString dir = QFileDialog::getExistingDirectory(&dialog, tr("Worktree folder"), folder->text());
        if (!dir.isEmpty())
            folder->setText(dir);
    });
    auto* folderRow = new QHBoxLayout;
    folderRow->addWidget(folder, 1);
    folderRow->addWidget(browse);
    form->addRow(tr("Agent"), agents);
    form->addRow(tr("Folder"), folderRow);
    form->addRow(dialogFooter(&dialog, tr("Add")));
    applyDialogFrame(&dialog, DialogSizing::Content);
    if (dialog.exec() != QDialog::Accepted || folder->text().trimmed().isEmpty())
        return;

    m_backend->setAgentWorktree(agents->currentData().toString(), folder->text().trimmed(), QString(),
                                [this, spaceId](bool ok, const QList<protocol::AgentWorktree>&, const QString& error) {
        if (ok) {
            refreshAgentWorktrees(spaceId);
            showStatus(tr("Worktree added"), kStatusMessageMs);
        } else {
            showStatus(tr("Failed to add the worktree: %1").arg(error), kStatusMessageMs);
        }
    });
}

void MainWindow::clearWorktree(const QString& worktree)
{
    const QString terminalId = terminalOfWorktree(worktree);
    if (terminalId.isEmpty())
        return;
    const QString spaceId = m_console->currentWorkspaceId();
    m_backend->clearAgentWorktree(terminalId, worktree, [this, spaceId](bool ok, const QList<protocol::AgentWorktree>&,
                                                                        const QString& error) {
        if (ok) {
            refreshAgentWorktrees(spaceId);
            showStatus(tr("Worktree removed"), kStatusMessageMs);
        } else {
            showStatus(tr("Failed to remove the worktree: %1").arg(error), kStatusMessageMs);
        }
    });
}

void MainWindow::updatePendingCount()
{
    m_git->setPendingCommentCount(m_review->count(m_git->currentPaneId()));
}

void MainWindow::updateTopBar()
{
    const model::Snapshot& snapshot = m_backend->snapshot();
    int working = 0;
    int blocked = 0;
    int done = 0;
    int idle = 0;
    for (const model::Agent& agent : snapshot.agents) {
        switch (agent.status) {
        case model::AgentStatus::Working: ++working; break;
        case model::AgentStatus::Blocked: ++blocked; break;
        case model::AgentStatus::Done: ++done; break;
        default: ++idle; break;
        }
    }
    m_topBar->setCounts(working, blocked, done);
    m_rail->setBadge(ToolRail::Tool::Console, blocked, theme::statusBlocked);
    m_agentsLabel->setText(tr("%1 working · %2 blocked · %3 done · %4 idle")
                               .arg(working).arg(blocked).arg(done).arg(idle));

    QString spaceText = tr("no space");
    for (const model::Workspace& workspace : snapshot.workspaces) {
        if (workspace.id == m_console->currentWorkspaceId())
            spaceText = workspace.label;
    }
    m_topBar->setSpaceName(spaceText);

    const auto it = m_worktrees.constFind(primaryWorktree(m_console->currentPaneId()));
    const bool known = it != m_worktrees.constEnd() && it->error.isEmpty();
    m_topBar->setBranch(known ? it->branch : QString());
    m_worktreeLabel->setText(known ? it->worktree : tr("no worktree"));
}

void MainWindow::showCounterMenu(model::AgentStatus status)
{
    struct Entry {
        QString workspaceId;
        QString space;
        QString paneId;
        QString title;
    };
    const model::Snapshot& snapshot = m_backend->snapshot();
    QList<Entry> entries;
    for (const model::Agent& agent : snapshot.agents) {
        if (agent.status == status)
            entries.append({agent.workspaceId, workspaceLabel(snapshot, agent.workspaceId), agent.paneId, agent.title});
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (a.space != b.space)
            return a.space < b.space;
        return a.title < b.title;
    });

    QMenu menu(this);
    applyMenuStyle(&menu);
    if (entries.isEmpty()) {
        menu.addAction(tr("No agent"))->setEnabled(false);
    }
    const QIcon bullet = bulletIcon(counterColor(status));
    for (const Entry& entry : entries) {
        QAction* action = menu.addAction(bullet, entry.space + QStringLiteral(" · ") + entry.title);
        const QString workspaceId = entry.workspaceId;
        const QString paneId = entry.paneId;
        connect(action, &QAction::triggered, this, [this, workspaceId, paneId] {
            showTool(Tool::Console);
            m_console->selectWorkspace(workspaceId);
            m_console->selectAgent(paneId);
        });
    }
    menu.exec(QCursor::pos());
}

void MainWindow::sendReview(const QString& paneId)
{
    if (m_review->count(paneId) == 0)
        return;
    const QString worktree = m_worktrees.value(paneId).worktree;
    QList<review::AgentChoice> choices;
    const QString workspaceId = m_console->currentWorkspaceId();
    for (const model::Agent& agent : m_backend->snapshot().agents) {
        if (agent.workspaceId == workspaceId)
            choices.append({agent.paneId, agent.title, agent.cwd, agent.status == model::AgentStatus::Blocked});
    }
    review::SendReviewDialog dialog(*m_review, paneId, choices, worktree, this);
    applyDialogFrame(&dialog, DialogSizing::Resizable, QStringLiteral("send-review"));
    if (dialog.exec() != QDialog::Accepted || !dialog.canSend())
        return;

    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(m_sender, &review::ReviewSender::finished, this, [this, paneId, connection](bool ok, const QString&) {
        disconnect(*connection);
        if (ok)
            m_review->clear(paneId);
    });

    if (dialog.destination() == review::SendReviewDialog::Destination::Agent) {
        const QString agentPane = dialog.selectedAgentPaneId();
        m_sender->sendToAgent(agentPane, dialog.agentPromptText(), worktree);
        showTool(Tool::Console);
        m_console->selectAgent(agentPane);
    } else {
        m_sender->sendToPullRequest(dialog.pullRequestNumber(), m_review->pullRequestComments(paneId), worktree);
    }
}

void MainWindow::sendPullRequestToAgent(const protocol::PullRequest& pr)
{
    const model::Agent* agent = m_backend->snapshot().findAgent(pr.terminalId);
    if (!agent) {
        showStatus(tr("The agent of this PR is no longer open"), kStatusMessageMs);
        return;
    }
    review::SendPrDialog dialog(pr, agent->title, this);
    applyDialogFrame(&dialog, DialogSizing::Resizable, QStringLiteral("send-pr"));
    if (dialog.exec() != QDialog::Accepted || dialog.prompt().isEmpty())
        return;
    const QString paneId = agent->paneId;
    m_sender->sendToAgent(paneId, dialog.prompt(), agent->cwd);
    m_backend->markPullRequestSeen(pr.id, [](bool, const protocol::PullRequest&, const QString&) {});
    showTool(Tool::Console);
    m_console->selectAgent(paneId);
}

const model::Agent* MainWindow::pullRequestAgent(const protocol::PullRequest& pr)
{
    const model::Agent* agent = m_backend->snapshot().findAgent(pr.terminalId);
    if (!agent)
        showStatus(tr("The agent of this PR is no longer open"), kStatusMessageMs);
    return agent;
}

void MainWindow::sendPullRequestReview(const protocol::PullRequest& pr)
{
    const QString key = review::pullRequestReviewKey(pr.id);
    if (m_review->count(key) == 0)
        return;
    const model::Agent* agent = pullRequestAgent(pr);
    if (!agent)
        return;
    const QString paneId = agent->paneId;
    const QString cwd = agent->cwd;
    review::SendPrDialog dialog(review::pullRequestReviewPrompt(pr, cwd, m_review->agentPrompt(key)), agent->title, this);
    applyDialogFrame(&dialog, DialogSizing::Resizable, QStringLiteral("send-pr-review"));
    if (dialog.exec() != QDialog::Accepted || dialog.prompt().isEmpty())
        return;

    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(m_sender, &review::ReviewSender::finished, this, [this, key, connection](bool ok, const QString&) {
        disconnect(*connection);
        if (ok)
            m_review->clear(key);
    });
    m_sender->sendToAgent(paneId, dialog.prompt(), cwd);
    showTool(Tool::Console);
    m_console->selectAgent(paneId);
}

void MainWindow::sendPullRequestThread(const protocol::PullRequest& pr, const protocol::PullRequestThread& thread)
{
    const model::Agent* agent = pullRequestAgent(pr);
    if (!agent)
        return;
    const QString paneId = agent->paneId;
    const QString cwd = agent->cwd;
    review::SendPrDialog dialog(review::pullRequestThreadPrompt(pr, thread), agent->title, this);
    applyDialogFrame(&dialog, DialogSizing::Resizable, QStringLiteral("send-pr-thread"));
    if (dialog.exec() != QDialog::Accepted || dialog.prompt().isEmpty())
        return;
    m_sender->sendToAgent(paneId, dialog.prompt(), cwd);
    showTool(Tool::Console);
    m_console->selectAgent(paneId);
}

QString MainWindow::agentName(const QString& paneId) const
{
    const model::Agent* agent = m_backend->snapshot().findAgent(paneId);
    return agent ? agent->title : paneId;
}

void MainWindow::connectChrome()
{
    connect(m_rail, &ToolRail::toolSelected, this, [this](ToolRail::Tool tool) { showTool(static_cast<Tool>(tool)); });
    connect(m_topBar, &TopBar::aboutRequested, this, &MainWindow::showAbout);
    connect(m_topBar, &TopBar::spaceMenuRequested, this, &MainWindow::showSpaceMenu);
    connect(m_topBar, &TopBar::counterClicked, this, [this](int status) {
        static const model::AgentStatus statuses[] = {model::AgentStatus::Working, model::AgentStatus::Blocked,
                                                       model::AgentStatus::Done};
        if (status >= 0 && status < 3)
            showCounterMenu(statuses[status]);
    });
    connect(m_topBar, &TopBar::minimizeRequested, this, &QWidget::showMinimized);
    connect(m_topBar, &TopBar::maximizeToggled, this, [this] { isMaximized() ? showNormal() : showMaximized(); });
    connect(m_topBar, &TopBar::closeRequested, this, &QWidget::close);
    connect(m_settings, &SettingsView::backRequested, this, [this] { showTool(m_toolBeforeSettings); });
    connect(m_git, &GitToolView::backToConsoleRequested, this, [this](const QString& worktree) {
        showTool(Tool::Console);
        const QString terminal = terminalOfWorktree(worktree);
        if (!terminal.isEmpty())
            m_console->selectAgent(terminal);
    });
    connect(m_console, &ConsoleView::newSpaceRequested, this, &MainWindow::createSpace);
    connect(m_console, &ConsoleView::newAgentRequested, this, &MainWindow::createAgent);
    connect(m_console, &ConsoleView::renameSpaceRequested, this, &MainWindow::renameSpace);
    connect(m_console, &ConsoleView::closeSpaceRequested, this, &MainWindow::closeSpace);
    connect(m_console, &ConsoleView::renameAgentRequested, this, &MainWindow::renameAgent);
    connect(m_console, &ConsoleView::configureSpaceRequested, this, &MainWindow::configureSpace);
}

void MainWindow::renameSpace(const QString& workspaceId)
{
    QString current;
    for (const model::Workspace& workspace : m_backend->snapshot().workspaces) {
        if (workspace.id == workspaceId) {
            current = workspace.label;
            break;
        }
    }
    QString name;
    if (!askName(this, tr("Rename space"), current, name) || name.isEmpty() || name == current)
        return;
    m_backend->renameSpace(workspaceId, name, [this](bool ok, const QString&, const QString& error) {
        showStatus(ok ? tr("Space renamed")
                                    : tr("Failed to rename: %1").arg(error),
                                 kStatusMessageMs);
    });
}

void MainWindow::closeSpace(const QString& workspaceId)
{
    const model::Snapshot& snapshot = m_backend->snapshot();
    QString name = workspaceId;
    for (const model::Workspace& workspace : snapshot.workspaces) {
        if (workspace.id == workspaceId) {
            name = workspace.label;
            break;
        }
    }
    QList<model::Agent> terminals;
    for (const model::Agent& agent : snapshot.agents) {
        if (agent.workspaceId == workspaceId)
            terminals.append(agent);
    }
    m_backend->listNotes(workspaceId, [this, workspaceId, name, terminals](bool ok, const QList<protocol::Note>& notes,
                                                                          const QString&) {
        const int noteCount = ok ? notes.size() : 0;
        QTimer::singleShot(0, this, [this, workspaceId, name, terminals, noteCount] {
            CloseSpaceDialog dialog(name, terminals, noteCount, this);
            if (dialog.exec() != QDialog::Accepted)
                return;
            m_backend->closeSpace(workspaceId, [this, name](bool closed, const QString&, const QString& error) {
                showStatus(closed ? tr("Space %1 closed").arg(name)
                                                : tr("Failed to close the space: %1").arg(error),
                                         kStatusMessageMs);
            });
        });
    });
}

void MainWindow::renameAgent(const QString& paneId)
{
    const model::Agent* agent = m_backend->snapshot().findAgent(paneId);
    const QString current = agent ? agent->title : QString();
    QString name;
    if (!askName(this, tr("Rename agent"), current, name) || name.isEmpty() || name == current)
        return;
    m_backend->renameTerminal(paneId, name, [this](bool ok, const QString&, const QString& error) {
        showStatus(ok ? tr("Agent renamed")
                                    : tr("Failed to rename: %1").arg(error),
                                 kStatusMessageMs);
    });
}

void MainWindow::createSpace()
{
    NewSpaceDialog dialog(QDir::homePath(), this);
    if (dialog.exec() != QDialog::Accepted || dialog.spaceName().isEmpty())
        return;

    m_backend->createSpace(dialog.spaceName(), dialog.folder(),
                           [this](bool ok, const QString& id, const QString& error) {
        if (ok)
            m_console->selectWorkspace(id);
        showStatus(ok ? tr("Space created")
                      : tr("Failed to create the space: %1").arg(error),
                   kStatusMessageMs);
    });
}

void MainWindow::createAgent(const QString& workspaceId)
{
    const model::Snapshot snapshot = m_backend->snapshot();
    NewAgentDialog dialog(newagent::defaultFolder(snapshot, workspaceId), this, m_backend->supportsPlainTerminals());
    if (dialog.exec() != QDialog::Accepted || dialog.folder().isEmpty())
        return;
    const bool plainTerminal = dialog.agentKind().isEmpty();
    if (dialog.agentName().isEmpty() && !plainTerminal)
        return;

    const QString name = dialog.agentName();
    const QString label = name.isEmpty() ? tr("terminal") : name;
    showStatus(tr("Creating %1…").arg(label));
    m_backend->createTerminal(workspaceId, name, dialog.folder(), dialog.agentKind(),
                              [this, label](bool ok, const QString& paneId, const QString& error) {
                                  if (ok) {
                                      m_pendingAgentPane = paneId;
                                      showStatus(tr("%1 created").arg(label), kStatusMessageMs);
                                  } else if (paneId.isEmpty()) {
                                      showStatus(tr("Failed to create %1: %2").arg(label, error),
                                                               kStatusMessageMs);
                                  } else {
                                      showStatus(error, kStatusMessageMs);
                                  }
                              });
}

void MainWindow::configureSpace(const QString& workspaceId)
{
    const model::Snapshot& snapshot = m_backend->snapshot();
    const model::Workspace* workspace = nullptr;
    for (const model::Workspace& candidate : snapshot.workspaces) {
        if (candidate.id == workspaceId)
            workspace = &candidate;
    }
    if (!workspace)
        return;
    const QString cwd = workspace->cwd;
    SpaceConfigDialog dialog(cwd, workspace->worktreePatterns, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString folder = dialog.folder() == QDir::cleanPath(cwd) ? QString() : dialog.folder();
    m_backend->configureSpace(workspaceId, dialog.patterns(), folder,
                              [this](bool ok, const QString&, const QString& error) {
        showStatus(ok ? tr("Space settings saved")
                                    : tr("Failed to save the space settings: %1").arg(error),
                                 kStatusMessageMs);
    });
}

void MainWindow::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::WindowStateChange && m_topBar)
        m_topBar->setMaximized(isMaximized());
    QMainWindow::changeEvent(event);
}

void MainWindow::showSpaceMenu(const QPoint& globalPos)
{
    QMenu menu(this);
    applyMenuStyle(&menu);
    const QString current = m_console->currentWorkspaceId();
    for (const model::Workspace& workspace : m_backend->snapshot().workspaces) {
        QAction* action = menu.addAction(workspace.label);
        action->setCheckable(true);
        action->setChecked(workspace.id == current);
        const QString id = workspace.id;
        connect(action, &QAction::triggered, this, [this, id] {
            showTool(Tool::Console);
            m_console->selectWorkspace(id);
        });
    }
    if (menu.isEmpty())
        menu.addAction(tr("No space"))->setEnabled(false);
    menu.exec(globalPos);
}

void MainWindow::sendMcpPrompt(const QString& paneId)
{
    if (mcp::installNeeded()) {
        showStatus(tr("Install Belka with install.sh to connect the MCP"), kStatusMessageMs);
        return;
    }
    const model::Agent* agent = m_backend->snapshot().findAgent(paneId);
    const QString prompt = mcp::agentSetupPromptText(mcp::launcher(), agent ? agent->agent : QString());
    m_backend->prompt(paneId, prompt, [this](bool ok, const QString&, const QString& error) {
        if (!ok)
            showStatus(tr("Failed to send to the agent: %1").arg(error), kStatusMessageMs);
    });
}

void MainWindow::showAbout()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("About Belka IDE"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(32, 28, 32, 24);
    layout->setSpacing(10);
    auto* logo = new QLabel;
    logo->setPixmap(icons::logoOrbita(168));
    logo->setAlignment(Qt::AlignCenter);
    layout->addWidget(logo);
    auto* name = new QLabel(tr("<b style='font-size:16px'>Belka IDE</b><br><span style='color:#7F8691'>Version %1</span>")
                                .arg(QCoreApplication::applicationVersion()));
    name->setAlignment(Qt::AlignCenter);
    layout->addWidget(name);
    auto* text = makeLabel(tr("An environment to follow, coordinate and review coding agents.\nMIT license."), true);
    text->setAlignment(Qt::AlignCenter);
    layout->addWidget(text);
    applyDialogFrame(&dialog, DialogSizing::Content);
    dialog.exec();
}

void MainWindow::buildStatusBar()
{
    m_connectionLabel = new QLabel;
    m_connectionLabel->setTextFormat(Qt::RichText);
    m_connectionLabel->setText(connectionText());
    m_messageLabel = new QLabel;
    m_messageLabel->setObjectName(QStringLiteral("statusMessage"));
    m_agentsLabel = new QLabel;
    m_worktreeLabel = new QLabel(tr("no worktree"));
    m_messageTimer = new QTimer(this);
    m_messageTimer->setSingleShot(true);
    connect(m_messageTimer, &QTimer::timeout, this, [this] { m_messageLabel->clear(); });
    statusBar()->addWidget(m_connectionLabel);
    statusBar()->addWidget(m_messageLabel);
    statusBar()->addWidget(m_agentsLabel);
    statusBar()->addPermanentWidget(m_worktreeLabel);
}

void MainWindow::showStatus(const QString& message, int timeoutMs)
{
    m_messageTimer->stop();
    m_messageLabel->setText(message);
    if (timeoutMs > 0)
        m_messageTimer->start(timeoutMs);
}

}
