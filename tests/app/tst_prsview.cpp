#include "app/prsfilesview.h"
#include "app/prsview.h"
#include "backend/agentbackend.h"
#include "model/modeltypes.h"
#include "protocol/protocol.h"
#include "review/reviewsession.h"
#include "theme/theme.h"

#include <QCheckBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QLabel>
#include <QList>
#include <QProcess>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using belka::app::PrsFilesView;
using belka::app::PrsView;
using belka::protocol::PullRequest;
namespace model = belka::model;

namespace {

PullRequest makePr(const QString& id, const QString& state, const QString& terminalId = QStringLiteral("p1"))
{
    PullRequest pr;
    pr.id = id;
    pr.spaceId = QStringLiteral("ws1");
    pr.terminalId = terminalId;
    pr.repo = QStringLiteral("acme/demo-app");
    pr.number = id.endsWith(QLatin1Char('2')) ? 2 : 1;
    pr.url = QStringLiteral("https://github.com/acme/demo-app/pull/%1").arg(pr.number);
    pr.title = QStringLiteral("Add demo feature %1").arg(id);
    pr.headRef = QStringLiteral("feat/demo");
    pr.baseRef = QStringLiteral("main");
    pr.state = state;
    pr.mergeable = QStringLiteral("yes");
    pr.checks = QStringLiteral("passing");
    pr.review = QStringLiteral("none");
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    pr.updatedAt = now;
    pr.syncedAt = now;
    return pr;
}

model::Agent makeAgent(const QString& paneId, const QString& title)
{
    model::Agent agent;
    agent.paneId = paneId;
    agent.workspaceId = QStringLiteral("ws1");
    agent.title = title;
    agent.agent = QStringLiteral("claude");
    agent.status = model::AgentStatus::Working;
    agent.cwd = QStringLiteral("/tmp/demo-space");
    return agent;
}

class FakePrBackend : public belka::backend::AgentBackend {
public:
    explicit FakePrBackend(QObject* parent = nullptr) : AgentBackend(parent) {}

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

    void pullRequestThreads(const QString& prId, belka::backend::PullRequestThreadsDone done) override
    {
        threadPrIds.append(prId);
        done(threadsError.isEmpty(), threads, threadsError);
    }

    void listPullRequests(const QString&, bool, belka::backend::PullRequestsDone done) override
    {
        done(true, prs, {});
    }

    void discoverPullRequests(const QString&, belka::backend::PullRequestCandidatesDone done) override
    {
        ++discoverCalls;
        if (!discoverError.isEmpty()) {
            done(false, {}, discoverError);
            return;
        }
        done(true, candidates, {});
    }

    void addPullRequest(const QString& spaceId, const QString& url, belka::backend::PullRequestDone done,
                        const QString& terminalId) override
    {
        addedUrls.append(url);
        addedTerminals.append(terminalId);
        PullRequest added = makePr(QStringLiteral("pr-added"), QStringLiteral("open"), QString());
        added.spaceId = spaceId;
        prs.append(added);
        done(true, added, {});
    }

    void markPullRequestSeen(const QString& prId, belka::backend::PullRequestDone done) override
    {
        seenIds.append(prId);
        done(true, findPr(prId), {});
    }

    void removePullRequest(const QString& prId, belka::backend::Done done) override
    {
        removedIds.append(prId);
        done(true, prId, {});
    }

