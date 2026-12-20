#include "app/agentinstructions.h"
#include "app/gittoolview.h"
#include "theme/theme.h"
#include "diff/sidebysidediffview.h"
#include "diff/unifieddiffview.h"
#include "comboprobe.h"

#include <QAbstractItemModel>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QGuiApplication>
#include <QFile>
#include <QIODevice>
#include <QLabel>
#include <QMenu>
#include <QProcess>
#include <QSignalSpy>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>

using belka::app::GitToolView;
using belka::app::ReviewTarget;
using belka::diff::SideBySideDiffView;
using belka::diff::UnifiedDiffView;

namespace theme = belka::theme;

namespace {

QList<QWidget*> targetRows(const GitToolView& view)
{
    return view.findChildren<QWidget*>(QStringLiteral("worktreeRow"));
}

bool isCurrentRow(const QWidget* row)
{
    return row->property("current").toBool();
}

void runGit(const QString& dir, const QStringList& args)
{
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start(QStringLiteral("git"),
              QStringList{"-c", "user.name=Test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false"} + args);
    QVERIFY(git.waitForStarted());
    QVERIFY(git.waitForFinished());
    QVERIFY2(git.exitStatus() == QProcess::NormalExit && git.exitCode() == 0, git.readAllStandardError().constData());
}

void writeFile(const QString& path, const QByteArray& content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(content), qint64(content.size()));
}

void commit(const QString& dir, const QString& message)
{
    runGit(dir, {"add", "-A"});
    runGit(dir, {"commit", "-m", message});
}

void waitLoaded(GitToolView& view)
{
    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QVERIFY(tree != nullptr);
    QTRY_VERIFY(tree->topLevelItemCount() == 0 || tree->topLevelItem(0)->flags() != Qt::NoItemFlags);
}

void makeTreeRepo(const QString& dir)
{
    runGit(dir, {"init", "-b", "main"});
    writeFile(dir + "/base.txt", "base\n");
    commit(dir, "initial");
    runGit(dir, {"checkout", "-b", "feature"});
    QVERIFY(QDir().mkpath(dir + "/a/b/c"));
    writeFile(dir + "/a/b/c/x.cpp", "int x;\n");
    writeFile(dir + "/a/b/c/y.cpp", "int y;\n");
    writeFile(dir + "/a/z.md", "# z\n");
    commit(dir, "tree");
}

void makeReviewRepo(const QString& dir)
{
    runGit(dir, {"init", "-b", "main"});
    writeFile(dir + "/a.txt", "1\n2\n3\n");
    commit(dir, "initial");
    runGit(dir, {"checkout", "-b", "feature"});
    writeFile(dir + "/a.txt", "1\nTWO\n3\n");
    commit(dir, "change a");
    writeFile(dir + "/b.txt", "new\n");
}

void setFileViewSetting(const QString& value)
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.setValue(QStringLiteral("git/fileView"), value);
}

}

class TstGitToolView : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_repo;
    QTemporaryDir m_plain;
    QTemporaryDir m_settingsDir;
    QString m_path;
    QString m_plainPath;

    static QPushButton* button(GitToolView& view, const char* name);
    static int rowCount(const QTreeWidget* tree);

private slots:
    void initTestCase();
    void showsFirstFileOfTarget();
    void promptAgentSendsOnlyToIdleAgent();
    void copyPromptPutsTextInClipboard();
void promptAgentComboIsDark();
    void showsSideBySideDiff();
    void onlyVisibleDiffViewIsMounted();
    void navigatesFilesWithoutWrapping();
    void reviewedStateSurvivesTargetSwitch();
    void unknownBaseShowsEmptyList();
    void lastTargetWinsWhenSwitchingQuickly();
    void agentSelectorListsEveryTarget();
    void emptyTargetsAskForWorktree();
    void unsupportedSaysServerIsNeeded();
    void removeButtonAsksToClearWorktree();
    void addActionInMenuAsksForWorktree();
    void agentSelectorShowsBranchAndChangeCount();
    void menuRowsShareWidthAndMargin();
    void removeButtonReservesSpace();
    void agentSelectorSwitchesTarget();
    void panelWidthComesFromSettings();
    void groupsChangesByFolderInTreeMode();
    void treeNavigationSkipsFolders();
    void flatModeShowsOneRowPerFile();
    void viewButtonsSwitchBetweenTreeAndFlat();
    void rootCheckMarksAllFiles();
    void backButtonReturnsToConsole();
    void escapeReturnsToConsole();
    void refreshDropsCommittedFile();
    void refreshKeepsTreeWhenNothingChanged();
    void closeButtonClosesOpenFile();
    void refreshKeepsClosedFileClosed();
    void clickingFileAfterCloseOpensIt();
    void ctrlF4ClosesOpenFile();
    void fontSizeScalesToolbarAndFonts();
    void screenshotsFontSizes();
};

