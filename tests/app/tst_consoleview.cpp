#include "consoleview.h"

#include "backend/agentbackend.h"
#include "model/modeltypes.h"
#include "island.h"
#include "terminal/terminalwidget.h"
#include "theme/theme.h"

#include <QApplication>
#include <QCoreApplication>
#include <QImage>
#include <QMouseEvent>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QSignalSpy>
#include <QSplitter>
#include <QStackedWidget>
#include <QMenu>
#include <QPair>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

namespace model = belka::model;
namespace terminal = belka::terminal;
using belka::app::ConsoleView;
namespace theme = belka::theme;

namespace {

constexpr int kIdRole = Qt::UserRole;
constexpr int kRestRole = Qt::UserRole + 2;
constexpr int kChangesRole = Qt::UserRole + 3;
constexpr int kStatusRole = Qt::UserRole + 4;
constexpr int kPlainRole = Qt::UserRole + 9;
constexpr int kDeadRole = Qt::UserRole + 10;

model::Workspace makeWorkspace(const QString& id, const QString& label, int number, bool focused,
                               model::AgentStatus status)
{
    model::Workspace ws;
    ws.id = id;
    ws.label = label;
    ws.number = number;
    ws.focused = focused;
    ws.status = status;
    return ws;
}

model::Agent makeAgent(const QString& pane, const QString& ws, const QString& title, model::AgentStatus status)
{
    model::Agent agent;
    agent.paneId = pane;
    agent.workspaceId = ws;
    agent.tabId = ws + QStringLiteral(":t1");
    agent.agent = QStringLiteral("claude");
    agent.title = title;
    agent.cwd = QStringLiteral("/work/") + ws;
    agent.status = status;
    return agent;
}

model::Snapshot makeSnapshot(bool withBeta = true)
{
    model::Snapshot snapshot;
    snapshot.workspaces = {
        makeWorkspace(QStringLiteral("w1"), QStringLiteral("demo-app"), 1, true, model::AgentStatus::Working),
        makeWorkspace(QStringLiteral("w2"), QStringLiteral("docs-site"), 2, false, model::AgentStatus::Blocked),
    };
    snapshot.agents = {
        makeAgent(QStringLiteral("w1:p1"), QStringLiteral("w1"), QStringLiteral("alpha"),
                  model::AgentStatus::Working),
    };
    if (withBeta) {
        snapshot.agents.append(makeAgent(QStringLiteral("w1:p2"), QStringLiteral("w1"), QStringLiteral("beta"),
                                         model::AgentStatus::Done));
    }
    snapshot.agents.append(makeAgent(QStringLiteral("w2:p1"), QStringLiteral("w2"), QStringLiteral("delta"),
                                     model::AgentStatus::Blocked));
    return snapshot;
}

QLabel* findLabel(QWidget* root, const QString& prefix)
{
    for (QLabel* label : root->findChildren<QLabel*>()) {
        if (label->text().startsWith(prefix))
            return label;
    }
    return nullptr;
}

QTreeWidget* consoleTree(ConsoleView& view)
{
    return view.findChild<QTreeWidget*>(QStringLiteral("consoleTree"));
}

QTreeWidgetItem* itemWithId(QTreeWidget* tree, const QString& id)
{
    QTreeWidgetItemIterator it(tree);
    while (*it) {
        if ((*it)->data(0, kIdRole).toString() == id)
            return *it;
        ++it;
    }
    return nullptr;
}

model::Snapshot makeSnapshotWithIdleSpace()
{
    model::Snapshot snapshot = makeSnapshot();
    snapshot.workspaces.append(makeWorkspace(QStringLiteral("w3"), QStringLiteral("idle-space"), 3, false,
                                             model::AgentStatus::Idle));
    return snapshot;
}

class FakeBackend : public belka::backend::AgentBackend {
public:
    explicit FakeBackend(QObject* parent = nullptr) : AgentBackend(parent) {}

    QString name() const override { return QStringLiteral("fake"); }
    void start() override {}
    bool isConnected() const override { return true; }
    const model::Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }
    void createSpace(const QString&, const QString&, belka::backend::Done) override {}
    void renameSpace(const QString&, const QString&, belka::backend::Done) override {}
    void createTerminal(const QString&, const QString&, const QString&, const QString&,
                        belka::backend::Done) override {}
    void renameTerminal(const QString&, const QString&, belka::backend::Done) override {}
    void prompt(const QString&, const QString&, belka::backend::Done) override {}
    bool supportsPlainTerminals() const override { return true; }
    void restartTerminal(const QString& paneId, bool resume, belka::backend::Done done) override
    {
        restarts.append({paneId, resume});
        done(true, paneId, {});
    }
    void closeTerminal(const QString& paneId, belka::backend::Done done) override
    {
        closes.append(paneId);
        done(true, paneId, {});
    }
    bool supportsSpaceClose() const override { return spaceClose; }
    void closeSpace(const QString& workspaceId, belka::backend::Done done) override
    {
        closedSpaces.append(workspaceId);
        done(true, workspaceId, {});
    }

    bool supportsNotes() const override { return notesSupported; }
    bool supportsActivities() const override { return activitySupport; }
    bool activitySupport = false;

    void setTerminalPermissions(const QString& paneId, bool canWriteGeneral, belka::backend::Done done) override
    {
        permissions.append({paneId, canWriteGeneral});
        done(true, paneId, {});
    }

    bool supportsAgentManager() const override { return managerSupported; }
    void setTerminalManager(const QString& paneId, bool manager, belka::backend::Done done) override
    {
        managers.append({paneId, manager});
        done(true, paneId, {});
    }
    bool managerSupported = true;

    QList<QPair<QString, bool>> restarts;
    QList<QPair<QString, bool>> permissions;
    QList<QPair<QString, bool>> managers;
    QStringList closes;
    QStringList closedSpaces;
    bool spaceClose = true;
    bool notesSupported = true;

private:
    model::Snapshot m_snapshot;
};

model::Snapshot makePlainSnapshot()
{
    model::Snapshot snapshot;
    snapshot.workspaces = {
        makeWorkspace(QStringLiteral("w1"), QStringLiteral("demo-app"), 1, true, model::AgentStatus::Idle),
        makeWorkspace(QStringLiteral("w3"), QStringLiteral("empty-space"), 2, false, model::AgentStatus::Idle),
    };
    model::Agent shell = makeAgent(QStringLiteral("w1:p1"), QStringLiteral("w1"), QStringLiteral("sh"),
                                   model::AgentStatus::Unknown);
    shell.agent.clear();
    model::Agent parked = makeAgent(QStringLiteral("w1:p2"), QStringLiteral("w1"), QStringLiteral("old"),
                                    model::AgentStatus::Unknown);
    parked.alive = false;
    parked.agentSession = QStringLiteral("sess-1");
    snapshot.agents = {shell, parked};
    return snapshot;
}

}

class TestConsoleView : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase();
    void init();
    void initialSelection();
    void selectWorkspaceSwitchesTabsAndBanner();
    void selectAgentAcrossWorkspaces();
    void mcpSetupBarFollowsAgent();
    void mcpSetupLaterHidesForSpace();
    void reviewBarAndButton();
    void activityButtonShowsCountAndEmitsPane();
    void activityButtonNeedsBackendSupport();
    void activityLineWithoutChanges();
    void activityButtonSnapshot111();
    void blockedBannerFollowsStatus();
    void folderTrustBannerReplacesPermissionLine();
    void folderTrustDoubleClickSendsOneEnter();
    void shellBannerFollowsSelection();
    void shellSnapshot();
    void snapshotWithoutCurrentPane();
void emptyStateFollowsTerminalsInSnapshot();
void closedTerminalSelectsNextOrEmpty();
    void sidebarCollapseEmitsOnlyOnChange();
    void collapsedSidebarHidesSpaceList();
    void treeNestsAgentsUnderSpaces();
    void spacesWithoutAgentsAreTopLevel();
    void createdSpaceIsSelectedWhenItAppears();
    void spacesAreSortedAlphabetically();
    void emptySpaceOffersCreateAgentRow();
    void idleSpaceLooksLikeOtherSpaces();
    void sharedCwdChangesShowOnSpace();
    void differentCwdChangesShowOnAgent();
    void agentRightTextFollowsStatus();
    void spaceDotShowsMostUrgentStatus();
    void clickAgentEmitsCurrentAgentChanged();
    void clickAgentFocusesItsTerminal();
    void clickChevronCollapsesSpace();
    void selectedSpaceCollapsesAndStaysCollapsed();
    void f2AndMenuRequestRename();
    void doubleClickTabRequestsRename();
    void expandedStateIsRestored();
    void blockedSpaceExpandsItself();
    void sidebarStateIsRestored();
    void shortcutTogglesSidebar();
    void sidebarSnapshots();
    void treeSnapshot();
    void treePolishSnapshot();
    void columnsSplitSidebarFromMain();
    void columnsAreIslands();
    void tabScrollSurvivesStatusChange();
    void recreatedTabsKeepCurrentVisible();
    void collapseKeepsSidebarWidth();
    void sidebarWidthIsRestored();
    void splitterSnapshot();
    void headerHasNoCollapseButton();
    void headerSeparatorIsThin();
    void spaceBarHasNewSpaceOnly();
    void newSpaceButtonRequestsSpace();
    void noSpacesShowsCreateButton();
    void plusTerminalTracksSpace();
    void emptyStatesSnapshot70();
    void noTabSelectedWithoutTerminal();
    void noSpacesHidesShellTab();
    void fontSizeChangeKeepsConsoleUsable();
    void consoleSnapshot28();
    void plainBackendHidesShellTab();
    void plainTerminalsAppearInTree();
    void emptySpaceOffersNewTerminal();
    void deadTerminalOffersReopenAndResume();
    void reopenCallsBackend();
    void closeTerminalMenuOnlyWithPlainBackend();
    void tabCloseButtonAsksBeforeClosing();
    void closeIconRequestsCloseKeepingSelection();
    void closeSpaceMenuRequestsClose();
    void closeSpaceNeedsBackendSupport();
    void generalPermissionMenuTogglesBackend();
    void generalPermissionNeedsBackendSupport();
    void managerMenuTogglesBackend();
    void managerMenuNeedsBackendSupport();
    void closingCurrentSpaceSelectsNeighbor();
    void closeSpaceSnapshot();
    void consoleTerminalsSnapshot();
    void agentsChangedKeepsTreeAndTabs();
    void fontSizeScalesTabsAndToggles();
    void fontSizeGrowsTreeAndTabs();
    void screenshotsFontSizes();
};