    QList<PullRequest> prs;
    QList<belka::protocol::PullRequestCandidate> candidates;
    QList<belka::protocol::PullRequestThread> threads;
    QString threadsError;
    QStringList threadPrIds;
    QString discoverError;
    int discoverCalls = 0;
    QStringList addedTerminals;
    QStringList addedUrls;
    QStringList seenIds;
    QStringList removedIds;
    model::Snapshot m_snapshot;

private:
    PullRequest findPr(const QString& prId) const
    {
        for (const PullRequest& pr : prs) {
            if (pr.id == prId)
                return pr;
        }
        return {};
    }
};

int visibleRows(QWidget& root)
{
    int count = 0;
    for (QWidget* row : root.findChildren<QWidget*>(QStringLiteral("prRow"))) {
        if (!row->isHidden())
            ++count;
    }
    return count;
}

QPushButton* buttonWithText(QWidget* root, const QString& text)
{
    for (QPushButton* button : root->findChildren<QPushButton*>()) {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

QString runGit(const QString& dir, const QStringList& args)
{
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start(QStringLiteral("git"), args);
    git.waitForFinished();
    return QString::fromUtf8(git.readAllStandardOutput().trimmed());
}

void writeFile(const QString& path, const QString& text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    file.open(QIODevice::WriteOnly | QIODevice::Text);
    file.write(text.toUtf8());
}

void commitAll(const QString& dir, const QString& message)
{
    runGit(dir, {QStringLiteral("add"), QStringLiteral(".")});
    runGit(dir, {QStringLiteral("-c"), QStringLiteral("user.name=Test"), QStringLiteral("-c"),
                 QStringLiteral("user.email=test@example.invalid"), QStringLiteral("commit"), QStringLiteral("-q"),
                 QStringLiteral("-m"), message});
}

QString makeDemoRepo(QTemporaryDir& tmp)
{
    const QString dir = tmp.path();
    runGit(dir, {QStringLiteral("init"), QStringLiteral("-q"), QStringLiteral("-b"), QStringLiteral("main")});
    writeFile(QDir(dir).filePath(QStringLiteral("a.txt")), QStringLiteral("one\n"));
    writeFile(QDir(dir).filePath(QStringLiteral("src/app.cpp")), QStringLiteral("int a;\n"));
    commitAll(dir, QStringLiteral("base"));
    runGit(dir, {QStringLiteral("update-ref"), QStringLiteral("refs/remotes/origin/main"), QStringLiteral("HEAD")});
    runGit(dir, {QStringLiteral("checkout"), QStringLiteral("-q"), QStringLiteral("-b"), QStringLiteral("feat/demo")});
    writeFile(QDir(dir).filePath(QStringLiteral("src/app.cpp")), QStringLiteral("int a;\nint b;\n"));
    writeFile(QDir(dir).filePath(QStringLiteral("docs/readme.md")), QStringLiteral("# Demo\n"));
    runGit(dir, {QStringLiteral("rm"), QStringLiteral("-q"), QStringLiteral("a.txt")});
    commitAll(dir, QStringLiteral("feature"));
    return dir;
}

QWidget* fileRow(QWidget& root, const QString& path)
{
    for (QWidget* row : root.findChildren<QWidget*>(QStringLiteral("prsFileRow"))) {
        if (row->property("path").toString() == path)
            return row;
    }
    return nullptr;
}

QStringList fileRowPaths(QWidget& root)
{
    QStringList paths;
    for (QWidget* row : root.findChildren<QWidget*>(QStringLiteral("prsFileRow")))
        paths << row->property("path").toString();
    return paths;
}

belka::protocol::PullRequestThread makeThread(const QString& path, const QString& side, int line, bool resolved,
                                              bool outdated)
{
    belka::protocol::PullRequestThread thread;
    thread.path = path;
    thread.side = side;
    thread.line = line;
    thread.resolved = resolved;
    thread.outdated = outdated;
    thread.url = QStringLiteral("https://github.com/acme/demo-app/pull/1#discussion_r1");
    belka::protocol::PullRequestThreadComment comment;
    comment.author = QStringLiteral("octo");
    comment.body = QStringLiteral("Prefer a `header` row here.");
    comment.createdAt = QDateTime::currentDateTime().addSecs(-7200).toString(Qt::ISODate);
    thread.comments = {comment};
    return thread;
}

QPoint gutterPoint(QTextEdit* editor, QWidget* gutter, int line)
{
    const QTextBlock block = editor->document()->findBlockByNumber(line);
    const QRect rect = editor->cursorRect(QTextCursor(block));
    return {4, gutter->mapFromGlobal(editor->viewport()->mapToGlobal(rect.center())).y()};
}

}

class TstPrsView : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        m_backend = std::make_unique<FakePrBackend>();
        model::Workspace workspace;
        workspace.id = QStringLiteral("ws1");
        workspace.label = QStringLiteral("demo");
        m_backend->m_snapshot.workspaces.append(workspace);
        m_backend->m_snapshot.agents.append(makeAgent(QStringLiteral("p1"), QStringLiteral("worker1")));
    }

    void countsOnlyOpenPullRequests()
    {
        m_backend->prs = {makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                          makePr(QStringLiteral("pr2"), QStringLiteral("open")),
                          makePr(QStringLiteral("pr3"), QStringLiteral("merged"))};
        PrsView view;
        QSignalSpy counts(&view, &PrsView::countChanged);
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        QVERIFY(!counts.isEmpty());
        QCOMPARE(counts.last().at(0).toInt(), 2);
        QCOMPARE(visibleRows(view), 2);
    }

