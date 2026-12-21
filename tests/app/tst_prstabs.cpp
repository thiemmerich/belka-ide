#include "app/prscommitsview.h"
#include "app/prsthreadsview.h"
#include "backend/agentbackend.h"
#include "model/modeltypes.h"
#include "protocol/protocol.h"

#include <QDir>
#include <QFile>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace belka::protocol;
using belka::app::PrsCommitsView;
using belka::app::PrsThreadsView;
namespace model = belka::model;

namespace {

class FakeThreadsBackend : public belka::backend::AgentBackend {
public:
    explicit FakeThreadsBackend(QObject* parent = nullptr) : AgentBackend(parent) {}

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

    bool supportsPullRequests() const override { return true; }

    void pullRequestThreads(const QString&, belka::backend::PullRequestThreadsDone done) override
    {
        done(threadsError.isEmpty(), threads, threadsError);
    }

    QList<PullRequestThread> threads;
    QString threadsError;

private:
    model::Snapshot m_snapshot;
};

PullRequest makePr(const QString& id = QStringLiteral("pr1"))
{
    PullRequest pr;
    pr.id = id;
    pr.headRef = QStringLiteral("feat/demo");
    pr.headOid = QStringLiteral("0000000000000000000000000000000000000000");
    pr.baseRef = QStringLiteral("main");
    pr.updatedAt = QStringLiteral("2026-12-20T10:00:00Z");
    return pr;
}

PullRequestThreadComment comment(const QString& author, const QString& body)
{
    PullRequestThreadComment c;
    c.author = author;
    c.body = body;
    c.createdAt = QStringLiteral("2026-12-20T10:00:00Z");
    return c;
}

PullRequestThread makeThread(const QString& path, int line, bool resolved = false, bool outdated = false)
{
    PullRequestThread t;
    t.path = path;
    t.line = line;
    t.originalLine = line;
    t.side = QStringLiteral("RIGHT");
    t.resolved = resolved;
    t.outdated = outdated;
    t.url = QStringLiteral("https://github.com/acme/demo-app/pull/1#discussion");
    t.comments << comment(QStringLiteral("octo"), QStringLiteral("Please rename this."));
    return t;
}

QList<QWidget*> cards(QWidget& root)
{
    return root.findChildren<QWidget*>(QStringLiteral("prComment"));
}

QStringList labelTexts(QWidget& root, const QString& objectName)
{
    QStringList texts;
    for (QLabel* label : root.findChildren<QLabel*>(objectName))
        texts << label->text();
    return texts;
}

QPushButton* buttonWithText(QWidget& root, const QString& text)
{
    for (QPushButton* button : root.findChildren<QPushButton*>()) {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

void runGit(const QString& dir, const QStringList& args)
{
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start(QStringLiteral("git"), args);
    git.waitForFinished();
    QCOMPARE(git.exitCode(), 0);
}

void commitFile(const QString& dir, const QString& file, const QString& text, const QString& message)
{
    QFile out(QDir(dir).filePath(file));
    QVERIFY(QDir().mkpath(QFileInfo(out).absolutePath()));
    QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
    out.write(text.toUtf8());
    out.close();
    runGit(dir, {QStringLiteral("add"), file});
    runGit(dir, {QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("-m"), message});
}

QString makeRepoWithTwoCommits(QTemporaryDir& tmp)
{
    const QString dir = tmp.path();
    runGit(dir, {QStringLiteral("init"), QStringLiteral("-q"), QStringLiteral("-b"), QStringLiteral("main")});
    runGit(dir, {QStringLiteral("config"), QStringLiteral("user.name"), QStringLiteral("Demo")});
    runGit(dir, {QStringLiteral("config"), QStringLiteral("user.email"), QStringLiteral("demo@example.com")});
    commitFile(dir, QStringLiteral("a.txt"), QStringLiteral("one\n"), QStringLiteral("base"));
    runGit(dir, {QStringLiteral("update-ref"), QStringLiteral("refs/remotes/origin/main"), QStringLiteral("HEAD")});
    runGit(dir, {QStringLiteral("checkout"), QStringLiteral("-q"), QStringLiteral("-b"), QStringLiteral("feat/demo")});
    commitFile(dir, QStringLiteral("src/app.cpp"), QStringLiteral("int a;\n"), QStringLiteral("first change"));
    commitFile(dir, QStringLiteral("src/app.cpp"), QStringLiteral("int a;\nint b;\n"), QStringLiteral("second change"));
    return dir;
}

}

class TstPrsTabs : public QObject {
    Q_OBJECT

private slots:
    void conversationsAreGroupedByFileWithUnresolvedCount()
    {
        FakeThreadsBackend backend;
        backend.threads = {makeThread(QStringLiteral("src/app.cpp"), 10),
                           makeThread(QStringLiteral("a.txt"), 3),
                           makeThread(QStringLiteral("a.txt"), 7, true)};

        PrsThreadsView view;
        view.setBackend(&backend);
        QSignalSpy counts(&view, &PrsThreadsView::countChanged);
        view.setPullRequest(makePr());
        QTRY_COMPARE(counts.count(), 2);
        QCOMPARE(counts.last().first().toInt(), 2);

        QCOMPARE(labelTexts(view, QStringLiteral("prFile")),
                 (QStringList{QStringLiteral("a.txt"), QStringLiteral("src/app.cpp")}));
        QCOMPARE(cards(view).size(), 2);
    }

    void resolvedConversationsStayCollapsedUntilAsked()
    {
        FakeThreadsBackend backend;
        backend.threads = {makeThread(QStringLiteral("a.txt"), 3),
                           makeThread(QStringLiteral("a.txt"), 7, true),
                           makeThread(QStringLiteral("a.txt"), 9, false, true)};

        PrsThreadsView view;
        view.setBackend(&backend);
        view.setPullRequest(makePr());
        QTRY_VERIFY(buttonWithText(view, QStringLiteral("Show 2 resolved/outdated")) != nullptr);
        QCOMPARE(cards(view).size(), 1);

        buttonWithText(view, QStringLiteral("Show 2 resolved/outdated"))->click();
        QTRY_COMPARE(cards(view).size(), 3);
        QVERIFY(buttonWithText(view, QStringLiteral("Hide resolved/outdated")) != nullptr);
    }

    void clickingALineOpensTheFileOnTheRightSide()
    {
        FakeThreadsBackend backend;
        backend.threads = {makeThread(QStringLiteral("src/app.cpp"), 10)};

        PrsThreadsView view;
        view.setBackend(&backend);
        QSignalSpy opened(&view, &PrsThreadsView::openFileRequested);
        view.setPullRequest(makePr());
        QTRY_VERIFY(buttonWithText(view, QStringLiteral("Line 10")) != nullptr);

        buttonWithText(view, QStringLiteral("Line 10"))->click();
        QCOMPARE(opened.count(), 1);
        QCOMPARE(opened.first().at(0).toString(), QStringLiteral("src/app.cpp"));
        QCOMPARE(opened.first().at(1).toInt(), 10);
    }

    void outdatedConversationHasNoLink()
    {
        FakeThreadsBackend backend;
        backend.threads = {makeThread(QStringLiteral("a.txt"), 3, false, true)};
        backend.threads.first().comments << comment(QStringLiteral("hubot"), QStringLiteral("Still here?"));

        PrsThreadsView view;
        view.setBackend(&backend);
        view.setPullRequest(makePr());
        QTRY_VERIFY(buttonWithText(view, QStringLiteral("Show 1 resolved/outdated")) != nullptr);
        buttonWithText(view, QStringLiteral("Show 1 resolved/outdated"))->click();
        QTRY_VERIFY(labelTexts(view, QStringLiteral("prAgo")).contains(QStringLiteral("outdated")));
        QVERIFY(!buttonWithText(view, QStringLiteral("Line 3")));
    }

    void errorFromGitHubIsShown()
    {
        FakeThreadsBackend backend;
        backend.threadsError = QStringLiteral("gh: not logged in");

        PrsThreadsView view;
        view.setBackend(&backend);
        QSignalSpy counts(&view, &PrsThreadsView::countChanged);
        view.setPullRequest(makePr());
        QTRY_VERIFY(labelTexts(view, QStringLiteral("prEmpty")).join(QLatin1Char('\n'))
                        .contains(QStringLiteral("gh: not logged in")));
        QCOMPARE(counts.last().first().toInt(), -1);
    }

    void commitsAreListedNewestFirst()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeRepoWithTwoCommits(tmp);

        PrsCommitsView view;
        QSignalSpy counts(&view, &PrsCommitsView::countChanged);
        view.setSource(makePr(), repo, QStringLiteral("No worktree"));
        QTRY_COMPARE(view.commitCount(), 2);
        QCOMPARE(counts.last().first().toInt(), 2);

        QStringList summaries;
        for (QLabel* label : view.findChildren<QLabel*>(QStringLiteral("prCommentBody")))
            summaries << label->text();
        QCOMPARE(summaries, (QStringList{QStringLiteral("second change"), QStringLiteral("first change")}));
    }

    void missingWorktreeShowsTheEmptyMessage()
    {
        PrsCommitsView view;
        QSignalSpy counts(&view, &PrsCommitsView::countChanged);
        view.setSource(makePr(), QString(), QStringLiteral("No worktree for this branch"));
        QCOMPARE(view.commitCount(), 0);
        QCOMPARE(counts.last().first().toInt(), -1);
        QVERIFY(labelTexts(view, QStringLiteral("prEmpty")).join(QLatin1Char('\n'))
                    .contains(QStringLiteral("No worktree for this branch")));
    }
};

QTEST_MAIN(TstPrsTabs)
#include "tst_prstabs.moc"