void TestConsoleView::initTestCase()
{
    QVERIFY(m_settingsDir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
}

void TestConsoleView::init()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.remove(QStringLiteral("console/sidebarCollapsed"));
    settings.remove(QStringLiteral("console/expanded"));
    settings.remove(QStringLiteral("console/sidebarWidth"));
    settings.remove(QStringLiteral("mcpSetup/hiddenSpaces"));
}

void TestConsoleView::agentsChangedKeepsTreeAndTabs()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QTreeWidget* tree = consoleTree(view);
    QVERIFY(tree);
    QTreeWidgetItem* alphaItem = itemWithId(tree, QStringLiteral("w1:p1"));
    QVERIFY(alphaItem);
    auto* tabs = view.findChild<QTabBar*>();
    QVERIFY(tabs);

    model::Snapshot changed = makeSnapshot();
    for (int i = 0; i < 50; ++i) {
        changed.agents[0].status = i % 2 ? model::AgentStatus::Idle : model::AgentStatus::Working;
        view.setAgentsChanged(changed, {QStringLiteral("w1:p1")});
    }
    QCOMPARE(itemWithId(tree, QStringLiteral("w1:p1")), alphaItem);
    QCOMPARE(tabs->count(), 4);
    QCOMPARE(tabs->tabText(0), QStringLiteral("alpha"));
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));

    changed.agents.append(makeAgent(QStringLiteral("w1:p3"), QStringLiteral("w1"), QStringLiteral("gamma"),
                                    model::AgentStatus::Working));
    view.setAgentsChanged(changed, {QStringLiteral("w1:p3")});
    QVERIFY(itemWithId(tree, QStringLiteral("w1:p3")));
    QCOMPARE(tabs->count(), 5);
}

void TestConsoleView::initialSelection()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("w1"));
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));

    auto* tabs = view.findChild<QTabBar*>();
    QVERIFY(tabs);
    QCOMPARE(tabs->count(), 4);
    QCOMPARE(tabs->tabText(0), QStringLiteral("alpha"));
    QCOMPARE(tabs->tabText(1), QStringLiteral("beta"));
    QCOMPARE(tabs->tabText(2), QStringLiteral("Local shell"));
    QCOMPARE(tabs->tabText(3), QStringLiteral("+ Terminal"));
    QVERIFY(tabs->isTabEnabled(3));

    QSignalSpy newAgentSpy(&view, &ConsoleView::newAgentRequested);
    QSignalSpy agentSpy(&view, &ConsoleView::currentAgentChanged);
    emit tabs->tabBarClicked(3);
    QCOMPARE(newAgentSpy.count(), 1);
    QCOMPARE(newAgentSpy.first().first().toString(), QStringLiteral("w1"));
    QCOMPARE(agentSpy.count(), 0);
}

void TestConsoleView::selectWorkspaceSwitchesTabsAndBanner()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    auto* tabs = view.findChild<QTabBar*>();

    QSignalSpy workspaceSpy(&view, &ConsoleView::currentWorkspaceChanged);
    view.selectWorkspace(QStringLiteral("w2"));

    QCOMPARE(workspaceSpy.count(), 1);
    QCOMPARE(workspaceSpy.first().first().toString(), QStringLiteral("w2"));
    QCOMPARE(tabs->count(), 3);
    QCOMPARE(tabs->tabText(0), QStringLiteral("delta"));
    QCOMPARE(tabs->tabText(1), QStringLiteral("Local shell"));
    QCOMPARE(tabs->tabText(2), QStringLiteral("+ Terminal"));
    QCOMPARE(view.currentPaneId(), QStringLiteral("w2:p1"));

    QLabel* banner = findLabel(&view, QStringLiteral("Agent waiting for permission"));
    QVERIFY(banner);
    QVERIFY(banner->isVisibleTo(&view));
}

void TestConsoleView::shellBannerFollowsSelection()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QLabel* banner = findLabel(&view, QStringLiteral("Local shell:"));
    QVERIFY(banner);
    QVERIFY(!banner->isVisibleTo(&view));

    view.selectAgent(QString());
    QVERIFY(banner->isVisibleTo(&view));

    view.selectAgent(QStringLiteral("w1:p2"));
    QVERIFY(!banner->isVisibleTo(&view));

    view.selectAgent(QString());
    QVERIFY(banner->isVisibleTo(&view));

    auto* close = view.findChild<QToolButton*>(QStringLiteral("shellBannerClose"));
    QVERIFY(close);
    QTest::mouseClick(close, Qt::LeftButton);
    QVERIFY(!banner->isVisibleTo(&view));

    view.selectAgent(QStringLiteral("w1:p2"));
    view.selectAgent(QString());
    QVERIFY(!banner->isVisibleTo(&view));
}

void TestConsoleView::shellSnapshot()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG do Shell local");

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.selectAgent(QString());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("45-term-local.png"))));
}

void TestConsoleView::selectAgentAcrossWorkspaces()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.selectWorkspace(QStringLiteral("w2"));

    QSignalSpy agentSpy(&view, &ConsoleView::currentAgentChanged);
    view.selectAgent(QStringLiteral("w1:p2"));

    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("w1"));
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p2"));
    QCOMPARE(agentSpy.count(), 1);
    QCOMPARE(agentSpy.first().first().toString(), QStringLiteral("w1:p2"));
}

void TestConsoleView::reviewBarAndButton()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setChangeCounts({{QStringLiteral("w1:p2"), 3}});
    view.selectAgent(QStringLiteral("w1:p2"));

    QLabel* label = findLabel(&view, QStringLiteral("3 changed file(s)"));
    QVERIFY(label);
    QVERIFY(label->isVisibleTo(&view));

    auto* button = view.findChild<QPushButton*>(QStringLiteral("reviewButton"));
    QVERIFY(button);
    QSignalSpy reviewSpy(&view, &ConsoleView::reviewRequested);
    QTest::mouseClick(button, Qt::LeftButton);

    QCOMPARE(reviewSpy.count(), 1);
    QCOMPARE(reviewSpy.first().first().toString(), QStringLiteral("w1:p2"));
}

void TestConsoleView::activityButtonShowsCountAndEmitsPane()
{
    FakeBackend backend;
    backend.activitySupport = true;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setChangeCounts({{QStringLiteral("w1:p2"), 3}});
    view.setActivityCounts({{QStringLiteral("w1:p2"), 2}});
    view.selectAgent(QStringLiteral("w1:p2"));

    auto* activity = view.findChild<QPushButton*>(QStringLiteral("activityButton"));
    QVERIFY(activity);
    QVERIFY(activity->isVisibleTo(&view));
    QCOMPARE(activity->text(), QStringLiteral("View activities (2)"));
    QVERIFY(view.findChild<QPushButton*>(QStringLiteral("reviewButton"))->isVisibleTo(&view));

    QSignalSpy activitySpy(&view, &ConsoleView::activitiesRequested);
    QTest::mouseClick(activity, Qt::LeftButton);
    QCOMPARE(activitySpy.count(), 1);
    QCOMPARE(activitySpy.first().first().toString(), QStringLiteral("w1:p2"));

    view.setActivityCounts({{QStringLiteral("w1:p2"), 0}});
    QCOMPARE(activity->text(), QStringLiteral("View activities"));
    QVERIFY(activity->isVisibleTo(&view));
    QVERIFY(view.findChild<QPushButton*>(QStringLiteral("reviewButton"))->isVisibleTo(&view));
}

void TestConsoleView::activityButtonNeedsBackendSupport()
{
    FakeBackend backend;
    backend.activitySupport = false;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setChangeCounts({{QStringLiteral("w1:p2"), 3}});
    view.setActivityCounts({{QStringLiteral("w1:p2"), 2}});
    view.selectAgent(QStringLiteral("w1:p2"));

    QVERIFY(!view.findChild<QPushButton*>(QStringLiteral("activityButton"))->isVisibleTo(&view));
    QVERIFY(view.findChild<QPushButton*>(QStringLiteral("reviewButton"))->isVisibleTo(&view));

    view.setChangeCounts({});
    QVERIFY(!view.findChild<QWidget*>(QStringLiteral("reviewBar"))->isVisibleTo(&view));
}