QPushButton* TstGitToolView::button(GitToolView& view, const char* name)
{
    return view.findChild<QPushButton*>(QString::fromLatin1(name));
}

int TstGitToolView::rowCount(const QTreeWidget* tree)
{
    return tree->topLevelItemCount() == 0 ? 0 : tree->topLevelItem(0)->childCount();
}

void TstGitToolView::initTestCase()
{
    QVERIFY(m_repo.isValid());
    QVERIFY(m_plain.isValid());
    QVERIFY(m_settingsDir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    m_path = m_repo.path();
    m_plainPath = m_plain.path();

    runGit(m_path, {"init", "-b", "main"});
    writeFile(m_path + "/a.txt", "1\n2\n3\n");
    writeFile(m_path + "/gone.txt", "x\n");
    commit(m_path, "initial");

    runGit(m_path, {"checkout", "-b", "feature"});
    writeFile(m_path + "/a.txt", "1\nTWO\n3\n");
    commit(m_path, "change a");

    writeFile(m_path + "/b.txt", "new\n");
    commit(m_path, "add b");

    QVERIFY(QFile::remove(m_path + "/gone.txt"));
    commit(m_path, "remove gone");

    writeFile(m_path + "/c.txt", "dirty\n");
    QFile a(m_path + "/a.txt");
    QVERIFY(a.open(QIODevice::Append));
    QCOMPARE(a.write("4\n"), qint64(2));
}

void TstGitToolView::promptAgentSendsOnlyToIdleAgent()
{
    GitToolView view;
    view.setPromptAgents({{QStringLiteral("w1:p1"), QStringLiteral("alpha"), false},
                          {QStringLiteral("w1:p2"), QStringLiteral("beta"), true}});
    auto* box = view.findChild<QComboBox*>(QStringLiteral("gitPromptAgent"));
    auto* send = view.findChild<QPushButton*>(QStringLiteral("sendPrompt"));
    QVERIFY(box);
    QVERIFY(send);
    QSignalSpy spy(&view, &GitToolView::setWorktreePromptRequested);

    QVERIFY(send->isEnabled());
    send->click();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toString(), QStringLiteral("w1:p1"));

    box->setCurrentIndex(1);
    QVERIFY(!send->isEnabled());
    send->click();
    QCOMPARE(spy.count(), 1);
}

void TstGitToolView::promptAgentComboIsDark()
{
    theme::setAccent(theme::Accent::Yellow);
    GitToolView view;
    view.resize(900, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setPromptAgents({{QStringLiteral("w1:p1"), QStringLiteral("alpha"), false},
                          {QStringLiteral("w1:p2"), QStringLiteral("beta"), false}});
    auto* box = view.findChild<QComboBox*>(QStringLiteral("gitPromptAgent"));
    QVERIFY(box);
    QVERIFY(box->isVisible());
    box->setCurrentIndex(0);
    QVERIFY(nearColor(comboFieldColor(box), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(box, 1), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(box, 0), theme::accent()));
}

void TstGitToolView::copyPromptPutsTextInClipboard()
{
    GitToolView view;
    auto* copy = view.findChild<QPushButton*>(QStringLiteral("copyPrompt"));
    QVERIFY(copy);
    copy->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), belka::app::agentinstructions::promptText());
}

void TstGitToolView::showsFirstFileOfTarget()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));
    QTRY_COMPARE(view.fileCount(), 4);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a.txt"));
}

void TstGitToolView::showsSideBySideDiff()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    const auto* side = view.findChild<SideBySideDiffView*>();
    QVERIFY(side != nullptr);
    QTRY_VERIFY(side->chunkCount() >= 1);
}

