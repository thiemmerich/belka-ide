#include "app/consoleview.h"
#include "app/gittoolview.h"
#include "app/mainwindow.h"
#include "backend/agentbackend.h"

#include <QLabel>
#include <QMenu>
#include <QPair>
#include <QProcess>
#include <QSettings>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

using belka::app::ConsoleView;
using belka::app::GitToolView;
using belka::app::MainWindow;
using belka::backend::AgentBackend;
using belka::herdr::Agent;
using belka::herdr::Snapshot;
using belka::herdr::Workspace;
using belka::protocol::AgentWorktree;

namespace {

class FakeWorktreeBackend : public AgentBackend {
    Q_OBJECT

public:
    explicit FakeWorktreeBackend(bool supported) : m_supported(supported)
    {
        Workspace space;
        space.id = QStringLiteral("w1");
        space.label = QStringLiteral("space");
        m_snapshot.workspaces.append(space);
        m_snapshot.agents.append(agent(QStringLiteral("w1:p1"), QStringLiteral("alpha")));
        m_snapshot.agents.append(agent(QStringLiteral("w1:p2"), QStringLiteral("beta")));
    }

    QString name() const override { return QStringLiteral("fake"); }
    void start() override {}
    bool isConnected() const override { return true; }
    const Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }
    void createSpace(const QString&, const QString&, belka::backend::Done) override {}
    void renameSpace(const QString&, const QString&, belka::backend::Done) override {}
    void createTerminal(const QString&, const QString&, const QString&, const QString&,
                        belka::backend::Done) override {}
    void renameTerminal(const QString&, const QString&, belka::backend::Done) override {}
    void prompt(const QString&, const QString&, belka::backend::Done) override {}

    bool supportsAgentWorktrees() const override { return m_supported; }

    void listAgentWorktrees(const QString& spaceId, belka::backend::WorktreesDone done) override
    {
        ++listCalls;
        done(true, m_worktrees.value(spaceId), {});
    }

    void setAgentWorktree(const QString& terminalId, const QString& path, const QString&,
                          belka::backend::WorktreesDone done) override
    {
        setCalls.append({terminalId, path});
        done(true, {}, {});
    }

    void clearAgentWorktree(const QString& terminalId, const QString& path,
                            belka::backend::WorktreesDone done) override
    {
        clearCalls.append({terminalId, path});
        done(true, {}, {});
    }

    void setWorktrees(const QString& spaceId, const QList<AgentWorktree>& worktrees)
    {
        m_worktrees.insert(spaceId, worktrees);
        emit agentWorktreesChanged(spaceId);
    }

    void emitSnapshot() { emit snapshotChanged(); }

    int listCalls = 0;
    QList<QPair<QString, QString>> setCalls;
    QList<QPair<QString, QString>> clearCalls;

private:
    static Agent agent(const QString& paneId, const QString& title)
    {
        Agent result;
        result.paneId = paneId;
        result.workspaceId = QStringLiteral("w1");
        result.title = title;
        return result;
    }

    bool m_supported;
    Snapshot m_snapshot;
    QHash<QString, QList<AgentWorktree>> m_worktrees;
};

void runGit(const QString& dir, const QStringList& args)
{
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start(QStringLiteral("git"),
              QStringList{"-c", "user.name=Test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false"} + args);
    git.waitForFinished();
}

void makeRepoWithChanges(const QString& dir, int changedFiles)
{
    runGit(dir, {"init", "-b", "main"});
    for (int i = 0; i < changedFiles; ++i) {
        QFile file(dir + QStringLiteral("/arquivo%1.txt").arg(i));
        file.open(QIODevice::WriteOnly);
        file.write("linha original\n");
        file.close();
    }
    runGit(dir, {"add", "-A"});
    runGit(dir, {"commit", "-m", "inicial"});
    for (int i = 0; i < changedFiles; ++i) {
        QFile file(dir + QStringLiteral("/arquivo%1.txt").arg(i));
        file.open(QIODevice::WriteOnly | QIODevice::Append);
        file.write("linha nova\n");
    }
}

AgentWorktree worktree(const QString& terminalId, const QString& path)
{
    AgentWorktree result;
    result.terminalId = terminalId;
    result.spaceId = QStringLiteral("w1");
    result.path = path;
    return result;
}

}

class TstWorktreeView : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void targetsComeOnlyFromInformedWorktrees();
    void changedWorktreesReloadTheList();
    void emptySpaceShowsTheCommand();
    void removeButtonCallsTheBackend();
    void unsupportedBackendSaysServerIsNeeded();
    void screenshots();

private:
    void openSpace(MainWindow& window, FakeWorktreeBackend* backend);
    GitToolView* gitView(MainWindow& window) const;

    QTemporaryDir m_dir;
};

void TstWorktreeView::initTestCase()
{
    QVERIFY(m_dir.isValid());
    qputenv("XDG_RUNTIME_DIR", m_dir.path().toUtf8());
    qputenv("BELKA_DATA_DIR", m_dir.path().toUtf8());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
}

void TstWorktreeView::init()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.clear();
}

GitToolView* TstWorktreeView::gitView(MainWindow& window) const
{
    return window.findChild<GitToolView*>();
}

void TstWorktreeView::openSpace(MainWindow& window, FakeWorktreeBackend* backend)
{
    backend->emitSnapshot();
    auto* console = window.findChild<ConsoleView*>();
    QVERIFY(console != nullptr);
    console->selectWorkspace(QStringLiteral("w1"));
    QTRY_COMPARE(console->currentWorkspaceId(), QStringLiteral("w1"));
}