void TestConsoleView::activityLineWithoutChanges()
{
    FakeBackend backend;
    backend.activitySupport = true;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setActivityCounts({{QStringLiteral("w1:p2"), 1}});
    view.selectAgent(QStringLiteral("w1:p2"));

    QWidget* bar = view.findChild<QWidget*>(QStringLiteral("reviewBar"));
    QVERIFY(bar->isVisibleTo(&view));
    QVERIFY(!view.findChild<QPushButton*>(QStringLiteral("reviewButton"))->isVisibleTo(&view));
    QVERIFY(!view.findChild<QLabel*>(QStringLiteral("reviewLabel"))->isVisibleTo(&view));
    auto* activity = view.findChild<QPushButton*>(QStringLiteral("activityButton"));
    QVERIFY(activity->isVisibleTo(&view));
    QCOMPARE(activity->text(), QStringLiteral("View activities (1)"));

    view.setActivityCounts({{QStringLiteral("w1:p2"), 4}});
    QCOMPARE(activity->text(), QStringLiteral("View activities (4)"));

    view.setActivityCounts({});
    QVERIFY(!bar->isVisibleTo(&view));
}

void TestConsoleView::activityButtonSnapshot111()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG da linha de atividades do Console");

    FakeBackend backend;
    backend.activitySupport = true;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    view.setChangeCounts({{QStringLiteral("w1:p2"), 3}});
    view.setActivityCounts({{QStringLiteral("w1:p2"), 2}});
    view.selectAgent(QStringLiteral("w1:p2"));
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("111-console-activity-button.png"))));
}

void TestConsoleView::blockedBannerFollowsStatus()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.selectAgent(QStringLiteral("w1:p2"));

    QLabel* banner = findLabel(&view, QStringLiteral("Agent waiting for permission"));
    QVERIFY(banner);
    QVERIFY(!banner->isVisibleTo(&view));

    view.setAgentStatus(QStringLiteral("w1:p2"), model::AgentStatus::Blocked);
    QVERIFY(banner->isVisibleTo(&view));

    view.setAgentStatus(QStringLiteral("w1:p2"), model::AgentStatus::Idle);
    QVERIFY(!banner->isVisibleTo(&view));
}

void TestConsoleView::folderTrustBannerReplacesPermissionLine()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    model::Snapshot snapshot = makeSnapshot();
    for (model::Agent& a : snapshot.agents) {
        if (a.paneId == QStringLiteral("w1:p2")) {
            a.status = model::AgentStatus::Blocked;
            a.blockedReason = QStringLiteral("trust");
        }
    }
    view.setSnapshot(snapshot);
    view.selectAgent(QStringLiteral("w1:p2"));

    auto* trustBanner = view.findChild<QWidget*>(QStringLiteral("trustBanner"));
    QVERIFY(trustBanner);
    QVERIFY(trustBanner->isVisibleTo(&view));
    QVERIFY(view.findChild<QPushButton*>(QStringLiteral("trustButton"))->isVisibleTo(&view));
    QLabel* permission = findLabel(&view, QStringLiteral("Agent waiting for permission"));
    QVERIFY(permission);
    QVERIFY(!permission->isVisibleTo(&view));

    for (model::Agent& a : snapshot.agents) {
        a.blockedReason.clear();
    }
    view.setSnapshot(snapshot);
    QVERIFY(!trustBanner->isVisibleTo(&view));
    QVERIFY(permission->isVisibleTo(&view));
}

void TestConsoleView::folderTrustDoubleClickSendsOneEnter()
{
#ifdef Q_OS_WIN
    QSKIP("uses /bin/sh");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString script = QStringLiteral(
        "stty raw -echo\n"
        "menu() { printf '\\033[2J\\033[HTrust this folder?\\r\\n%s No, exit\\r\\n%s Yes, I trust this folder\\r\\n\\r\\nenter to confirm' \"$1\" \"$2\"; }\n"
        "menu '❯' ' '\n"
        "dd bs=1 count=3 of=down 2>/dev/null\n"
        "menu ' ' '❯'\n"
        "exec cat > rest\n");
    const QString command = QStringLiteral("cd '%1' && ").arg(dir.path()) + script;

    ConsoleView view;
    view.setAttachCommand([command](const QString&) {
        return QStringList {QStringLiteral("/bin/sh"), QStringLiteral("-c"), command};
    });
    model::Snapshot snapshot = makeSnapshot();
    for (model::Agent& a : snapshot.agents) {
        if (a.paneId == QStringLiteral("w1:p2")) {
            a.status = model::AgentStatus::Blocked;
            a.blockedReason = QStringLiteral("trust");
        }
    }
    view.resize(1200, 700);
    view.setSnapshot(snapshot);
    view.selectAgent(QStringLiteral("w1:p2"));
    view.show();

    auto* button = view.findChild<QPushButton*>(QStringLiteral("trustButton"));
    QVERIFY(button);
    const auto screenHas = [&view](const QString& text) {
        for (terminal::TerminalWidget* term : view.findChildren<terminal::TerminalWidget*>()) {
            if (term->screenText().contains(text))
                return true;
        }
        return false;
    };
    QTRY_VERIFY(screenHas(QStringLiteral("❯ No, exit")));
    button->click();
    QTRY_VERIFY(screenHas(QStringLiteral("❯ Yes, I trust this folder")));
    button->click();

    const auto received = [&dir](const QString& name) {
        QFile file(dir.filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    QTRY_VERIFY(!received(QStringLiteral("rest")).isEmpty());
    QTest::qWait(900);
    QCOMPARE(received(QStringLiteral("down")), QByteArray("\x1b[B"));
    QCOMPARE(received(QStringLiteral("rest")), QByteArray("\r"));
}

void TestConsoleView::snapshotWithoutCurrentPane()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.selectAgent(QStringLiteral("w1:p2"));

    view.setSnapshot(makeSnapshot(false));

    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("w1"));
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));
}

void TestConsoleView::emptyStateFollowsTerminalsInSnapshot()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);

    model::Snapshot empty;
    empty.workspaces = {
        makeWorkspace(QStringLiteral("w1"), QStringLiteral("demo-app"), 1, true, model::AgentStatus::Idle),
    };
    view.setSnapshot(empty);
    auto* stack = view.findChild<QStackedWidget*>();
    QVERIFY(stack);
    auto* emptyButton = view.findChild<QPushButton*>(QStringLiteral("newTerminalButton"));
    QVERIFY(emptyButton);
    QCOMPARE(view.currentPaneId(), QString());
    QCOMPARE(stack->currentWidget(), emptyButton->parentWidget());

    const int viewsBefore = stack->count();
    view.setSnapshot(makePlainSnapshot());
    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("w1"));
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));
    QVERIFY(stack->count() > viewsBefore);
    QVERIFY(stack->currentWidget() != emptyButton->parentWidget());

    view.setSnapshot(empty);
    QCOMPARE(view.currentPaneId(), QString());
    QCOMPARE(stack->currentWidget(), emptyButton->parentWidget());
}

void TestConsoleView::closedTerminalSelectsNextOrEmpty()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);

    model::Snapshot two = makePlainSnapshot();
    model::Agent extra = makeAgent(QStringLiteral("w1:p3"), QStringLiteral("w1"), QStringLiteral("sh2"),
                                   model::AgentStatus::Unknown);
    extra.agent.clear();
    two.agents.append(extra);
    view.setSnapshot(two);
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));

    model::Snapshot withoutFirst = two;
    withoutFirst.agents.removeFirst();
    view.setSnapshot(withoutFirst);
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p2"));

    model::Snapshot none;
    none.workspaces = two.workspaces;
    view.setSnapshot(none);
    QCOMPARE(view.currentPaneId(), QString());
    auto* emptyButton = view.findChild<QPushButton*>(QStringLiteral("newTerminalButton"));
    QVERIFY(emptyButton);
    QCOMPARE(view.findChild<QStackedWidget*>()->currentWidget(), emptyButton->parentWidget());
}

void TestConsoleView::sidebarCollapseEmitsOnlyOnChange()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    QSignalSpy spy(&view, &ConsoleView::sidebarCollapsedChanged);

    QVERIFY(!view.isSidebarCollapsed());
    view.setSidebarCollapsed(true);
    QVERIFY(view.isSidebarCollapsed());
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toBool(), true);

    view.setSidebarCollapsed(true);
    QCOMPARE(spy.count(), 1);

    view.setSidebarCollapsed(false);
    QVERIFY(!view.isSidebarCollapsed());
    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy.last().first().toBool(), false);
}

void TestConsoleView::collapsedSidebarHidesSpaceList()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    auto* tree = consoleTree(view);
    QVERIFY(tree);
    QVERIFY(tree->isVisibleTo(&view));

    view.setSidebarCollapsed(true);
    QVERIFY(!tree->isVisibleTo(&view));

    view.setSidebarCollapsed(false);
    QVERIFY(tree->isVisibleTo(&view));
}

void TestConsoleView::treeNestsAgentsUnderSpaces()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QTreeWidget* tree = consoleTree(view);
    QVERIFY(tree);
    QCOMPARE(tree->topLevelItemCount(), 2);
    QCOMPARE(tree->topLevelItem(0)->data(0, kIdRole).toString(), QStringLiteral("w1"));
    QCOMPARE(tree->topLevelItem(0)->childCount(), 2);
    QCOMPARE(tree->topLevelItem(0)->child(0)->data(0, kIdRole).toString(), QStringLiteral("w1:p1"));
    QCOMPARE(tree->topLevelItem(0)->child(1)->data(0, kIdRole).toString(), QStringLiteral("w1:p2"));
    QCOMPARE(tree->topLevelItem(1)->data(0, kIdRole).toString(), QStringLiteral("w2"));
    QCOMPARE(tree->topLevelItem(1)->childCount(), 1);
    QCOMPARE(tree->topLevelItem(1)->child(0)->data(0, kIdRole).toString(), QStringLiteral("w2:p1"));
}