void TstGitToolView::onlyVisibleDiffViewIsMounted()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    auto* side = view.findChild<SideBySideDiffView*>();
    auto* unified = view.findChild<UnifiedDiffView*>();
    QVERIFY(side != nullptr && unified != nullptr);
    QTRY_VERIFY(side->chunkCount() >= 1);
    QCOMPARE(unified->chunkCount(), 0);

    button(view, "unifiedButton")->click();
    QTRY_VERIFY(unified->chunkCount() >= 1);
    QCOMPARE(unified->currentChunk(), 0);

    button(view, "sideButton")->click();
    QCOMPARE(side->chunkCount(), unified->chunkCount());
}

void TstGitToolView::navigatesFilesWithoutWrapping()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    QPushButton* next = button(view, "nextFileButton");
    QVERIFY(next != nullptr);
    waitLoaded(view);

    next->click();
    next->click();
    next->click();
    QCOMPARE(view.currentFile(), QStringLiteral("gone.txt"));
    QVERIFY(!next->isEnabled());

    next->click();
    QCOMPARE(view.currentFile(), QStringLiteral("gone.txt"));
}

void TstGitToolView::reviewedStateSurvivesTargetSwitch()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"},
                     ReviewTarget{"w1:p2", "beta", m_plainPath, "main"}});
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));
    waitLoaded(view);

    view.showTarget(QStringLiteral("w1:p1"));
    waitLoaded(view);
    button(view, "nextFileButton")->click();
    button(view, "nextFileButton")->click();
    button(view, "nextFileButton")->click();
    QCOMPARE(view.currentFile(), QStringLiteral("gone.txt"));

    button(view, "markReviewedButton")->click();
    QCOMPARE(view.reviewedCount(), 1);

    view.showTarget(QStringLiteral("w1:p2"));
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p2"));
    waitLoaded(view);
    QCOMPARE(view.fileCount(), 0);
    QVERIFY(view.currentFile().isEmpty());

    view.showTarget(QStringLiteral("w1:p1"));
    waitLoaded(view);
    QCOMPARE(view.reviewedCount(), 1);
}

void TstGitToolView::unknownBaseShowsEmptyList()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p3", "gamma", m_path, "nao-existe"}});
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p3"));
    waitLoaded(view);
    QCOMPARE(view.fileCount(), 0);
    QCOMPARE(view.reviewedCount(), 0);
}

void TstGitToolView::lastTargetWinsWhenSwitchingQuickly()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"},
                     ReviewTarget{"w1:p2", "beta", m_plainPath, "main"}});
    view.showTarget(QStringLiteral("w1:p2"));
    view.showTarget(QStringLiteral("w1:p1"));
    waitLoaded(view);
    QTest::qWait(300);
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p1"));
    QCOMPARE(view.fileCount(), 4);

    view.showTarget(QStringLiteral("w1:p1"));
    view.showTarget(QStringLiteral("w1:p2"));
    waitLoaded(view);
    QTest::qWait(300);
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p2"));
    QCOMPARE(view.fileCount(), 0);
}

void TstGitToolView::emptyTargetsAskForWorktree()
{
    GitToolView view;
    view.setTargets({});
    auto* page = view.findChild<QWidget*>(QStringLiteral("gitEmpty"));
    QVERIFY(page != nullptr);
    auto* stack = qobject_cast<QStackedWidget*>(page->parentWidget());
    QVERIFY(stack != nullptr);
    QCOMPARE(stack->currentWidget(), page);
    bool titleShown = false;
    bool commandShown = false;
    for (const QLabel* label : page->findChildren<QLabel*>()) {
        titleShown = titleShown || label->text() == QStringLiteral("No agent has reported the worktree it is working in.");
        commandShown = commandShown || label->text() == QStringLiteral("Ask the agent: set_worktree(\"<worktree path>\")");
    }
    QVERIFY(titleShown);
    QVERIFY(commandShown);
    QSignalSpy added(&view, &GitToolView::addWorktreeRequested);
    view.findChild<QPushButton*>(QStringLiteral("addWorktree"))->click();
    QCOMPARE(added.count(), 1);
}

void TstGitToolView::unsupportedSaysServerIsNeeded()
{
    GitToolView view;
    view.setUnsupported(true);
    auto* page = view.findChild<QWidget*>(QStringLiteral("gitEmpty"));
    QVERIFY(page != nullptr);
    bool serverShown = false;
    for (const QLabel* label : page->findChildren<QLabel*>())
        serverShown = serverShown || label->text() == QStringLiteral("Review needs the Belka server.");
    QVERIFY(serverShown);
    QVERIFY(view.findChild<QPushButton*>(QStringLiteral("addWorktree"))->isHidden());
    QVERIFY(view.findChild<QToolButton*>(QStringLiteral("agentSelector")) != nullptr);
}