    void headerSplitsCountAndUpdatedTime()
    {
        m_backend->prs = {makePr(QStringLiteral("pr1"), QStringLiteral("open"))};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));

        auto* count = view.findChild<QLabel*>(QStringLiteral("prsMuted"));
        auto* updated = view.findChild<QLabel*>(QStringLiteral("prsUpdated"));
        QVERIFY(count);
        QVERIFY(updated);
        QCOMPARE(count->text(), QStringLiteral("1 open"));
        QVERIFY(!updated->isHidden());
        QVERIFY(updated->text().startsWith(QStringLiteral("updated ")));
    }

    void headerHidesUpdatedTimeWithoutSyncedAt()
    {
        PullRequest pr = makePr(QStringLiteral("pr1"), QStringLiteral("open"));
        pr.syncedAt.clear();
        m_backend->prs = {pr};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));

        auto* updated = view.findChild<QLabel*>(QStringLiteral("prsUpdated"));
        QVERIFY(updated);
        QVERIFY(updated->isHidden());
    }

    void headerFitsAtListMinimumWidth()
    {
        m_backend->prs = {makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                          makePr(QStringLiteral("pr2"), QStringLiteral("open"))};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        view.resize(view.minimumSizeHint().width(), 600);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        auto* count = view.findChild<QLabel*>(QStringLiteral("prsMuted"));
        auto* updated = view.findChild<QLabel*>(QStringLiteral("prsUpdated"));
        QPushButton* find = buttonWithText(&view, QStringLiteral("Find PRs"));
        QVERIFY(count);
        QVERIFY(updated);
        QVERIFY(find);
        QVERIFY(count->width() >= count->sizeHint().width());
        QVERIFY(updated->width() >= updated->sizeHint().width());
        QVERIFY(find->width() >= find->sizeHint().width());
    }

    void mergedPullRequestLeavesTheOpenListAndCountDrops()
    {
        m_backend->prs = {makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                          makePr(QStringLiteral("pr2"), QStringLiteral("open"))};
        PrsView view;
        QSignalSpy counts(&view, &PrsView::countChanged);
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        QCOMPARE(counts.last().at(0).toInt(), 2);

        PullRequest merged = makePr(QStringLiteral("pr1"), QStringLiteral("merged"));
        emit m_backend->pullRequestChanged(merged);

        QCOMPARE(counts.last().at(0).toInt(), 1);
        QCOMPARE(visibleRows(view), 1);
        bool closedToggleShowsOne = false;
        for (QPushButton* button : view.findChildren<QPushButton*>()) {
            if (button->text().startsWith(QStringLiteral("Closed (1)")))
                closedToggleShowsOne = true;
        }
        QVERIFY(closedToggleShowsOne);
    }

    void clickOnRowTitleSelectsPullRequest()
    {
        m_backend->prs = {makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                          makePr(QStringLiteral("pr2"), QStringLiteral("open"))};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        view.resize(1000, 600);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        QFrame* second = nullptr;
        for (QFrame* row : view.findChildren<QFrame*>(QStringLiteral("prRow"))) {
            if (row->isVisible() && row->property("prId").toString() == QStringLiteral("pr2"))
                second = row;
        }
        QVERIFY(second);
        auto* title = second->findChild<QLabel*>(QStringLiteral("prTitle"));
        QVERIFY(title);
        const QPoint inRow = title->geometry().center();
        QWidget* target = view.childAt(second->mapTo(&view, inRow));
        QVERIFY(target);
        QTest::mouseClick(target, Qt::LeftButton, {}, target->mapFrom(&view, second->mapTo(&view, inRow)));
        QTest::qWait(50);

        QFrame* selected = nullptr;
        for (QFrame* row : view.findChildren<QFrame*>(QStringLiteral("prRow"))) {
            if (row->isVisible() && row->property("selected").toString() == QStringLiteral("true"))
                selected = row;
        }
        QVERIFY(selected);
        QCOMPARE(selected->property("prId").toString(), QStringLiteral("pr2"));
    }

    void sendToAgentOnlyEmitsSignal()
    {
        m_backend->prs = {makePr(QStringLiteral("pr1"), QStringLiteral("open"))};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        QStringList sentIds;
        QObject::connect(&view, &PrsView::sendToAgentRequested, &view,
                         [&sentIds](const PullRequest& pr) { sentIds.append(pr.id); });
        QPushButton* send = buttonWithText(&view, QStringLiteral("Send to agent…"));
        QVERIFY(send);
        QVERIFY(send->isEnabled());
        send->click();
        QCOMPARE(sentIds, QStringList{QStringLiteral("pr1")});
    }

    void addByUrlCallsBackend()
    {
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        view.addByUrl(QStringLiteral("  https://github.com/acme/demo-app/pull/1  "));
        QCOMPARE(m_backend->addedUrls, QStringList{QStringLiteral("https://github.com/acme/demo-app/pull/1")});
    }

    void findAgentPullRequestsWithoutCandidatesShowsMessage()
    {
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        QStringList messages;
        QObject::connect(&view, &PrsView::statusMessage, &view,
                         [&messages](const QString& text) { messages.append(text); });
        buttonWithText(&view, QStringLiteral("Find PRs"))->click();
        QCOMPARE(m_backend->discoverCalls, 1);
        QCOMPARE(messages, QStringList{QStringLiteral("No new PRs in the agents' worktrees")});
    }

    void findAgentPullRequestsConfirmAddsOnlyCheckedCandidates()
    {
        belka::protocol::PullRequestCandidate first;
        first.terminalId = QStringLiteral("p1");
        first.agentName = QStringLiteral("worker1");
        first.repo = QStringLiteral("acme/demo-app");
        first.number = 1;
        first.url = QStringLiteral("https://github.com/acme/demo-app/pull/1");
        first.title = QStringLiteral("Add demo feature");
        first.headRef = QStringLiteral("feat/demo");
        belka::protocol::PullRequestCandidate second = first;
        second.terminalId = QStringLiteral("p2");
        second.number = 2;
        second.url = QStringLiteral("https://github.com/octo/tools/pull/2");
        second.repo = QStringLiteral("octo/tools");
        m_backend->candidates = {first, second};

        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        buttonWithText(&view, QStringLiteral("Find PRs"))->click();

        QDialog* dialog = view.findChild<QDialog*>();
        QVERIFY(dialog);
        QList<QCheckBox*> boxes = dialog->findChildren<QCheckBox*>();
        QCOMPARE(boxes.size(), 2);
        QVERIFY(boxes.at(0)->text().contains(QStringLiteral("acme/demo-app#1")));
        boxes.at(1)->setChecked(false);
        QPushButton* confirm = dialog->findChild<QPushButton*>(QStringLiteral("primary"));
        QVERIFY(confirm);
        QCOMPARE(confirm->text(), QStringLiteral("Add (1)"));
        confirm->click();

        QCOMPARE(m_backend->addedUrls, QStringList{QStringLiteral("https://github.com/acme/demo-app/pull/1")});
        QCOMPARE(m_backend->addedTerminals, QStringList{QStringLiteral("p1")});
    }

    void findAgentPullRequestsErrorShowsNotice()
    {
        m_backend->discoverError = QStringLiteral("gh is not logged in: run gh auth login");
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        buttonWithText(&view, QStringLiteral("Find PRs"))->click();
        QLabel* notice = nullptr;
        for (QLabel* label : view.findChildren<QLabel*>(QStringLiteral("prsNotice")))
            notice = label;
        QVERIFY(notice);
        QVERIFY(!notice->isHidden());
        QVERIFY(notice->text().contains(QStringLiteral("gh auth login")));
    }

    void markSeenAndRemoveCallBackend()
    {
        m_backend->prs = {makePr(QStringLiteral("pr1"), QStringLiteral("open"))};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        buttonWithText(&view, QStringLiteral("Mark as seen"))->click();
        buttonWithText(&view, QStringLiteral("Remove from list"))->click();
        QCOMPARE(m_backend->seenIds, QStringList{QStringLiteral("pr1")});
        QCOMPARE(m_backend->removedIds, QStringList{QStringLiteral("pr1")});
    }

    void ghAuthShowsNoticeWithFixCommand()
    {
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        emit m_backend->pullRequestSyncError(QStringLiteral("ws1"), QStringLiteral("gh_auth"), QString());
        QLabel* notice = nullptr;
        for (QLabel* label : view.findChildren<QLabel*>(QStringLiteral("prsNotice"))) {
            notice = label;
        }
        QVERIFY(notice);
        QVERIFY(!notice->isHidden());
        QVERIFY(notice->text().contains(QStringLiteral("gh auth login")));
    }

    void unsupportedBackendCountsZero()
    {
        class Unsupported : public FakePrBackend {
        public:
            bool supportsPullRequests() const override { return false; }
        };
        Unsupported backend;
        PrsView view;
        QSignalSpy counts(&view, &PrsView::countChanged);
        view.setBackend(&backend);
        view.selectSpace(QStringLiteral("ws1"));
        QCOMPARE(counts.last().at(0).toInt(), 0);
    }

    void printsForPrototypeComparison()
    {
        const QString dir = qEnvironmentVariable("BELKA_PRS_PRINT_DIR");
        if (dir.isEmpty())
            QSKIP("set BELKA_PRS_PRINT_DIR to write the prints");

        PullRequest failing = makePr(QStringLiteral("pr1"), QStringLiteral("open"));
        failing.title = QStringLiteral("Add export to CSV");
        failing.repo = QStringLiteral("acme/demo-app");
        failing.number = 412;
        failing.checks = QStringLiteral("failing");
        failing.review = QStringLiteral("changes_requested");
        failing.newComments = 2;
        failing.checkList = {{QStringLiteral("unit-tests"), QStringLiteral("failure"), QStringLiteral("https://example.invalid/run/1"),
                              QStringLiteral("FAIL tests/export_test.cpp:42\n  expected 3 rows, got 2")},
                             {QStringLiteral("lint"), QStringLiteral("success"), QStringLiteral("https://example.invalid/run/2"), {}},
                             {QStringLiteral("build"), QStringLiteral("success"), QStringLiteral("https://example.invalid/run/3"), {}}};
        failing.reviews = {{QStringLiteral("octo-reviewer"), QStringLiteral("changes_requested"), QDateTime::currentDateTime().addSecs(-3600).toString(Qt::ISODate)}};
        failing.comments = {{QStringLiteral("octo-reviewer"), QStringLiteral("src/export/csv.cpp"), 42,
                             QStringLiteral("Prefer a header row before the data here."),
                             QStringLiteral("@@ -40,3 +40,4 @@\n int rows = 0;\n+std::vector<Row> out;\n for (auto& r : data)"),
                             QStringLiteral("https://example.invalid/comment/1"), QDateTime::currentDateTime().addSecs(-1800).toString(Qt::ISODate)}};

        PullRequest ready = makePr(QStringLiteral("pr2"), QStringLiteral("open"), QString());
        ready.title = QStringLiteral("Fix timezone in report header");
        ready.repo = QStringLiteral("octo/tools");
        ready.number = 88;
        ready.checks = QStringLiteral("passing");
        ready.review = QStringLiteral("approved");
        ready.checkList = {{QStringLiteral("unit-tests"), QStringLiteral("success"), {}, {}}};
        ready.draft = false;

        m_backend->prs = {failing, ready, makePr(QStringLiteral("pr3"), QStringLiteral("merged"))};
        PrsView view;
        view.resize(1100, 700);
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("prs.png"))));
    }

    void commentBodyRendersMarkdown()
    {
        PullRequest pr = makePr(QStringLiteral("pr1"), QStringLiteral("open"));
        pr.comments = {{QStringLiteral("octo"), QStringLiteral("src/app.cpp"), 3,
                        QStringLiteral("Use **bold** and `snippet` here.\n\n```\nint fenced;\n```\n\nSee [docs](https://example.invalid/docs)."),
                        {}, QStringLiteral("https://example.invalid/comment/1"), QStringLiteral("2026-12-20T10:00:00Z")}};
        m_backend->prs = {pr};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));

        auto* body = view.findChild<QLabel*>(QStringLiteral("prCommentBody"));
        QVERIFY(body);
        QCOMPARE(body->textFormat(), Qt::RichText);
        QVERIFY(body->openExternalLinks());
        QVERIFY(body->textInteractionFlags().testFlag(Qt::TextBrowserInteraction));
        QVERIFY(body->wordWrap());
        QVERIFY(body->text().contains(QStringLiteral("<a href=\"https://example.invalid/docs\"")));

        QTextDocument doc;
        doc.setHtml(body->text());
        QVERIFY(doc.find(QStringLiteral("bold")).charFormat().fontWeight() >= QFont::DemiBold);
        const QString mono = belka::theme::monoFont().family();
        QVERIFY(doc.find(QStringLiteral("snippet")).charFormat().fontFamilies().toStringList().join(QLatin1Char(',')).contains(mono));
        QVERIFY(doc.find(QStringLiteral("int fenced;")).charFormat().fontFamilies().toStringList().join(QLatin1Char(',')).contains(mono));
        QVERIFY(doc.find(QStringLiteral("docs")).charFormat().isAnchor());
        QCOMPARE(doc.find(QStringLiteral("docs")).charFormat().anchorHref(), QStringLiteral("https://example.invalid/docs"));
    }

    void commentBodyEscapesHtml()
    {
        PullRequest pr = makePr(QStringLiteral("pr1"), QStringLiteral("open"));
        pr.comments = {{QStringLiteral("octo"), QStringLiteral("src/app.cpp"), 3,
                        QStringLiteral("<script>alert(1)</script> ok"), {}, QString(), QStringLiteral("2026-12-20T10:00:00Z")}};
        m_backend->prs = {pr};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));

        auto* body = view.findChild<QLabel*>(QStringLiteral("prCommentBody"));
        QVERIFY(body);
        QVERIFY(!body->text().contains(QStringLiteral("<script>")));
        QTextDocument doc;
        doc.setHtml(body->text());
        QVERIFY(doc.toPlainText().contains(QStringLiteral("<script>alert(1)</script> ok")));
    }

    void singleLineCommentHasNoParagraphMargin()
    {
        PullRequest pr = makePr(QStringLiteral("pr1"), QStringLiteral("open"));
        pr.comments = {{QStringLiteral("octo"), QStringLiteral("src/app.cpp"), 3,
                        QStringLiteral("Looks good to me."), {}, QString(), QStringLiteral("2026-12-20T10:00:00Z")}};
        m_backend->prs = {pr};
        PrsView view;
        view.setBackend(m_backend.get());
        view.selectSpace(QStringLiteral("ws1"));

        auto* body = view.findChild<QLabel*>(QStringLiteral("prCommentBody"));
        QVERIFY(body);
        QTextDocument doc;
        doc.setHtml(body->text());
        QCOMPARE(doc.blockCount(), 1);
        QCOMPARE(doc.firstBlock().blockFormat().topMargin(), 0.0);
        QCOMPARE(doc.firstBlock().blockFormat().bottomMargin(), 0.0);
        QCOMPARE(doc.toPlainText(), QStringLiteral("Looks good to me."));
    }

    void filesTabListsChangedFilesByFolder()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);

        PrsFilesView view;
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        QCOMPARE(fileRowPaths(view), (QStringList{QStringLiteral("a.txt"), QStringLiteral("docs/readme.md"),
                                                  QStringLiteral("src/app.cpp")}));
        QVERIFY(view.bandText().contains(QStringLiteral("worker1")));
        QVERIFY(view.bandText().contains(QStringLiteral("origin/main...feat/demo")));
        QVERIFY(!view.bandText().contains(QStringLiteral("ahead")));
    }

    void clickingFileOpensItsDiff()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);

        PrsFilesView view;
        view.resize(900, 600);
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        QWidget* row = fileRow(view, QStringLiteral("src/app.cpp"));
        QVERIFY(row);
        QTest::mouseClick(row, Qt::LeftButton, {}, row->rect().center());
        QTRY_VERIFY(view.showingDiff());
        QCOMPARE(view.currentPath(), QStringLiteral("src/app.cpp"));
    }

    void branchNotFoundShowsWarningWithoutFileCount()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        runGit(repo, {QStringLiteral("checkout"), QStringLiteral("-q"), QStringLiteral("main")});
        runGit(repo, {QStringLiteral("branch"), QStringLiteral("-q"), QStringLiteral("-D"), QStringLiteral("feat/demo")});

        PrsFilesView view;
        QSignalSpy counts(&view, &PrsFilesView::changesLoaded);
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(counts.count(), 1);
        QVERIFY(view.messageText().contains(QStringLiteral("This branch was not found in the folders of the space.")));
        QVERIFY(view.messageText().contains(QStringLiteral("https://github.com/acme/demo-app/pull/1")));
        QCOMPARE(counts.first().first().toInt(), -1);
        QCOMPARE(view.fileCount(), 0);
    }

    void localBranchNotCheckedOutDiffsFromLocalRefs()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        runGit(repo, {QStringLiteral("checkout"), QStringLiteral("-q"), QStringLiteral("main")});

        PrsFilesView view;
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        QCOMPARE(fileRowPaths(view), (QStringList{QStringLiteral("a.txt"), QStringLiteral("docs/readme.md"),
                                                  QStringLiteral("src/app.cpp")}));
        QVERIFY(view.bandText().contains(QStringLiteral("Branch not checked out here; diff from local refs")));
        QVERIFY(!view.bandText().contains(QStringLiteral("worker1")));
    }

    void remoteOnlyBranchDiffsFromOriginRef()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        runGit(repo, {QStringLiteral("checkout"), QStringLiteral("-q"), QStringLiteral("main")});
        runGit(repo, {QStringLiteral("update-ref"), QStringLiteral("refs/remotes/origin/feat/demo"),
                      QStringLiteral("feat/demo")});
        runGit(repo, {QStringLiteral("branch"), QStringLiteral("-q"), QStringLiteral("-D"), QStringLiteral("feat/demo")});

        PrsFilesView view;
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        QVERIFY(view.bandText().contains(QStringLiteral("Branch not checked out here; diff from local refs")));
        QCOMPARE(view.headRef(), QStringLiteral("origin/feat/demo"));
    }

    void staleLocalBranchLosesToUpToDateOrigin()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        runGit(repo, {QStringLiteral("checkout"), QStringLiteral("-q"), QStringLiteral("main")});
        runGit(repo, {QStringLiteral("update-ref"), QStringLiteral("refs/remotes/origin/feat/demo"),
                      QStringLiteral("feat/demo")});
        runGit(repo, {QStringLiteral("branch"), QStringLiteral("-q"), QStringLiteral("-f"), QStringLiteral("feat/demo"),
                      QStringLiteral("main")});

        PullRequest pr = makePr(QStringLiteral("pr1"), QStringLiteral("open"));
        pr.headOid = runGit(repo, {QStringLiteral("rev-parse"), QStringLiteral("origin/feat/demo")});
        PrsFilesView view;
        view.setPullRequest(pr, QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        QCOMPARE(view.headRef(), QStringLiteral("origin/feat/demo"));
    }

    void checkedOutBranchKeepsWorktreeTitle()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);

        PrsFilesView view;
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        QVERIFY(view.bandText().contains(QStringLiteral("Local branch in the worktree of worker1")));
        QVERIFY(!view.bandText().contains(QStringLiteral("Branch not checked out here")));
    }

    void aheadCommitsShowWarning()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);

        PullRequest pr = makePr(QStringLiteral("pr1"), QStringLiteral("open"));
        pr.headOid = runGit(repo, {QStringLiteral("rev-parse"), QStringLiteral("HEAD~1")});
        PrsFilesView view;
        view.setPullRequest(pr, QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        QVERIFY(view.bandText().contains(QStringLiteral("Local branch is 1 commit(s) ahead of the PR")));
    }

    void unfetchedPrHeadShowsWarning()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);

        PullRequest pr = makePr(QStringLiteral("pr1"), QStringLiteral("open"));
        pr.headOid = QStringLiteral("1111111111111111111111111111111111111111");
        PrsFilesView view;
        view.setPullRequest(pr, QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        QVERIFY(view.bandText().contains(QStringLiteral("The PR has commits this worktree does not have")));
    }

    void missingOriginBaseAsksForFetch()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        runGit(repo, {QStringLiteral("update-ref"), QStringLiteral("-d"), QStringLiteral("refs/remotes/origin/main")});

        PrsFilesView view;
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_VERIFY(view.messageText().contains(
            QStringLiteral("origin/main does not exist in this worktree. Run git fetch in it.")));
        QCOMPARE(view.fileCount(), 0);
    }

    void fileWithUnresolvedThreadShowsDot()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        m_backend->threads = {makeThread(QStringLiteral("src/app.cpp"), QStringLiteral("RIGHT"), 2, false, false),
                              makeThread(QStringLiteral("docs/readme.md"), QStringLiteral("RIGHT"), 1, true, false)};

        PrsFilesView view;
        view.setBackend(m_backend.get());
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        QTRY_VERIFY(fileRow(view, QStringLiteral("src/app.cpp"))->findChild<QLabel*>(QStringLiteral("prsFileThread")));
        QVERIFY(!fileRow(view, QStringLiteral("docs/readme.md"))->findChild<QLabel*>(QStringLiteral("prsFileThread")));
        QVERIFY(!fileRow(view, QStringLiteral("a.txt"))->findChild<QLabel*>(QStringLiteral("prsFileThread")));
        QCOMPARE(m_backend->threadPrIds, QStringList{QStringLiteral("pr1")});
    }

    void threadMarkerOpensCardWithAuthorAndText()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        m_backend->threads = {makeThread(QStringLiteral("src/app.cpp"), QStringLiteral("RIGHT"), 2, false, false),
                              makeThread(QStringLiteral("src/app.cpp"), QStringLiteral("LEFT"), 1, false, false)};

        PrsFilesView view;
        view.resize(900, 600);
        view.setBackend(m_backend.get());
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QWidget* row = fileRow(view, QStringLiteral("src/app.cpp"));
        QTest::mouseClick(row, Qt::LeftButton, {}, row->rect().center());
        QTRY_VERIFY(view.showingDiff());

        auto* leftEditor = view.findChild<QTextEdit*>(QStringLiteral("leftEditor"));
        auto* leftGutter = view.findChild<QWidget*>(QStringLiteral("leftGutter"));
        auto* rightEditor = view.findChild<QTextEdit*>(QStringLiteral("rightEditor"));
        auto* rightGutter = view.findChild<QWidget*>(QStringLiteral("rightGutter"));
        QVERIFY(leftEditor && leftGutter && rightEditor && rightGutter);

        QTest::mouseClick(rightGutter, Qt::LeftButton, {}, gutterPoint(rightEditor, rightGutter, 0));
        QVERIFY(!view.findChild<QFrame*>(QStringLiteral("prsThreadCard")));

        QTest::mouseClick(rightGutter, Qt::LeftButton, {}, gutterPoint(rightEditor, rightGutter, 1));
        QFrame* card = view.findChild<QFrame*>(QStringLiteral("prsThreadCard"));
        QVERIFY(card);
        QVERIFY(card->findChild<QLabel*>(QStringLiteral("prsThreadBody"))->text().contains(QStringLiteral("header")));
        bool authorShown = false;
        for (QLabel* label : card->findChildren<QLabel*>()) {
            if (label->text() == QStringLiteral("octo"))
                authorShown = true;
        }
        QVERIFY(authorShown);
        QTest::keyClick(&view, Qt::Key_Escape);
        QTRY_VERIFY(!view.findChild<QFrame*>(QStringLiteral("prsThreadCard")));

        QTest::mouseClick(leftGutter, Qt::LeftButton, {}, gutterPoint(leftEditor, leftGutter, 0));
        QVERIFY(view.findChild<QFrame*>(QStringLiteral("prsThreadCard")));
    }

    void outdatedThreadsShowLineAndOpenFirstCard()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        m_backend->threads = {makeThread(QStringLiteral("src/app.cpp"), QStringLiteral("RIGHT"), 0, false, true)};

        PrsFilesView view;
        view.setBackend(m_backend.get());
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        auto* outdated = view.findChild<QLabel*>(QStringLiteral("prsFilesOutdated"));
        QVERIFY(outdated);
        QVERIFY(!outdated->isHidden());
        QVERIFY(outdated->text().contains(QStringLiteral("1 outdated conversation(s)")));

        emit outdated->linkActivated(QStringLiteral("outdated"));
        QVERIFY(view.findChild<QFrame*>(QStringLiteral("prsThreadCard")));
    }

    void threadErrorShowsLineAndKeepsDiff()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        m_backend->threadsError = QStringLiteral("gh is not logged in: run gh auth login");

        PrsFilesView view;
        view.setBackend(m_backend.get());
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        QTRY_COMPARE(view.fileCount(), 3);
        auto* error = view.findChild<QLabel*>(QStringLiteral("prsFilesThreadError"));
        QVERIFY(error);
        QVERIFY(!error->isHidden());
        QVERIFY(error->text().contains(QStringLiteral("gh auth login")));
        QVERIFY(error->text().startsWith(QStringLiteral("Could not read the GitHub conversations")));
    }

    void plusOnPrDiffEmitsCommentRequest()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);

        PrsFilesView view;
        view.resize(900, 600);
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy requests(&view, &PrsFilesView::commentRequested);
        QVERIFY(requests.isValid());

        QTRY_COMPARE(view.fileCount(), 3);
        QWidget* row = fileRow(view, QStringLiteral("src/app.cpp"));
        QVERIFY(row);
        QTest::mouseClick(row, Qt::LeftButton, {}, row->rect().center());
        QTRY_VERIFY(view.showingDiff());

        auto* rightEditor = view.findChild<QTextEdit*>(QStringLiteral("rightEditor"));
        auto* rightGutter = view.findChild<QWidget*>(QStringLiteral("rightGutter"));
        QVERIFY(rightEditor && rightGutter);
        const QPoint plus = gutterPoint(rightEditor, rightGutter, 0);
        QTest::mouseClick(rightGutter, Qt::LeftButton, {}, QPoint(rightGutter->width() - 4, plus.y()));

        QCOMPARE(requests.count(), 1);
        const QList<QVariant> args = requests.takeFirst();
        QCOMPARE(args.at(0).toString(), QStringLiteral("pr:pr1"));
        QCOMPARE(args.at(1).toString(), QStringLiteral("src/app.cpp"));
        QCOMPARE(args.at(2).toInt(), 0);
    }

    void pendingCommentShowsMarkerFooterAndRemoveClearsIt()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = makeDemoRepo(tmp);
        belka::review::ReviewSession session;
        session.add(QStringLiteral("pr:pr1"), QStringLiteral("src/app.cpp"), 0, QStringLiteral("line"), QStringLiteral("rename this"));

        PrsFilesView view;
        view.resize(900, 600);
        view.setReviewSession(&session);
        view.setPullRequest(makePr(QStringLiteral("pr1"), QStringLiteral("open")),
                            QList<PrsFilesView::Candidate>{{repo, QStringLiteral("worker1")}});
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_COMPARE(view.fileCount(), 3);
        QWidget* row = fileRow(view, QStringLiteral("src/app.cpp"));
        QVERIFY(row);
        QTest::mouseClick(row, Qt::LeftButton, {}, row->rect().center());
        QTRY_VERIFY(view.showingDiff());

        auto* count = view.findChild<QLabel*>(QStringLiteral("prsReviewCount"));
        QVERIFY(count);
        QTRY_COMPARE(count->text(), QStringLiteral("Pending review \u00B7 1"));
        QVERIFY(view.findChild<QFrame*>(QStringLiteral("prsReviewFooter"))->isVisible());

        auto* rightEditor = view.findChild<QTextEdit*>(QStringLiteral("rightEditor"));
        auto* rightGutter = view.findChild<QWidget*>(QStringLiteral("rightGutter"));
        QVERIFY(rightEditor && rightGutter);
        QTest::mouseClick(rightGutter, Qt::LeftButton, {}, gutterPoint(rightEditor, rightGutter, 0));
        QFrame* card = view.findChild<QFrame*>(QStringLiteral("prsThreadCard"));
        QVERIFY(card);
        QCOMPARE(card->findChild<QLabel*>(QStringLiteral("prsPendingBody"))->text(), QStringLiteral("rename this"));

        QTest::mouseClick(card->findChild<QPushButton*>(QStringLiteral("prsPendingRemove")), Qt::LeftButton);
        QTRY_COMPARE(session.count(QStringLiteral("pr:pr1")), 0);
        QTRY_VERIFY(!view.findChild<QFrame*>(QStringLiteral("prsReviewFooter"))->isVisible());
        QTRY_VERIFY(!view.findChild<QFrame*>(QStringLiteral("prsThreadCard")));
    }

private:
    std::unique_ptr<FakePrBackend> m_backend;
};

QTEST_MAIN(TstPrsView)
#include "tst_prsview.moc"