void TestConsoleView::spacesWithoutAgentsAreTopLevel()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshotWithIdleSpace());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    QCOMPARE(tree->topLevelItemCount(), 3);
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
        QVERIFY(!tree->topLevelItem(i)->text(0).startsWith(QStringLiteral("Sem agentes")));
    QTreeWidgetItem* idle = tree->topLevelItem(2);
    QCOMPARE(idle->data(0, kIdRole).toString(), QStringLiteral("w3"));
    QCOMPARE(idle->text(0), QStringLiteral("idle-space"));
    QCOMPARE(idle->childCount(), 1);
    QCOMPARE(idle->child(0)->text(0), QStringLiteral("Create agent"));
    QCOMPARE(idle->data(0, kStatusRole).toInt(), -1);

    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(idle).center());
    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("w3"));
    QVERIFY(view.currentPaneId().isEmpty());
}

void TestConsoleView::createdSpaceIsSelectedWhenItAppears()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.selectWorkspace(QStringLiteral("w3"));
    QVERIFY(view.currentWorkspaceId() != QStringLiteral("w3"));

    view.setSnapshot(makeSnapshotWithIdleSpace());
    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("w3"));
    QVERIFY(view.currentPaneId().isEmpty());
    QCOMPARE(consoleTree(view)->currentItem()->data(0, kIdRole).toString(), QStringLiteral("w3"));
}

void TestConsoleView::spacesAreSortedAlphabetically()
{
    model::Snapshot snapshot;
    snapshot.workspaces = {
        makeWorkspace(QStringLiteral("w1"), QStringLiteral("beta"), 1, true, model::AgentStatus::Idle),
        makeWorkspace(QStringLiteral("w2"), QStringLiteral("Zulu"), 2, false, model::AgentStatus::Idle),
        makeWorkspace(QStringLiteral("w3"), QStringLiteral("\u00c1baco"), 3, false, model::AgentStatus::Idle),
        makeWorkspace(QStringLiteral("w4"), QStringLiteral("alfa"), 4, false, model::AgentStatus::Idle),
    };
    snapshot.agents = {
        makeAgent(QStringLiteral("w2:p2"), QStringLiteral("w2"), QStringLiteral("second"), model::AgentStatus::Idle),
        makeAgent(QStringLiteral("w2:p1"), QStringLiteral("w2"), QStringLiteral("first"), model::AgentStatus::Idle),
    };
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(snapshot);

    QTreeWidget* tree = consoleTree(view);
    QCOMPARE(tree->topLevelItemCount(), 4);
    QCOMPARE(tree->topLevelItem(0)->data(0, kIdRole).toString(), QStringLiteral("w3"));
    QCOMPARE(tree->topLevelItem(1)->data(0, kIdRole).toString(), QStringLiteral("w4"));
    QCOMPARE(tree->topLevelItem(2)->data(0, kIdRole).toString(), QStringLiteral("w1"));
    QCOMPARE(tree->topLevelItem(3)->data(0, kIdRole).toString(), QStringLiteral("w2"));
    QCOMPARE(tree->topLevelItem(3)->child(0)->data(0, kIdRole).toString(), QStringLiteral("w2:p2"));
    QCOMPARE(tree->topLevelItem(3)->child(1)->data(0, kIdRole).toString(), QStringLiteral("w2:p1"));
}

void TestConsoleView::emptySpaceOffersCreateAgentRow()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshotWithIdleSpace());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    QTreeWidgetItem* idle = nullptr;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        if (tree->topLevelItem(i)->data(0, kIdRole).toString() == QStringLiteral("w3"))
            idle = tree->topLevelItem(i);
    }
    QVERIFY(idle);
    QVERIFY(!idle->isExpanded());
    QCOMPARE(idle->childCount(), 1);
    QTreeWidgetItem* create = idle->child(0);
    QCOMPARE(create->text(0), QStringLiteral("Create agent"));

    tree->expandItem(idle);
    view.setSnapshot(makeSnapshotWithIdleSpace());
    QVERIFY(idle->isExpanded());
    tree->collapseItem(idle);
    view.setSnapshot(makeSnapshotWithIdleSpace());
    QVERIFY(!idle->isExpanded());
    tree->expandItem(idle);

    QSignalSpy requested(&view, &ConsoleView::newAgentRequested);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(create).center());
    QCOMPARE(requested.count(), 1);
    QCOMPARE(requested.first().first().toString(), QStringLiteral("w3"));

    model::Snapshot withAgent = makeSnapshotWithIdleSpace();
    withAgent.agents.append(makeAgent(QStringLiteral("w3:p1"), QStringLiteral("w3"), QStringLiteral("novo"),
                                      model::AgentStatus::Idle));
    view.setSnapshot(withAgent);
    idle = nullptr;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        if (tree->topLevelItem(i)->data(0, kIdRole).toString() == QStringLiteral("w3"))
            idle = tree->topLevelItem(i);
    }
    QVERIFY(idle);
    QCOMPARE(idle->childCount(), 1);
    QCOMPARE(idle->child(0)->data(0, kIdRole).toString(), QStringLiteral("w3:p1"));
}

int brightestRed(QTreeWidget* tree, QTreeWidgetItem* item)
{
    const QImage image = tree->viewport()->grab(tree->visualItemRect(item)).toImage();
    int brightest = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            brightest = qMax(brightest, qRed(image.pixel(x, y)));
    }
    return brightest;
}

void TestConsoleView::idleSpaceLooksLikeOtherSpaces()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshotWithIdleSpace());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    QTreeWidgetItem* idle = itemWithId(tree, QStringLiteral("w3"));
    QCOMPARE(idle->data(0, kStatusRole).toInt(), -1);
    QTreeWidgetItem* busy = itemWithId(tree, QStringLiteral("w1"));
    QVERIFY(busy->data(0, kStatusRole).toInt() >= 0);

    QVERIFY(brightestRed(tree, idle) >= 0xD0);
    QVERIFY(brightestRed(tree, busy) >= 0xD0);
}

void TestConsoleView::sharedCwdChangesShowOnSpace()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.setChangeCounts({{QStringLiteral("w1:p1"), 3}, {QStringLiteral("w1:p2"), 3}});

    QTreeWidget* tree = consoleTree(view);
    QCOMPARE(itemWithId(tree, QStringLiteral("w1"))->data(0, kChangesRole).toString(),
             QStringLiteral("3 change(s)"));
    QCOMPARE(itemWithId(tree, QStringLiteral("w1:p1"))->data(0, kChangesRole).toString(), QString());
    QCOMPARE(itemWithId(tree, QStringLiteral("w1:p2"))->data(0, kChangesRole).toString(), QString());
}

void TestConsoleView::differentCwdChangesShowOnAgent()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    model::Snapshot snapshot = makeSnapshot();
    snapshot.agents[1].cwd = QStringLiteral("/work/w1-other");
    view.setSnapshot(snapshot);
    view.setChangeCounts({{QStringLiteral("w1:p1"), 3}, {QStringLiteral("w1:p2"), 1}});

    QTreeWidget* tree = consoleTree(view);
    QCOMPARE(itemWithId(tree, QStringLiteral("w1"))->data(0, kChangesRole).toString(), QString());
    QCOMPARE(itemWithId(tree, QStringLiteral("w1:p1"))->data(0, kChangesRole).toString(),
             QStringLiteral("3 change(s)"));
    QCOMPARE(itemWithId(tree, QStringLiteral("w1:p2"))->data(0, kChangesRole).toString(),
             QStringLiteral("1 change(s)"));
}

void TestConsoleView::agentRightTextFollowsStatus()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QTreeWidget* tree = consoleTree(view);
    QCOMPARE(itemWithId(tree, QStringLiteral("w1:p1"))->data(0, kRestRole).toString(),
             QStringLiteral("working"));
    QCOMPARE(itemWithId(tree, QStringLiteral("w1:p2"))->data(0, kRestRole).toString(), QString());
    QCOMPARE(itemWithId(tree, QStringLiteral("w2:p1"))->data(0, kRestRole).toString(),
             QStringLiteral("blocked"));

    view.setAgentStatus(QStringLiteral("w1:p1"), model::AgentStatus::Idle);
    QCOMPARE(itemWithId(tree, QStringLiteral("w1:p1"))->data(0, kRestRole).toString(), QString());
}

void TestConsoleView::spaceDotShowsMostUrgentStatus()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QTreeWidget* tree = consoleTree(view);
    QCOMPARE(tree->topLevelItem(0)->data(0, kStatusRole).toInt(), int(model::AgentStatus::Working));
    QCOMPARE(tree->topLevelItem(0)->data(0, Qt::UserRole + 6).toInt(), 2);
    QCOMPARE(tree->topLevelItem(1)->data(0, kStatusRole).toInt(), int(model::AgentStatus::Blocked));

    view.setAgentStatus(QStringLiteral("w2:p1"), model::AgentStatus::Idle);
    QCOMPARE(tree->topLevelItem(1)->data(0, kStatusRole).toInt(), int(model::AgentStatus::Idle));
    QCOMPARE(tree->topLevelItem(1)->child(0)->data(0, kStatusRole).toInt(), int(model::AgentStatus::Idle));
}