void TstWorktreeView::targetsComeOnlyFromInformedWorktrees()
{
    auto* backend = new FakeWorktreeBackend(true);
    backend->setWorktrees(QStringLiteral("w1"), {worktree(QStringLiteral("w1:p1"), QStringLiteral("/tmp/wt-a"))});
    MainWindow window(backend, nullptr);
    openSpace(window, backend);

    GitToolView* git = gitView(window);
    QVERIFY(git != nullptr);
    QTRY_COMPARE(git->currentPaneId(), QStringLiteral("/tmp/wt-a"));
    QCOMPARE(git->findChildren<QWidget*>(QStringLiteral("worktreeRow")).size(), 1);
}

void TstWorktreeView::changedWorktreesReloadTheList()
{
    auto* backend = new FakeWorktreeBackend(true);
    backend->setWorktrees(QStringLiteral("w1"), {worktree(QStringLiteral("w1:p1"), QStringLiteral("/tmp/wt-a"))});
    MainWindow window(backend, nullptr);
    openSpace(window, backend);
    GitToolView* git = gitView(window);
    QTRY_COMPARE(git->findChildren<QWidget*>(QStringLiteral("worktreeRow")).size(), 1);

    const int before = backend->listCalls;
    backend->setWorktrees(QStringLiteral("w1"), {worktree(QStringLiteral("w1:p1"), QStringLiteral("/tmp/wt-a")),
                                                 worktree(QStringLiteral("w1:p2"), QStringLiteral("/tmp/wt-b"))});
    QVERIFY(backend->listCalls > before);
    QTRY_COMPARE(git->findChildren<QWidget*>(QStringLiteral("worktreeRow")).size(), 2);
}

void TstWorktreeView::emptySpaceShowsTheCommand()
{
    auto* backend = new FakeWorktreeBackend(true);
    MainWindow window(backend, nullptr);
    openSpace(window, backend);

    GitToolView* git = gitView(window);
    auto* page = git->findChild<QWidget*>(QStringLiteral("gitEmpty"));
    QVERIFY(page != nullptr);
    auto* stack = qobject_cast<QStackedWidget*>(page->parentWidget());
    QVERIFY(stack != nullptr);
    QTRY_COMPARE(stack->currentWidget(), page);
}

void TstWorktreeView::removeButtonCallsTheBackend()
{
    auto* backend = new FakeWorktreeBackend(true);
    backend->setWorktrees(QStringLiteral("w1"), {worktree(QStringLiteral("w1:p1"), QStringLiteral("/tmp/wt-a"))});
    MainWindow window(backend, nullptr);
    openSpace(window, backend);
    GitToolView* git = gitView(window);
    QTRY_COMPARE(git->findChildren<QToolButton*>(QStringLiteral("worktreeRemove")).size(), 1);

    git->findChildren<QToolButton*>(QStringLiteral("worktreeRemove")).first()->click();
    QCOMPARE(backend->clearCalls.size(), 1);
    QVERIFY(backend->clearCalls.first() == qMakePair(QStringLiteral("w1:p1"), QStringLiteral("/tmp/wt-a")));
}

void TstWorktreeView::unsupportedBackendSaysServerIsNeeded()
{
    auto* backend = new FakeWorktreeBackend(false);
    MainWindow window(backend, nullptr);
    openSpace(window, backend);

    GitToolView* git = gitView(window);
    auto* page = git->findChild<QWidget*>(QStringLiteral("gitEmpty"));
    QVERIFY(page != nullptr);
    bool serverShown = false;
    for (const QLabel* label : page->findChildren<QLabel*>())
        serverShown = serverShown || label->text() == QStringLiteral("Review needs the Belka server.");
    QVERIFY(serverShown);
    QCOMPARE(backend->listCalls, 0);
}

void TstWorktreeView::screenshots()
{
    const QString dir = qEnvironmentVariable("BELKA_SCREENSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("BELKA_SCREENSHOT_DIR não definido");

    {
        auto* backend = new FakeWorktreeBackend(true);
        MainWindow window(backend, nullptr);
        window.resize(1280, 800);
        openSpace(window, backend);
        window.showTool(MainWindow::Tool::Git);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::qWait(200);
        QVERIFY(window.grab().save(QStringLiteral("%1/131-git-sem-worktree.png").arg(dir)));
    }

    QTemporaryDir repoA;
    QTemporaryDir repoB;
    QVERIFY(repoA.isValid() && repoB.isValid());
    makeRepoWithChanges(repoA.path(), 3);
    makeRepoWithChanges(repoB.path(), 1);

    auto* backend = new FakeWorktreeBackend(true);
    backend->setWorktrees(QStringLiteral("w1"), {worktree(QStringLiteral("w1:p1"), repoA.path()),
                                                 worktree(QStringLiteral("w1:p2"), repoB.path())});
    MainWindow window(backend, nullptr);
    window.resize(1280, 800);
    openSpace(window, backend);
    window.showTool(MainWindow::Tool::Git);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    GitToolView* git = gitView(window);
    QTRY_COMPARE(git->findChildren<QWidget*>(QStringLiteral("worktreeRow")).size(), 2);
    QTRY_VERIFY(git->fileCount() > 0);
    QTest::qWait(300);
    QVERIFY(window.grab().save(QStringLiteral("%1/131-git-duas-worktrees.png").arg(dir)));

    auto* selector = git->findChild<QToolButton*>(QStringLiteral("agentSelector"));
    QVERIFY(selector != nullptr && selector->menu() != nullptr);
    selector->menu()->popup(selector->mapToGlobal(QPoint(0, selector->height() + 2)));
    QTRY_VERIFY(selector->menu()->isVisible());
    QTest::qWait(200);
    QVERIFY(selector->menu()->grab().save(QStringLiteral("%1/139-git-target-menu.png").arg(dir)));
    selector->menu()->close();
}

QTEST_MAIN(TstWorktreeView)
#include "tst_worktreeview.moc"