void TstGitToolView::removeButtonAsksToClearWorktree()
{
    GitToolView view;
    view.setTargets({ReviewTarget{m_path, "alpha", m_path, "main"},
                     ReviewTarget{m_plainPath, "beta", m_plainPath, "main"}});
    QSignalSpy cleared(&view, &GitToolView::clearWorktreeRequested);
    const auto removes = view.findChildren<QToolButton*>(QStringLiteral("worktreeRemove"));
    QCOMPARE(removes.size(), 2);
    removes.at(1)->click();
    QCOMPARE(cleared.count(), 1);
    QCOMPARE(cleared.takeFirst().at(0).toString(), m_plainPath);
}

void TstGitToolView::addActionInMenuAsksForWorktree()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    auto* add = view.findChild<QWidget*>(QStringLiteral("worktreeAdd"));
    QVERIFY(add != nullptr);
    QSignalSpy added(&view, &GitToolView::addWorktreeRequested);
    QTest::mouseClick(add, Qt::LeftButton);
    QCOMPARE(added.count(), 1);
}

void TstGitToolView::menuRowsShareWidthAndMargin()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"},
                     ReviewTarget{"w1:p2", "beta", m_plainPath, "main"}});
    auto* add = view.findChild<QWidget*>(QStringLiteral("worktreeAdd"));
    QVERIFY(add != nullptr);
    QList<QWidget*> all = targetRows(view);
    all.append(add);
    QCOMPARE(all.size(), 3);
    for (const QWidget* row : all) {
        QCOMPARE(row->width(), all.first()->width());
        QCOMPARE(row->height(), belka::theme::px(28));
    }
    const QWidget* firstRow = all.first();
    const QLabel* firstName = firstRow->findChild<QLabel*>(QStringLiteral("worktreeName"));
    QVERIFY(firstName != nullptr);
    for (const QWidget* row : all) {
        QCOMPARE(row->findChild<QLabel*>(QStringLiteral("worktreeMarker"))->geometry().x(),
                 firstRow->findChild<QLabel*>(QStringLiteral("worktreeMarker"))->geometry().x());
    }
}

void TstGitToolView::removeButtonReservesSpace()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    auto* row = targetRows(view).first();
    const int height = row->height();
    auto* remove = row->findChild<QToolButton*>(QStringLiteral("worktreeRemove"));
    QVERIFY(remove != nullptr);
    QVERIFY(remove->sizePolicy().retainSizeWhenHidden());
    QCOMPARE(row->height(), height);
}

void TstGitToolView::agentSelectorListsEveryTarget()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"},
                     ReviewTarget{"w1:p2", "beta", m_plainPath, "main"}});
    auto* selector = view.findChild<QToolButton*>(QStringLiteral("agentSelector"));
    QVERIFY(selector != nullptr);
    QVERIFY(selector->menu() != nullptr);
    const auto rows = targetRows(view);
    QCOMPARE(rows.size(), 2);
    QVERIFY(isCurrentRow(rows.at(0)));
    QVERIFY(!isCurrentRow(rows.at(1)));

    bool countShown = false;
    for (const QLabel* label : view.findChildren<QLabel*>())
        countShown = countShown || label->text() == QStringLiteral("2 agent(s)");
    QVERIFY(countShown);
}

void TstGitToolView::agentSelectorShowsBranchAndChangeCount()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "t1 / RepoA", m_path, "main", "feat/x", 2},
                     ReviewTarget{"w1:p2", "t2 / RepoB", m_plainPath, "main", "main", 0}});
    auto* selector = view.findChild<QToolButton*>(QStringLiteral("agentSelector"));
    QVERIFY(selector != nullptr);
    const auto rows = targetRows(view);
    QCOMPARE(rows.size(), 2);
    QCOMPARE(rows.at(0)->findChild<QLabel*>(QStringLiteral("worktreeName"))->text(), QStringLiteral("t1 / RepoA"));
    QCOMPARE(rows.at(1)->findChild<QLabel*>(QStringLiteral("worktreeName"))->text(), QStringLiteral("t2 / RepoB"));
}