void TestConsoleView::clickAgentEmitsCurrentAgentChanged()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    QTreeWidgetItem* beta = itemWithId(tree, QStringLiteral("w1:p2"));
    QVERIFY(beta);
    QSignalSpy agentSpy(&view, &ConsoleView::currentAgentChanged);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(beta).center());

    QCOMPARE(agentSpy.count(), 1);
    QCOMPARE(agentSpy.first().first().toString(), QStringLiteral("w1:p2"));
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p2"));
    QCOMPARE(tree->currentItem(), beta);
}

void TestConsoleView::clickAgentFocusesItsTerminal()
{
    ConsoleView view;
    view.setAttachEnabled(true);
    view.setAttachCommand([](const QString&) { return QStringList {QStringLiteral("/bin/cat")}; });
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QVERIFY(QTest::qWaitForWindowActive(&view));

    QTreeWidget* tree = consoleTree(view);
    QTreeWidgetItem* beta = itemWithId(tree, QStringLiteral("w1:p2"));
    QVERIFY(beta);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(beta).center());
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p2"));

    terminal::TerminalWidget* shown = nullptr;
    for (terminal::TerminalWidget* term : view.findChildren<terminal::TerminalWidget*>()) {
        if (term->isVisibleTo(&view))
            shown = term;
    }
    QVERIFY(shown);
    QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(shown));
}

void TestConsoleView::clickChevronCollapsesSpace()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    QTreeWidgetItem* space = itemWithId(tree, QStringLiteral("w1"));
    QVERIFY(space->isExpanded());
    const QPoint chevron(12, tree->visualItemRect(space).center().y());
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, chevron);

    QVERIFY(!space->isExpanded());
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    QVERIFY(!settings.value(QStringLiteral("console/expanded/w1"), true).toBool());
}

void TestConsoleView::selectedSpaceCollapsesAndStaysCollapsed()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.selectWorkspace(QStringLiteral("w1"));
    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("w1"));

    QTreeWidget* tree = consoleTree(view);
    QTreeWidgetItem* space = itemWithId(tree, QStringLiteral("w1"));
    QVERIFY(space->isExpanded());
    const QPoint chevron(12, tree->visualItemRect(space).center().y());
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, chevron);
    QVERIFY(!space->isExpanded());

    view.setSnapshot(makeSnapshot());
    QVERIFY(!space->isExpanded());

    const QPoint name(60, tree->visualItemRect(space).center().y());
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, name);
    QVERIFY(!space->isExpanded());
}

void TestConsoleView::f2AndMenuRequestRename()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    QSignalSpy spaceSpy(&view, &ConsoleView::renameSpaceRequested);
    QSignalSpy agentSpy(&view, &ConsoleView::renameAgentRequested);

    tree->setCurrentItem(itemWithId(tree, QStringLiteral("w2")));
    QTest::keyClick(tree, Qt::Key_F2);
    QCOMPARE(spaceSpy.count(), 1);
    QCOMPARE(spaceSpy.first().first().toString(), QStringLiteral("w2"));

    tree->setCurrentItem(itemWithId(tree, QStringLiteral("w1:p1")));
    QTest::keyClick(tree, Qt::Key_F2);
    QCOMPARE(agentSpy.count(), 1);
    QCOMPARE(agentSpy.first().first().toString(), QStringLiteral("w1:p1"));

    QTreeWidgetItem* alpha = itemWithId(tree, QStringLiteral("w1:p1"));
    emit tree->customContextMenuRequested(tree->visualItemRect(alpha).center());
    auto* menu = tree->findChild<QMenu*>();
    QVERIFY(menu);
    QCOMPARE(menu->actions().first()->text(), QStringLiteral("Rename agent"));
    menu->actions().first()->trigger();
    QCOMPARE(agentSpy.count(), 2);
    QCOMPARE(agentSpy.last().first().toString(), QStringLiteral("w1:p1"));
}

void TestConsoleView::doubleClickTabRequestsRename()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* tabs = view.findChild<QTabBar*>();
    QSignalSpy agentSpy(&view, &ConsoleView::renameAgentRequested);
    QTest::mouseDClick(tabs, Qt::LeftButton, {}, tabs->tabRect(1).center());

    QCOMPARE(agentSpy.count(), 1);
    QCOMPARE(agentSpy.first().first().toString(), QStringLiteral("w1:p2"));

    QSignalSpy newAgentSpy(&view, &ConsoleView::newAgentRequested);
    QTest::mouseDClick(tabs, Qt::LeftButton, {}, tabs->tabRect(tabs->count() - 1).center());
    QCOMPARE(agentSpy.count(), 1);
    QCOMPARE(newAgentSpy.count(), 1);
}

void TestConsoleView::expandedStateIsRestored()
{
    {
        QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
        settings.setValue(QStringLiteral("console/expanded/w1"), false);
    }

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QTreeWidget* tree = consoleTree(view);
    QVERIFY(!itemWithId(tree, QStringLiteral("w1"))->isExpanded());
    QVERIFY(itemWithId(tree, QStringLiteral("w2"))->isExpanded());
}

void TestConsoleView::blockedSpaceExpandsItself()
{
    {
        QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
        settings.setValue(QStringLiteral("console/expanded/w2"), false);
    }

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QTreeWidget* tree = consoleTree(view);
    QVERIFY(!itemWithId(tree, QStringLiteral("w2"))->isExpanded());

    view.setAgentStatus(QStringLiteral("w2:p1"), model::AgentStatus::Working);
    QVERIFY(!itemWithId(tree, QStringLiteral("w2"))->isExpanded());
    view.setAgentStatus(QStringLiteral("w2:p1"), model::AgentStatus::Blocked);
    QVERIFY(itemWithId(tree, QStringLiteral("w2"))->isExpanded());
}

void TestConsoleView::sidebarStateIsRestored()
{
    {
        QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
        settings.setValue(QStringLiteral("console/sidebarCollapsed"), true);
    }

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    QVERIFY(view.isSidebarCollapsed());
    QVERIFY(!consoleTree(view)->isVisibleTo(&view));

    view.setSidebarCollapsed(false);
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    QVERIFY(!settings.value(QStringLiteral("console/sidebarCollapsed")).toBool());
}

void TestConsoleView::shortcutTogglesSidebar()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowActive(&view));

    QTest::keyClick(&view, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
    QVERIFY(view.isSidebarCollapsed());

    QTest::keyClick(&view, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
    QVERIFY(!view.isSidebarCollapsed());
}

void TestConsoleView::sidebarSnapshots()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar os PNGs da lateral");

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.setSidebarCollapsed(false);
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("14-sidebar-aberta.png"))));

    view.setSidebarCollapsed(true);
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("14-sidebar-fechada.png"))));
}

void TestConsoleView::columnsSplitSidebarFromMain()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* columns = view.findChild<QSplitter*>(QStringLiteral("consoleColumns"));
    QVERIFY(columns);
    QCOMPARE(columns->orientation(), Qt::Horizontal);
    QCOMPARE(columns->count(), 2);
    QCOMPARE(columns->sizes().first(), 404);
}

void TestConsoleView::columnsAreIslands()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* columns = view.findChild<QSplitter*>(QStringLiteral("consoleColumns"));
    QVERIFY(columns);
    for (int i = 0; i < columns->count(); ++i)
        QVERIFY(qobject_cast<belka::app::Island*>(columns->widget(i)));
    QVERIFY(view.findChild<QTabBar*>());
    QVERIFY(view.findChild<QLabel*>(QStringLiteral("islandTitle")));
}

void TestConsoleView::collapseKeepsSidebarWidth()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* columns = view.findChild<QSplitter*>(QStringLiteral("consoleColumns"));
    QVERIFY(columns);
    columns->setSizes({360, columns->width() - 360 - columns->handleWidth()});
    emit columns->splitterMoved(360, 1);

    view.setSidebarCollapsed(true);
    QTest::qWait(20);
    QVERIFY(qAbs(columns->sizes().first() - 28) <= 2);
    QCOMPARE(columns->handleWidth(), belka::theme::islandGap);
    QVERIFY(columns->handle(1)->testAttribute(Qt::WA_TransparentForMouseEvents));

    view.setSidebarCollapsed(false);
    QTest::qWait(20);
    QVERIFY(qAbs(columns->sizes().first() - 360) <= 2);
    QCOMPARE(columns->handleWidth(), belka::theme::islandGap);
    QVERIFY(!columns->handle(1)->testAttribute(Qt::WA_TransparentForMouseEvents));
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    QCOMPARE(settings.value(QStringLiteral("console/sidebarWidth")).toInt(), 360);
}

void TestConsoleView::sidebarWidthIsRestored()
{
    {
        QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
        settings.setValue(QStringLiteral("console/sidebarWidth"), 340);
    }

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* columns = view.findChild<QSplitter*>(QStringLiteral("consoleColumns"));
    QVERIFY(columns);
    QVERIFY(qAbs(columns->sizes().first() - 340) <= 2);
}

void TestConsoleView::splitterSnapshot()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG da divisão");

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("21-console-splitter.png"))));
}

void TestConsoleView::treeSnapshot()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG da árvore do Console");

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.setBranches({{QStringLiteral("w1:p1"), QStringLiteral("feat/login")},
                      {QStringLiteral("w2:p1"), QStringLiteral("main")}});
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("40-console-tree.png"))));
}

void TestConsoleView::headerHasNoCollapseButton()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    for (QToolButton* button : view.findChildren<QToolButton*>()) {
        QVERIFY(button->toolTip() != QStringLiteral("Esconder lista (Ctrl+Shift+B)"));
    }
    QVERIFY(findLabel(&view, QStringLiteral("menu")) == nullptr);

    view.setSidebarCollapsed(true);
    QVERIFY(view.isSidebarCollapsed());
    bool hasExpand = false;
    for (QToolButton* button : view.findChildren<QToolButton*>()) {
        if (button->toolTip() == QStringLiteral("Show list (Ctrl+Shift+B)"))
            hasExpand = true;
    }
    QVERIFY(hasExpand);
}

void TestConsoleView::headerSeparatorIsThin()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    auto* separator = view.findChild<QWidget*>(QStringLiteral("headerSeparator"));
    QVERIFY(separator);
    QCOMPARE(separator->maximumHeight(), 1);
}

void TestConsoleView::spaceBarHasNewSpaceOnly()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    QVERIFY(findLabel(&view, QStringLiteral("novo")) == nullptr);
    QVERIFY(findLabel(&view, QStringLiteral("menu")) == nullptr);
    QVERIFY(view.findChild<QWidget*>(QStringLiteral("sidebarFooter")) == nullptr);
    QVERIFY(findLabel(&view, QStringLiteral("Spaces")));
    auto* button = view.findChild<QToolButton*>(QStringLiteral("newSpaceButton"));
    QVERIFY(button);
    QCOMPARE(button->text(), QStringLiteral("+"));
    QCOMPARE(button->toolTip(), QStringLiteral("New space"));
}

void TestConsoleView::newSpaceButtonRequestsSpace()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());

    auto* button = view.findChild<QToolButton*>(QStringLiteral("newSpaceButton"));
    QVERIFY(button);
    QSignalSpy spy(&view, &ConsoleView::newSpaceRequested);
    QTest::mouseClick(button, Qt::LeftButton);
    QCOMPARE(spy.count(), 1);
}

void TestConsoleView::noSpacesShowsCreateButton()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(model::Snapshot{});

    QVERIFY(findLabel(&view, QStringLiteral("No space yet")));
    auto* button = view.findChild<QPushButton*>(QStringLiteral("createSpaceButton"));
    QVERIFY(button);
    QSignalSpy spy(&view, &ConsoleView::newSpaceRequested);
    button->click();
    QCOMPARE(spy.count(), 1);
}

void TestConsoleView::plusTerminalTracksSpace()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(model::Snapshot{});
    auto* plus = view.findChild<QToolButton*>(QStringLiteral("tabStripPlus"));
    QVERIFY(plus);
    QVERIFY(!plus->isEnabled());

    view.setSnapshot(makeSnapshot());
    auto* tabs = view.findChild<QTabBar*>();
    QVERIFY(tabs);
    QCOMPARE(tabs->tabText(tabs->count() - 1), QStringLiteral("+ Terminal"));
    QVERIFY(tabs->isTabEnabled(tabs->count() - 1));
}

void TestConsoleView::noTabSelectedWithoutTerminal()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makePlainSnapshot());
    view.selectWorkspace(QStringLiteral("w3"));
    auto* tabs = view.findChild<QTabBar*>();
    QVERIFY(tabs);
    QCOMPARE(tabs->count(), 0);
    QCOMPARE(tabs->currentIndex(), -1);
    auto* plus = view.findChild<QToolButton*>(QStringLiteral("tabStripPlus"));
    QVERIFY(plus);
    QVERIFY(plus->isVisibleTo(&view));
    QCOMPARE(plus->text(), QStringLiteral("+ Terminal"));
    QVERIFY(plus->isEnabled());
}

void TestConsoleView::noSpacesHidesShellTab()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(model::Snapshot{});
    auto* tabs = view.findChild<QTabBar*>();
    QVERIFY(tabs);
    QCOMPARE(tabs->count(), 0);
    auto* plus = view.findChild<QToolButton*>(QStringLiteral("tabStripPlus"));
    QVERIFY(plus);
    QVERIFY(!plus->isEnabled());
}

void TestConsoleView::emptyStatesSnapshot70()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar os PNGs dos estados vazios do Console");

    FakeBackend backend;
    {
        ConsoleView view;
        view.setAttachEnabled(false);
        view.setSnapshot(model::Snapshot{});
        view.resize(1200, 700);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTest::qWait(50);
        QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("70-sem-space.png"))));
    }
    {
        ConsoleView view;
        view.setAttachEnabled(false);
        view.setBackend(&backend);
        view.setSnapshot(makePlainSnapshot());
        view.selectWorkspace(QStringLiteral("w3"));
        view.resize(1200, 700);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTest::qWait(50);
        QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("70-space-sem-terminal.png"))));
    }
}

void TestConsoleView::fontSizeChangeKeepsConsoleUsable()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.selectAgent(QStringLiteral("w1:p2"));

    emit belka::theme::ThemeNotifier::instance()->fontSizeChanged();

    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p2"));
    auto* tabs = view.findChild<QTabBar*>();
    QVERIFY(tabs);
    QCOMPARE(tabs->tabText(0), QStringLiteral("alpha"));
    QVERIFY(view.findChild<QToolButton*>(QStringLiteral("newSpaceButton"))->font().pointSize() > 0);
}

void TestConsoleView::consoleSnapshot28()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG do Console");

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("28-console.png"))));
}

void TestConsoleView::treePolishSnapshot()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG da árvore polida do Console");

    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));

    model::Snapshot snapshot = makeSnapshotWithIdleSpace();
    snapshot.agents[1].cwd = QStringLiteral("/work/w1-other");
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(snapshot);
    view.setBranches({{QStringLiteral("w1:p1"), QStringLiteral("feat/login")},
                      {QStringLiteral("w2:p1"), QStringLiteral("feature/very-long-branch-name-for-tests")}});
    view.setChangeCounts({{QStringLiteral("w1:p1"), 5}, {QStringLiteral("w1:p2"), 2},
                          {QStringLiteral("w2:p1"), 12}});
    view.resize(900, 420);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("46-tree-polish.png"))));
}

void TestConsoleView::plainBackendHidesShellTab()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makePlainSnapshot());

    auto* tabs = view.findChild<QTabBar*>(QStringLiteral("consoleTabs"));
    QVERIFY(tabs);
    QCOMPARE(tabs->count(), 3);
    for (int i = 0; i < tabs->count(); ++i)
        QVERIFY(tabs->tabText(i) != QStringLiteral("Local shell"));
    QCOMPARE(tabs->tabText(1), QStringLiteral("old · stopped"));
    auto* banner = view.findChild<QWidget*>(QStringLiteral("shellBanner"));
    QVERIFY(banner);
    QVERIFY(!banner->isVisibleTo(&view));
}

void TestConsoleView::plainTerminalsAppearInTree()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makePlainSnapshot());

    QTreeWidget* tree = consoleTree(view);
    QTreeWidgetItem* shell = itemWithId(tree, QStringLiteral("w1:p1"));
    QVERIFY(shell);
    QCOMPARE(shell->parent()->data(0, kIdRole).toString(), QStringLiteral("w1"));
    QVERIFY(shell->data(0, kPlainRole).toBool());
    QVERIFY(shell->data(0, kRestRole).toString().isEmpty());
    QTreeWidgetItem* parked = itemWithId(tree, QStringLiteral("w1:p2"));
    QVERIFY(parked);
    QVERIFY(parked->data(0, kDeadRole).toBool());
    QCOMPARE(parked->data(0, kRestRole).toString(), QStringLiteral("stopped"));
}

void TestConsoleView::emptySpaceOffersNewTerminal()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makePlainSnapshot());
    view.selectWorkspace(QStringLiteral("w3"));
    QCOMPARE(view.currentPaneId(), QString());

    auto* button = view.findChild<QPushButton*>(QStringLiteral("newTerminalButton"));
    QVERIFY(button);
    QVERIFY(button->isVisibleTo(&view));
    QVERIFY(findLabel(&view, QStringLiteral("No terminal in this space")));
    QSignalSpy spy(&view, &ConsoleView::newAgentRequested);
    button->click();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toString(), QStringLiteral("w3"));
}

void TestConsoleView::deadTerminalOffersReopenAndResume()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makePlainSnapshot());
    view.selectAgent(QStringLiteral("w1:p2"));

    auto* reopen = view.findChild<QPushButton*>(QStringLiteral("reopenButton"));
    auto* resume = view.findChild<QPushButton*>(QStringLiteral("deadResume"));
    QVERIFY(reopen);
    QVERIFY(resume);
    QVERIFY(findLabel(&view, QStringLiteral("This terminal stopped.")));
    QVERIFY(reopen->isVisibleTo(&view));
    QVERIFY(resume->isVisibleTo(&view));

    model::Snapshot withoutSession = makePlainSnapshot();
    withoutSession.agents[1].agentSession.clear();
    view.setSnapshot(withoutSession);
    QVERIFY(!resume->isVisibleTo(&view));
}

void TestConsoleView::reopenCallsBackend()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makePlainSnapshot());
    view.selectAgent(QStringLiteral("w1:p2"));

    view.findChild<QPushButton*>(QStringLiteral("reopenButton"))->click();
    QCOMPARE(backend.restarts.size(), 1);
    QCOMPARE(backend.restarts.first().first, QStringLiteral("w1:p2"));
    QVERIFY(!backend.restarts.first().second);

    view.findChild<QPushButton*>(QStringLiteral("deadResume"))->click();
    QCOMPARE(backend.restarts.size(), 2);
    QVERIFY(backend.restarts.last().second);
}