void TstGitToolView::agentSelectorSwitchesTarget()
{
    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"},
                     ReviewTarget{"w1:p2", "beta", m_plainPath, "main"}});
    waitLoaded(view);
    auto* selector = view.findChild<QToolButton*>(QStringLiteral("agentSelector"));
    QVERIFY(selector != nullptr);

    const auto rows = targetRows(view);
    QTest::mouseClick(rows.at(1), Qt::LeftButton);
    QCOMPARE(view.currentPaneId(), QStringLiteral("w1:p2"));
    QTRY_VERIFY(view.fileCount() == 0);
    QVERIFY(isCurrentRow(targetRows(view).at(1)));
    QVERIFY(!isCurrentRow(targetRows(view).at(0)));
}

void TstGitToolView::panelWidthComesFromSettings()
{
    {
        QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
        settings.setValue(QStringLiteral("git/panelWidth"), 400);
    }
    GitToolView view;
    view.resize(1200, 500);
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    const auto* splitter = view.findChild<QSplitter*>();
    QVERIFY(splitter != nullptr);
    QCOMPARE(splitter->sizes().first(), 400);
}

void TstGitToolView::groupsChangesByFolderInTreeMode()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QVERIFY(tree != nullptr);
    QTRY_COMPARE(tree->topLevelItemCount(), 1);
    QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("Changes"));
    QCOMPARE(tree->topLevelItem(0)->childCount(), 1);

    QTreeWidgetItem* a = tree->topLevelItem(0)->child(0);
    QCOMPARE(a->text(0), QStringLiteral("a"));
    QVERIFY(a->isExpanded());
    QCOMPARE(a->childCount(), 2);
    QTreeWidgetItem* bc = a->child(0);
    QCOMPARE(bc->text(0), QStringLiteral("b/c"));
    QCOMPARE(bc->childCount(), 2);
    QCOMPARE(bc->child(0)->data(0, Qt::UserRole).toString(), QStringLiteral("a/b/c/x.cpp"));
    QCOMPARE(bc->child(1)->data(0, Qt::UserRole).toString(), QStringLiteral("a/b/c/y.cpp"));
    QCOMPARE(a->child(1)->data(0, Qt::UserRole).toString(), QStringLiteral("a/z.md"));
    QCOMPARE(view.fileCount(), 3);
}

void TstGitToolView::treeNavigationSkipsFolders()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));

    QPushButton* next = button(view, "nextFileButton");
    next->click();
    QCOMPARE(view.currentFile(), QStringLiteral("a/b/c/y.cpp"));
    next->click();
    QCOMPARE(view.currentFile(), QStringLiteral("a/z.md"));
    QVERIFY(!next->isEnabled());
}

void TstGitToolView::flatModeShowsOneRowPerFile()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("flat"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QVERIFY(tree != nullptr);
    QTRY_COMPARE(rowCount(tree), 3);
    QCOMPARE(view.fileCount(), 3);
    QVERIFY(button(view, "flatViewButton")->isChecked());
    setFileViewSetting(QStringLiteral("tree"));
}

void TstGitToolView::viewButtonsSwitchBetweenTreeAndFlat()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QVERIFY(tree != nullptr);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));
    QCOMPARE(rowCount(tree), 1);

    button(view, "flatViewButton")->click();
    QCOMPARE(rowCount(tree), 3);
    QCOMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));
    {
        QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
        QCOMPARE(settings.value(QStringLiteral("git/fileView")).toString(), QStringLiteral("flat"));
    }

    button(view, "treeViewButton")->click();
    QCOMPARE(rowCount(tree), 1);
    QCOMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    QCOMPARE(settings.value(QStringLiteral("git/fileView")).toString(), QStringLiteral("tree"));
}

void TstGitToolView::rootCheckMarksAllFiles()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QVERIFY(tree != nullptr);
    QTRY_COMPARE(view.fileCount(), 3);
    QTreeWidgetItem* root = tree->topLevelItem(0);

    root->setCheckState(0, Qt::Checked);
    QCOMPARE(view.reviewedCount(), 3);
    QCOMPARE(root->checkState(0), Qt::Checked);

    root->setCheckState(0, Qt::Unchecked);
    QCOMPARE(view.reviewedCount(), 0);
    QCOMPARE(root->checkState(0), Qt::Unchecked);

    button(view, "markReviewedButton")->click();
    QCOMPARE(view.reviewedCount(), 1);
    QCOMPARE(root->checkState(0), Qt::PartiallyChecked);
    setFileViewSetting(QStringLiteral("tree"));
}

void TstGitToolView::backButtonReturnsToConsole()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));

    auto* back = view.findChild<QToolButton*>(QStringLiteral("backToConsoleButton"));
    QVERIFY(back != nullptr);
    QCOMPARE(back->toolTip(), QStringLiteral("Back to the agent's terminal (Esc)"));
    QSignalSpy spy(&view, &GitToolView::backToConsoleRequested);
    back->click();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toString(), QStringLiteral("w1:p1"));
}

void TstGitToolView::escapeReturnsToConsole()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QSignalSpy spy(&view, &GitToolView::backToConsoleRequested);
    QTest::keyClick(&view, Qt::Key_Escape);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toString(), QStringLiteral("w1:p1"));
}

void TstGitToolView::fontSizeScalesToolbarAndFonts()
{
    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    struct Measure {
        QSize treeButton;
        QSize sideButton;
        QSize closeButton;
        QSize backIcon;
        int tabHeight = 0;
        int panelMin = 0;
        double treeFont = 0;
        double tabFont = 0;
    };
    auto measure = [](GitToolView& view) {
        Measure m;
        m.treeButton = view.findChild<QPushButton*>(QStringLiteral("treeViewButton"))->size();
        m.sideButton = view.findChild<QPushButton*>(QStringLiteral("sideButton"))->size();
        m.closeButton = view.findChild<QPushButton*>(QStringLiteral("closeFileButton"))->size();
        m.backIcon = view.findChild<QToolButton*>(QStringLiteral("backToConsoleButton"))->iconSize();
        m.tabHeight = view.findChild<QLabel*>(QStringLiteral("gitTab"))->height();
        m.panelMin = view.findChild<QSplitter*>()->widget(0)->minimumWidth();
        m.treeFont = view.findChild<QTreeWidget*>()->font().pointSizeF();
        m.tabFont = view.findChild<QLabel*>(QStringLiteral("gitTab"))->font().pointSizeF();
        return m;
    };
    auto expectLarge = [](const Measure& m) {
        QCOMPARE(m.treeButton, QSize(theme::px(24), theme::px(24)));
        QCOMPARE(m.sideButton, QSize(theme::px(26), theme::px(22)));
        QCOMPARE(m.closeButton, QSize(theme::px(22), theme::px(22)));
        QCOMPARE(m.backIcon, QSize(theme::px(14), theme::px(14)));
        QCOMPARE(m.tabHeight, theme::px(26));
        QCOMPARE(m.panelMin, theme::px(220));
    };

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const Measure small = measure(view);
    QCOMPARE(small.treeButton, QSize(24, 24));
    QCOMPARE(small.sideButton, QSize(26, 22));

    theme::setFontSize(theme::FontSize::Large);
    QTRY_COMPARE(measure(view).sideButton, QSize(theme::px(26), theme::px(22)));
    const Measure large = measure(view);
    expectLarge(large);
    QVERIFY2(large.treeFont > small.treeFont, qPrintable(QStringLiteral("tree font %1 -> %2").arg(small.treeFont).arg(large.treeFont)));
    QVERIFY2(large.tabFont > small.tabFont, qPrintable(QStringLiteral("tab font %1 -> %2").arg(small.tabFont).arg(large.tabFont)));
    theme::setFontSize(theme::FontSize::Small);
    QTRY_COMPARE(measure(view).sideButton, QSize(26, 22));

    theme::setFontSize(theme::FontSize::Large);
    GitToolView opened;
    opened.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    opened.resize(1200, 700);
    opened.show();
    QVERIFY(QTest::qWaitForWindowExposed(&opened));
    const Measure openedLarge = measure(opened);
    expectLarge(openedLarge);
    QVERIFY2(openedLarge.treeFont > small.treeFont, qPrintable(QStringLiteral("opened tree font %1 vs small %2").arg(openedLarge.treeFont).arg(small.treeFont)));
    QVERIFY2(openedLarge.tabFont > small.tabFont, qPrintable(QStringLiteral("opened tab font %1 vs small %2").arg(openedLarge.tabFont).arg(small.tabFont)));
}

void TstGitToolView::screenshotsFontSizes()
{
    const QString dir = qEnvironmentVariable("BELKA_SCREENSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("BELKA_SCREENSHOT_DIR não definido");

    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", m_path, "main"}});
    view.resize(1200, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QList<QPair<theme::FontSize, QString>> sizes{
        {theme::FontSize::Small, QStringLiteral("pequena")},
        {theme::FontSize::Large, QStringLiteral("grande")}};
    for (const auto& [size, name] : sizes) {
        theme::setFontSize(size);
        QTest::qWait(50);
        QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("225-git-fonte-%1.png").arg(name))));
    }
}