void TestConsoleView::closeTerminalMenuOnlyWithPlainBackend()
{
    {
        FakeBackend backend;
        ConsoleView view;
        view.setAttachEnabled(false);
        view.setBackend(&backend);
        view.setSnapshot(makePlainSnapshot());
        QTreeWidget* tree = consoleTree(view);
        QTreeWidgetItem* shell = itemWithId(tree, QStringLiteral("w1:p1"));
        emit tree->customContextMenuRequested(tree->visualItemRect(shell).center());
        auto* menu = tree->findChild<QMenu*>();
        QVERIFY(menu);
        bool found = false;
        for (QAction* action : menu->actions())
            found = found || action->text() == QStringLiteral("Close terminal");
        QVERIFY(found);
    }
    {
        ConsoleView view;
        view.setAttachEnabled(false);
        view.setSnapshot(makeSnapshot());
        QTreeWidget* tree = consoleTree(view);
        QTreeWidgetItem* alpha = itemWithId(tree, QStringLiteral("w1:p1"));
        emit tree->customContextMenuRequested(tree->visualItemRect(alpha).center());
        auto* menu = tree->findChild<QMenu*>();
        QVERIFY(menu);
        for (QAction* action : menu->actions())
            QVERIFY(action->text() != QStringLiteral("Close terminal"));
    }
}

void TestConsoleView::tabCloseButtonAsksBeforeClosing()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makePlainSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* tabs = view.findChild<QTabBar*>();
    QVERIFY(tabs);
    int shellIndex = -1;
    int plusIndex = -1;
    for (int i = 0; i < tabs->count(); ++i) {
        const QString key = tabs->tabData(i).toString();
        if (key == QStringLiteral("+")) {
            plusIndex = i;
            QVERIFY(!tabs->tabButton(i, QTabBar::RightSide));
            continue;
        }
        QVERIFY(tabs->tabButton(i, QTabBar::RightSide));
        if (key == QStringLiteral("w1:p1"))
            shellIndex = i;
    }
    QVERIFY(shellIndex >= 0);
    QVERIFY(plusIndex >= 0);
    auto* closeButton = qobject_cast<QToolButton*>(tabs->tabButton(shellIndex, QTabBar::RightSide));
    QVERIFY(closeButton);

    QSignalSpy renameSpy(&view, &ConsoleView::renameAgentRequested);
    QTest::mouseDClick(tabs, Qt::LeftButton, {}, QPoint(tabs->tabRect(shellIndex).left() + 8, tabs->tabRect(shellIndex).center().y()));
    QCOMPARE(renameSpy.count(), 1);
    QCOMPARE(renameSpy.first().first().toString(), QStringLiteral("w1:p1"));

    QTimer::singleShot(0, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->reject();
    });
    closeButton->click();
    QVERIFY(backend.closes.isEmpty());

    QTimer::singleShot(0, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->accept();
    });
    closeButton->click();
    QCOMPARE(backend.closes, QStringList{QStringLiteral("w1:p1")});
}

model::Snapshot spacesOf(const QStringList& ids)
{
    model::Snapshot snapshot;
    for (int i = 0; i < ids.size(); ++i) {
        snapshot.workspaces.append(makeWorkspace(ids.at(i), ids.at(i), i + 1, i == 0, model::AgentStatus::Idle));
        snapshot.agents.append(makeAgent(ids.at(i) + QStringLiteral(":p1"), ids.at(i), QStringLiteral("agent"),
                                         model::AgentStatus::Idle));
    }
    return snapshot;
}

model::Snapshot withoutSpace(model::Snapshot snapshot, const QString& id)
{
    snapshot.workspaces.removeIf([&id](const model::Workspace& ws) { return ws.id == id; });
    snapshot.agents.removeIf([&id](const model::Agent& agent) { return agent.workspaceId == id; });
    return snapshot;
}

QAction* findAction(QWidget* menuOwner, const QString& text)
{
    auto* menu = menuOwner->findChild<QMenu*>();
    if (!menu)
        return nullptr;
    for (QAction* action : menu->actions()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

void TestConsoleView::closeIconRequestsCloseKeepingSelection()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    QSignalSpy spy(&view, &ConsoleView::closeSpaceRequested);
    const QRect row = tree->visualItemRect(itemWithId(tree, QStringLiteral("w2")));
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, QPoint(row.right() - 16, row.center().y()));

    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toString(), QStringLiteral("w2"));
    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("w1"));
}

void TestConsoleView::closeSpaceMenuRequestsClose()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    QTreeWidget* tree = consoleTree(view);
    QSignalSpy spy(&view, &ConsoleView::closeSpaceRequested);

    emit tree->customContextMenuRequested(tree->visualItemRect(itemWithId(tree, QStringLiteral("w2"))).center());
    QAction* close = findAction(tree, QStringLiteral("Close space…"));
    QVERIFY(close);
    close->trigger();

    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toString(), QStringLiteral("w2"));
}

void TestConsoleView::closeSpaceNeedsBackendSupport()
{
    FakeBackend backend;
    backend.spaceClose = false;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    QSignalSpy spy(&view, &ConsoleView::closeSpaceRequested);
    const QRect row = tree->visualItemRect(itemWithId(tree, QStringLiteral("w2")));
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, QPoint(row.right() - 16, row.center().y()));
    emit tree->customContextMenuRequested(row.center());

    QCOMPARE(spy.count(), 0);
    QVERIFY(!findAction(tree, QStringLiteral("Close space…")));
}

void TestConsoleView::generalPermissionMenuTogglesBackend()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    model::Snapshot snapshot = makeSnapshot();
    snapshot.agents[0].canWriteGeneral = true;
    view.setSnapshot(snapshot);
    QTreeWidget* tree = consoleTree(view);

    emit tree->customContextMenuRequested(tree->visualItemRect(itemWithId(tree, QStringLiteral("w1:p1"))).center());
    QAction* permission = findAction(tree, QStringLiteral("Can write to the General board"));
    QVERIFY(permission);
    QVERIFY(permission->isCheckable());
    QVERIFY(permission->isChecked());
    permission->trigger();

    QCOMPARE(backend.permissions.size(), 1);
    QCOMPARE(backend.permissions.first().first, QStringLiteral("w1:p1"));
    QCOMPARE(backend.permissions.first().second, false);
}

void TestConsoleView::generalPermissionNeedsBackendSupport()
{
    FakeBackend backend;
    backend.notesSupported = false;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    QTreeWidget* tree = consoleTree(view);

    emit tree->customContextMenuRequested(tree->visualItemRect(itemWithId(tree, QStringLiteral("w1:p1"))).center());
    QVERIFY(!findAction(tree, QStringLiteral("Can write to the General board")));
    QVERIFY(backend.permissions.isEmpty());
}

void TestConsoleView::managerMenuTogglesBackend()
{
    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    QTreeWidget* tree = consoleTree(view);

    emit tree->customContextMenuRequested(tree->visualItemRect(itemWithId(tree, QStringLiteral("w1:p1"))).center());
    QAction* mark = findAction(tree, QStringLiteral("Mark as space manager"));
    QVERIFY(mark);
    mark->trigger();
    QCOMPARE(backend.managers.size(), 1);
    QCOMPARE(backend.managers.first().first, QStringLiteral("w1:p1"));
    QCOMPARE(backend.managers.first().second, true);

    FakeBackend managedBackend;
    ConsoleView managedView;
    managedView.setAttachEnabled(false);
    managedView.setBackend(&managedBackend);
    model::Snapshot managed = makeSnapshot();
    managed.agents[0].manager = true;
    managedView.setSnapshot(managed);
    QTreeWidget* managedTree = consoleTree(managedView);
    emit managedTree->customContextMenuRequested(
        managedTree->visualItemRect(itemWithId(managedTree, QStringLiteral("w1:p1"))).center());
    QAction* unmark = findAction(managedTree, QStringLiteral("Unmark manager"));
    QVERIFY(unmark);
    unmark->trigger();
    QCOMPARE(managedBackend.managers.size(), 1);
    QCOMPARE(managedBackend.managers.first().second, false);
}

void TestConsoleView::managerMenuNeedsBackendSupport()
{
    FakeBackend backend;
    backend.managerSupported = false;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    QTreeWidget* tree = consoleTree(view);

    emit tree->customContextMenuRequested(tree->visualItemRect(itemWithId(tree, QStringLiteral("w1:p1"))).center());
    QVERIFY(!findAction(tree, QStringLiteral("Mark as space manager")));
    QVERIFY(backend.managers.isEmpty());
}

void TestConsoleView::closingCurrentSpaceSelectsNeighbor()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    const model::Snapshot all = spacesOf({QStringLiteral("s1"), QStringLiteral("s2"), QStringLiteral("s3")});
    view.setSnapshot(all);

    view.selectWorkspace(QStringLiteral("s2"));
    view.setSnapshot(withoutSpace(all, QStringLiteral("s2")));
    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("s1"));

    const model::Snapshot two = withoutSpace(all, QStringLiteral("s2"));
    view.selectWorkspace(QStringLiteral("s1"));
    view.setSnapshot(withoutSpace(two, QStringLiteral("s1")));
    QCOMPARE(view.currentWorkspaceId(), QStringLiteral("s3"));

    view.setSnapshot(withoutSpace(withoutSpace(two, QStringLiteral("s1")), QStringLiteral("s3")));
    QVERIFY(view.currentWorkspaceId().isEmpty());
}

void TestConsoleView::closeSpaceSnapshot()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG da lixeira na árvore");

    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTreeWidget* tree = consoleTree(view);
    tree->setCurrentItem(itemWithId(tree, QStringLiteral("w1")));
    const QRect row = tree->visualItemRect(itemWithId(tree, QStringLiteral("w2")));
    const QPoint trash(row.right() - 16, row.center().y());
    QMouseEvent move(QEvent::MouseMove, QPointF(trash), QPointF(tree->viewport()->mapToGlobal(trash)),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tree->viewport(), &move);
    QTest::qWait(50);
    QVERIFY(tree->viewport()->grab().save(QDir(dir).filePath(QStringLiteral("72-close-space-tree.png"))));
}

void TestConsoleView::consoleTerminalsSnapshot()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG do Console com terminais");

    FakeBackend backend;
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setBackend(&backend);
    view.setSnapshot(makePlainSnapshot());
    view.selectAgent(QStringLiteral("w1:p2"));
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTest::qWait(50);
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("56-console-terminals.png"))));
}

void TestConsoleView::mcpSetupBarFollowsAgent()
{
    model::Snapshot snapshot = makeSnapshot(false);
    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(snapshot);

    auto* bar = view.findChild<QWidget*>(QStringLiteral("mcpSetupBar"));
    auto* send = view.findChild<QPushButton*>(QStringLiteral("mcpSetupSend"));
    QVERIFY(bar && send);
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));
    QVERIFY(!bar->isHidden());
    QVERIFY(send->isEnabled());

    QSignalSpy requested(&view, &ConsoleView::mcpPromptRequested);
    send->click();
    QCOMPARE(requested.count(), 1);
    QCOMPARE(requested.first().first().toString(), QStringLiteral("w1:p1"));

    snapshot.agents[0].mcpConnected = true;
    view.setSnapshot(snapshot);
    QVERIFY(bar->isHidden());

    const QString dir = qEnvironmentVariable("BELKA_SCREENSHOT_DIR");
    if (!dir.isEmpty()) {
        view.setSnapshot(makeSnapshot(false));
        view.resize(1200, 700);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("179-console-mcp-agora.png"))));
        view.findChild<QPushButton*>(QStringLiteral("mcpSetupLater"))->click();
        view.setSnapshot(snapshot);
        view.selectAgent(QStringLiteral("w2:p1"));
    }
    view.selectAgent(QStringLiteral("w2:p1"));
    QVERIFY(!bar->isHidden());
    QVERIFY(!send->isEnabled());

    view.selectAgent(QString());
    QVERIFY(bar->isHidden());
}

void TestConsoleView::mcpSetupLaterHidesForSpace()
{
    {
        ConsoleView view;
        view.setAttachEnabled(false);
        view.setSnapshot(makeSnapshot(false));
        auto* bar = view.findChild<QWidget*>(QStringLiteral("mcpSetupBar"));
        QVERIFY(!bar->isHidden());
        view.findChild<QPushButton*>(QStringLiteral("mcpSetupLater"))->click();
        QVERIFY(bar->isHidden());
    }
    {
        ConsoleView view;
        view.setAttachEnabled(false);
        view.setSnapshot(makeSnapshot(false));
        auto* bar = view.findChild<QWidget*>(QStringLiteral("mcpSetupBar"));
        QVERIFY(bar->isHidden());
        view.selectAgent(QStringLiteral("w2:p1"));
        QVERIFY(!bar->isHidden());
    }
}

namespace {

model::Snapshot makeManyAgents(int count)
{
    model::Snapshot snapshot = makeSnapshot(false);
    snapshot.agents.clear();
    for (int i = 1; i <= count; ++i) {
        snapshot.agents.append(makeAgent(QStringLiteral("w1:p%1").arg(i), QStringLiteral("w1"),
                                         QStringLiteral("agent %1").arg(i), model::AgentStatus::Idle));
    }
    return snapshot;
}

QToolButton* scrollRightButton(QTabBar* tabs)
{
    return tabs->findChild<QToolButton*>(QStringLiteral("ScrollRightButton"));
}

}

void TestConsoleView::tabScrollSurvivesStatusChange()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.resize(480, 320);
    view.setSnapshot(makeManyAgents(30));
    view.selectAgent(QStringLiteral("w1:p1"));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* tabs = view.findChild<QTabBar*>(QStringLiteral("consoleTabs"));
    QVERIFY(tabs);
    QToolButton* right = scrollRightButton(tabs);
    QVERIFY(right);
    QVERIFY(right->isVisible());
    for (int i = 0; i < 200 && right->isEnabled(); ++i)
        QTest::mouseClick(right, Qt::LeftButton);
    QVERIFY(!right->isEnabled());
    QVERIFY(tabs->tabRect(0).right() < 0);
    const QRect firstBefore = tabs->tabRect(0);

    view.setAgentStatus(QStringLiteral("w1:p3"), model::AgentStatus::Working);
    QCOMPARE(tabs->tabRect(0), firstBefore);
}

void TestConsoleView::recreatedTabsKeepCurrentVisible()
{
    ConsoleView view;
    view.setAttachEnabled(false);
    view.resize(1000, 320);
    view.setSnapshot(makeManyAgents(30));
    view.selectAgent(QStringLiteral("w1:p30"));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* tabs = view.findChild<QTabBar*>(QStringLiteral("consoleTabs"));
    QVERIFY(tabs);
    QCOMPARE(tabs->currentIndex(), 29);

    view.setSnapshot(makeManyAgents(31));
    QCOMPARE(tabs->count(), 33);
    const int current = tabs->currentIndex();
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p30"));
    const QRect rect = tabs->tabRect(current);
    QVERIFY(rect.right() > 0);
    QVERIFY(rect.left() < tabs->width());
}

void TestConsoleView::fontSizeScalesTabsAndToggles()
{
    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    auto* tabs = view.findChild<QTabBar*>();
    QVERIFY(tabs);
    auto* tabStrip = view.findChild<QWidget*>(QStringLiteral("tabStrip"));
    auto* collapsed = view.findChild<QWidget*>(QStringLiteral("collapsedStrip"));
    auto* newSpace = view.findChild<QToolButton*>(QStringLiteral("newSpaceButton"));
    QVERIFY(tabStrip && collapsed && newSpace);

    theme::setFontSize(theme::FontSize::Large);
    QCOMPARE(tabs->iconSize(), QSize(theme::px(16), theme::px(16)));
    QCOMPARE(tabStrip->height(), theme::px(32));
    QCOMPARE(collapsed->width(), theme::px(28));
    QCOMPARE(newSpace->size(), QSize(theme::px(24), theme::px(24)));

    theme::setFontSize(theme::FontSize::Small);
    QCOMPARE(tabs->iconSize(), QSize(16, 16));
    QCOMPARE(tabStrip->height(), 32);
    QCOMPARE(collapsed->width(), 28);
    QCOMPARE(newSpace->size(), QSize(24, 24));
}

void TestConsoleView::fontSizeGrowsTreeAndTabs()
{
    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    auto measure = [](ConsoleView& view, double& tree, double& tabs) {
        QTreeWidget* treeWidget = consoleTree(view);
        auto* tabBar = view.findChild<QTabBar*>();
        QVERIFY(treeWidget && tabBar);
        tree = treeWidget->font().pointSizeF();
        tabs = tabBar->font().pointSizeF();
    };

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    double treeSmall = 0;
    double tabsSmall = 0;
    measure(view, treeSmall, tabsSmall);

    theme::setFontSize(theme::FontSize::Large);
    double treeLarge = 0;
    double tabsLarge = 0;
    measure(view, treeLarge, tabsLarge);
    QVERIFY2(treeLarge > treeSmall, qPrintable(QStringLiteral("tree %1 -> %2").arg(treeSmall).arg(treeLarge)));
    QVERIFY2(tabsLarge > tabsSmall, qPrintable(QStringLiteral("tabs %1 -> %2").arg(tabsSmall).arg(tabsLarge)));
    theme::setFontSize(theme::FontSize::Small);

    theme::setFontSize(theme::FontSize::Large);
    ConsoleView opened;
    opened.setAttachEnabled(false);
    opened.setSnapshot(makeSnapshot());
    opened.resize(1200, 700);
    opened.show();
    QVERIFY(QTest::qWaitForWindowExposed(&opened));
    double treeOpened = 0;
    double tabsOpened = 0;
    measure(opened, treeOpened, tabsOpened);
    QVERIFY2(treeOpened > treeSmall, qPrintable(QStringLiteral("opened tree %1 vs small %2").arg(treeOpened).arg(treeSmall)));
    QVERIFY2(tabsOpened > tabsSmall, qPrintable(QStringLiteral("opened tabs %1 vs small %2").arg(tabsOpened).arg(tabsSmall)));
}

void TestConsoleView::screenshotsFontSizes()
{
    const QString dir = qEnvironmentVariable("BELKA_SCREENSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("BELKA_SCREENSHOT_DIR não definido");

    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    ConsoleView view;
    view.setAttachEnabled(false);
    view.setSnapshot(makeSnapshot());
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QList<QPair<theme::FontSize, QString>> sizes{
        {theme::FontSize::Small, QStringLiteral("pequena")},
        {theme::FontSize::Large, QStringLiteral("grande")}};
    for (const auto& [size, name] : sizes) {
        theme::setFontSize(size);
        QTest::qWait(50);
        QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("225-console-fonte-%1.png").arg(name))));
    }
}

QTEST_MAIN(TestConsoleView)
#include "tst_consoleview.moc"