QTEST_MAIN(TstGitToolView)
#include "tst_gittoolview.moc"

void TstGitToolView::refreshDropsCommittedFile()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    const QString dir = repo.path();
    makeReviewRepo(dir);

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "gamma", dir, "main"}});
    QTRY_COMPARE(view.fileCount(), 2);
    QCOMPARE(view.currentFile(), QStringLiteral("a.txt"));

    runGit(dir, {"checkout", "main", "--", "a.txt"});
    commit(dir, "revert a");

    view.refresh();
    QTRY_COMPARE(view.fileCount(), 1);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("b.txt"));
}

void TstGitToolView::refreshKeepsTreeWhenNothingChanged()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    const QString dir = repo.path();
    makeReviewRepo(dir);

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "gamma", dir, "main"}});
    QTRY_COMPARE(view.fileCount(), 2);
    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QVERIFY(tree != nullptr);
    QSignalSpy removed(tree->model(), &QAbstractItemModel::rowsRemoved);
    QSignalSpy reset(tree->model(), &QAbstractItemModel::modelReset);
    QSignalSpy inserted(tree->model(), &QAbstractItemModel::rowsInserted);

    view.refresh();
    QTest::qWait(500);
    QCOMPARE(view.currentFile(), QStringLiteral("a.txt"));
    QCOMPARE(removed.count(), 0);
    QCOMPARE(reset.count(), 0);
    QCOMPARE(inserted.count(), 0);
}

void TstGitToolView::closeButtonClosesOpenFile()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));

    auto* close = view.findChild<QPushButton*>(QStringLiteral("closeFileButton"));
    QVERIFY(close != nullptr);
    QVERIFY(!close->isHidden());
    close->click();

    QVERIFY(view.currentFile().isEmpty());
    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QVERIFY(tree->currentItem() == nullptr);
    QVERIFY(tree->selectedItems().isEmpty());
    QVERIFY(close->isHidden());
    QCOMPARE(view.findChild<QLabel*>(QStringLiteral("gitTab"))->text(), QStringLiteral("Review"));
    QCOMPARE(view.findChild<QLabel*>(QStringLiteral("gitMessage"))->text(),
             QStringLiteral("Select a file to see the diff"));
}

void TstGitToolView::refreshKeepsClosedFileClosed()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));
    view.findChild<QPushButton*>(QStringLiteral("closeFileButton"))->click();

    writeFile(repo.path() + "/novo.txt", "novo\n");
    view.refresh();
    QTRY_COMPARE(view.fileCount(), 4);
    QVERIFY(view.currentFile().isEmpty());
    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QVERIFY(tree->currentItem() == nullptr);
    QVERIFY(view.findChild<QPushButton*>(QStringLiteral("closeFileButton"))->isHidden());
}

void TstGitToolView::clickingFileAfterCloseOpensIt()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));
    auto* close = view.findChild<QPushButton*>(QStringLiteral("closeFileButton"));
    close->click();
    QVERIFY(close->isHidden());

    auto* tree = view.findChild<QTreeWidget*>(QStringLiteral("gitTree"));
    QList<QTreeWidgetItem*> found = tree->findItems(QStringLiteral("x.cpp"), Qt::MatchRecursive | Qt::MatchContains);
    QVERIFY(!found.isEmpty());
    tree->setCurrentItem(found.first());
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));
    QVERIFY(!close->isHidden());
}

void TstGitToolView::ctrlF4ClosesOpenFile()
{
    QTemporaryDir repo;
    QVERIFY(repo.isValid());
    makeTreeRepo(repo.path());
    setFileViewSetting(QStringLiteral("tree"));

    GitToolView view;
    view.setTargets({ReviewTarget{"w1:p1", "alpha", repo.path(), "main"}});
    waitLoaded(view);
    QTRY_COMPARE(view.currentFile(), QStringLiteral("a/b/c/x.cpp"));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTest::keyClick(&view, Qt::Key_F4, Qt::ControlModifier);
    QVERIFY(view.currentFile().isEmpty());
    QVERIFY(view.findChild<QPushButton*>(QStringLiteral("closeFileButton"))->isHidden());
}
