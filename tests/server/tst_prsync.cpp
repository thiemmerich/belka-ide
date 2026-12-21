#include "server/prsync.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using belka::protocol::PullRequest;
using belka::server::parsePullRequestRef;
using belka::server::PrSync;
using belka::server::PrSyncCandidates;
using belka::server::PrSyncWorktree;
using belka::server::PrSyncJob;
using belka::server::PrSyncOutcome;
using belka::server::PrSyncTarget;
using belka::server::PrSyncThreads;
using belka::server::pullRequestFromGraphql;

namespace {

const char* kResponse = R"json({"data":{"repository":{
 "pr12":{"title":"Add export","url":"https://github.com/acme/demo-app/pull/12","state":"OPEN","isDraft":false,
   "mergeable":"MERGEABLE","headRefName":"feat/export","headRefOid":"0f1e2d3c","baseRefName":"dev","updatedAt":"2026-12-19T10:00:00Z",
   "closedAt":null,"reviewDecision":"CHANGES_REQUESTED",
   "commits":{"nodes":[{"commit":{"statusCheckRollup":{"state":"FAILURE","contexts":{"nodes":[
     {"name":"build","conclusion":"FAILURE","status":"COMPLETED","detailsUrl":"https://ci.example/build/1"},
     {"context":"lint","state":"SUCCESS","targetUrl":"https://ci.example/lint/1"}]}}}}]},
   "reviews":{"nodes":[{"author":{"login":"octo"},"state":"CHANGES_REQUESTED","submittedAt":"2026-12-19T09:30:00Z"}]},
   "reviewThreads":{"nodes":[{"comments":{"nodes":[{"author":{"login":"octo"},"path":"src/export.cpp","line":42,
     "body":"Use a guard here.","diffHunk":"@@ -40,3 +40,5 @@","url":"https://github.com/acme/demo-app/pull/12#discussion_r1",
     "createdAt":"2026-12-19T11:00:00Z"}]}}]},
   "comments":{"nodes":[]}},
 "pr7":{"title":"Old fix","url":"https://github.com/acme/demo-app/pull/7","state":"MERGED","isDraft":false,
   "mergeable":"UNKNOWN","headRefName":"fix/old","baseRefName":"dev","updatedAt":"2026-12-18T12:00:00Z",
   "closedAt":"2026-12-18T12:00:00Z","reviewDecision":null,"commits":{"nodes":[]},
   "reviews":{"nodes":[]},"reviewThreads":{"nodes":[]},"comments":{"nodes":[]}},
 "pr9":{"title":"Conflicting","url":"https://github.com/acme/demo-app/pull/9","state":"OPEN","isDraft":true,
   "mergeable":"CONFLICTING","headRefName":"feat/clash","baseRefName":"dev","updatedAt":"2026-12-19T08:00:00Z",
   "closedAt":null,"reviewDecision":"APPROVED",
   "commits":{"nodes":[{"commit":{"statusCheckRollup":null}}]},
   "reviews":{"nodes":[]},"reviewThreads":{"nodes":[]},"comments":{"nodes":[]}}
}}})json";

QString writeScript(const QString& dir, const QString& name, const QString& body)
{
    const QString path = dir + QLatin1Char('/') + name;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return {};
    }
    file.write("#!/bin/sh\n" + body.toUtf8());
    file.close();
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return path;
}

QString fakeGh(const QString& dir)
{
    QFile response(dir + QStringLiteral("/response.json"));
    response.open(QIODevice::WriteOnly | QIODevice::Truncate);
    response.write(kResponse);
    response.close();
    return writeScript(dir, QStringLiteral("gh"),
                       QStringLiteral("if [ \"$1\" = \"api\" ]; then\n  cat '%1'\n  exit 0\nfi\n"
                                      "if [ \"$1\" = \"pr\" ]; then\n  echo '[]'\n  exit 0\nfi\nexit 1\n")
                           .arg(dir + QStringLiteral("/response.json")));
}

void runSync(const QString& program, const QList<PrSyncTarget>& targets, PrSyncOutcome* outcome)
{
    PrSync sync;
    sync.setProgramOverride(program);
    sync.setJobProvider([targets](const QString& spaceId) {
        PrSyncJob job;
        job.spaceId = spaceId;
        job.targets = targets;
        return std::optional<PrSyncJob>(job);
    });
    QList<PrSyncOutcome> outcomes;
    sync.setResultHandler([&outcomes](const PrSyncOutcome& result) { outcomes.append(result); });
    sync.request(QStringLiteral("s1"));
    QTRY_VERIFY_WITH_TIMEOUT(!outcomes.isEmpty(), 20000);
    *outcome = outcomes.first();
}

void runGit(const QString& dir, const QStringList& args)
{
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start(QStringLiteral("git"), args);
    git.waitForFinished();
}

QString makeWorktree(const QString& dir, const QString& branch)
{
    QDir().mkpath(dir);
    runGit(dir, {QStringLiteral("init"), QStringLiteral("-q")});
    runGit(dir, {QStringLiteral("checkout"), QStringLiteral("-q"), QStringLiteral("-b"), branch});
    runGit(dir, {QStringLiteral("-c"), QStringLiteral("user.name=test"), QStringLiteral("-c"),
                 QStringLiteral("user.email=test@example.invalid"), QStringLiteral("commit"), QStringLiteral("-q"),
                 QStringLiteral("--allow-empty"), QStringLiteral("-m"), QStringLiteral("init")});
    return dir;
}

const char* kThreadsResponse = R"json({"data":{"repository":{"pullRequest":{"reviewThreads":{"nodes":[
 {"path":"src/export.cpp","line":42,"originalLine":40,"diffSide":"RIGHT","isResolved":false,"isOutdated":false,
  "comments":{"nodes":[
    {"author":{"login":"octo"},"body":"Use a guard here.","createdAt":"2026-12-19T11:00:00Z",
     "url":"https://github.com/acme/demo-app/pull/12#discussion_r1"},
    {"author":{"login":"acme-dev"},"body":"Done.","createdAt":"2026-12-20T09:00:00Z",
     "url":"https://github.com/acme/demo-app/pull/12#discussion_r2"}]}},
 {"path":"src/old.cpp","line":null,"originalLine":7,"diffSide":"LEFT","isResolved":true,"isOutdated":true,
  "comments":{"nodes":[
    {"author":{"login":"octo"},"body":"Dead code.","createdAt":"2026-12-18T08:00:00Z",
     "url":"https://github.com/acme/demo-app/pull/12#discussion_r3"}]}}
]}}}}})json";

QString fakeGhWithThreads(const QString& dir)
{
    QFile response(dir + QStringLiteral("/threads.json"));
    response.open(QIODevice::WriteOnly | QIODevice::Truncate);
    response.write(kThreadsResponse);
    response.close();
    return writeScript(dir, QStringLiteral("gh"),
                       QStringLiteral("if [ \"$1\" = \"api\" ]; then\n  cat '%1'\n  exit 0\nfi\nexit 1\n")
                           .arg(dir + QStringLiteral("/threads.json")));
}

void runThreads(const QString& program, const QString& repo, int number, const QString& lastSeenAt,
                PrSyncThreads* out)
{
    PrSync sync;
    sync.setProgramOverride(program);
    QList<PrSyncThreads> results;
    sync.fetchThreads(repo, number, lastSeenAt, [&results](const PrSyncThreads& threads) { results.append(threads); });
    QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty(), 20000);
    *out = results.first();
}

const PullRequest* find(const QList<PullRequest>& prs, int number)
{
    for (const PullRequest& pr : prs) {
        if (pr.number == number) {
            return &pr;
        }
    }
    return nullptr;
}

}

class TstPrSync : public QObject {
    Q_OBJECT

private slots:
    void parsesGithubUrlsAndSlugs();
    void rejectsBadReferences();
    void mapsOpenPullRequestWithFailingCheckAndComment();
    void mapsMergedAndConflictingPullRequests();
    void mapsChecksAndReviewStates();
    void reportsGhMissing();
    void reportsGhAuthError();
    void reportsGhFailureFirstLine();
    void keepsPartialDataOnGraphqlError();
    void discoversOnlyWorkBranchCandidates();
    void fetchesReviewThreadsWithSideStateAndNewFlags();
    void reportsGhErrorOnReviewThreads();
    void reportsMissingPullRequestOnReviewThreads();
};

void TstPrSync::parsesGithubUrlsAndSlugs()
{
    const QList<QPair<QString, QString>> cases {
        {QStringLiteral("https://github.com/acme/demo-app/pull/12"), QStringLiteral("acme/demo-app")},
        {QStringLiteral("https://github.com/acme/demo-app/pull/12/files"), QStringLiteral("acme/demo-app")},
        {QStringLiteral("https://github.com/acme/demo-app/pull/12#issuecomment-1"), QStringLiteral("acme/demo-app")},
        {QStringLiteral("https://github.com/acme/demo-app/pull/12?w=1"), QStringLiteral("acme/demo-app")},
        {QStringLiteral("  github.com/acme/demo-app/pull/12  "), QStringLiteral("acme/demo-app")},
        {QStringLiteral("acme/demo-app#12"), QStringLiteral("acme/demo-app")},
    };
    for (const auto& [text, repo] : cases) {
        const auto ref = parsePullRequestRef(text);
        QVERIFY2(ref.has_value(), qPrintable(text));
        QCOMPARE(ref->repo, repo);
        QCOMPARE(ref->number, 12);
    }
}

void TstPrSync::rejectsBadReferences()
{
    const QStringList bad {
        QString(),
        QStringLiteral("https://github.com/acme/demo-app/issues/12"),
        QStringLiteral("https://gitlab.com/acme/demo-app/pull/12"),
        QStringLiteral("https://github.com/acme/pull/12"),
        QStringLiteral("https://github.com/acme/demo-app/pull/abc"),
        QStringLiteral("https://github.com/acme/demo-app/pull/0"),
        QStringLiteral("acme/demo-app#abc"),
        QStringLiteral("acme/demo-app#0"),
        QStringLiteral("acme/demo-app"),
    };
    for (const QString& text : bad) {
        QVERIFY2(!parsePullRequestRef(text).has_value(), qPrintable(text));
    }
}

void TstPrSync::mapsOpenPullRequestWithFailingCheckAndComment()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString gh = fakeGh(dir.path());
    QVERIFY(!gh.isEmpty());

    PrSyncOutcome outcome;
    runSync(gh, {{QStringLiteral("acme/demo-app"), 12}}, &outcome);
    QVERIFY(outcome.errorCode.isEmpty());
    QCOMPARE(outcome.pullRequests.size(), 1);

    const PullRequest& pr = outcome.pullRequests.first();
    QCOMPARE(pr.repo, QStringLiteral("acme/demo-app"));
    QCOMPARE(pr.number, 12);
    QCOMPARE(pr.title, QStringLiteral("Add export"));
    QCOMPARE(pr.headRef, QStringLiteral("feat/export"));
    QCOMPARE(pr.headOid, QStringLiteral("0f1e2d3c"));
    QCOMPARE(pr.baseRef, QStringLiteral("dev"));
    QCOMPARE(pr.state, QStringLiteral("open"));
    QCOMPARE(pr.checks, QStringLiteral("failing"));
    QCOMPARE(pr.checkList.size(), 2);
    QCOMPARE(pr.checkList.first().name, QStringLiteral("build"));
    QCOMPARE(pr.checkList.first().state, QStringLiteral("failure"));
    QCOMPARE(pr.checkList.last().state, QStringLiteral("success"));
    QCOMPARE(pr.review, QStringLiteral("changes_requested"));
    QCOMPARE(pr.reviews.size(), 1);
    QCOMPARE(pr.reviews.first().author, QStringLiteral("octo"));
    QCOMPARE(pr.comments.size(), 1);
    QCOMPARE(pr.comments.first().path, QStringLiteral("src/export.cpp"));
    QCOMPARE(pr.comments.first().line, 42);
    QCOMPARE(pr.comments.first().body, QStringLiteral("Use a guard here."));
    QCOMPARE(pr.comments.first().createdAt, QStringLiteral("2026-12-19T11:00:00Z"));
}

void TstPrSync::mapsMergedAndConflictingPullRequests()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString gh = fakeGh(dir.path());
    QVERIFY(!gh.isEmpty());

    PrSyncOutcome outcome;
    runSync(gh, {{QStringLiteral("acme/demo-app"), 7}, {QStringLiteral("acme/demo-app"), 9}}, &outcome);
    QVERIFY(outcome.errorCode.isEmpty());
    QCOMPARE(outcome.pullRequests.size(), 2);

    const PullRequest* merged = find(outcome.pullRequests, 7);
    QVERIFY(merged);
    QCOMPARE(merged->state, QStringLiteral("merged"));
    QCOMPARE(merged->closedAt, QStringLiteral("2026-12-18T12:00:00Z"));
    QCOMPARE(merged->checks, QStringLiteral("none"));
    QCOMPARE(merged->review, QStringLiteral("none"));

    const PullRequest* conflicting = find(outcome.pullRequests, 9);
    QVERIFY(conflicting);
    QCOMPARE(conflicting->mergeable, QStringLiteral("conflict"));
    QCOMPARE(conflicting->review, QStringLiteral("approved"));
    QCOMPARE(conflicting->checks, QStringLiteral("none"));
    QVERIFY(conflicting->draft);
}

void TstPrSync::mapsChecksAndReviewStates()
{
    const QJsonObject pending = QJsonDocument::fromJson(QByteArrayLiteral(
        R"({"reviewDecision":"REVIEW_REQUIRED","mergeable":"UNKNOWN","state":"OPEN",
            "commits":{"nodes":[{"commit":{"statusCheckRollup":{"contexts":{"nodes":[
              {"name":"build","status":"IN_PROGRESS","conclusion":null,"detailsUrl":""},
              {"context":"lint","state":"SUCCESS","targetUrl":""}]}}}}]}})"))
                                      .object();
    const PullRequest withPending = pullRequestFromGraphql(QStringLiteral("acme/demo-app"), 3, pending);
    QCOMPARE(withPending.checks, QStringLiteral("pending"));
    QCOMPARE(withPending.review, QStringLiteral("pending"));
    QCOMPARE(withPending.mergeable, QStringLiteral("unknown"));

    const QJsonObject noChecks = QJsonDocument::fromJson(QByteArrayLiteral(
        R"({"reviewDecision":null,"mergeable":"MERGEABLE","state":"OPEN","commits":{"nodes":[]}})"))
                                     .object();
    const PullRequest without = pullRequestFromGraphql(QStringLiteral("acme/demo-app"), 4, noChecks);
    QCOMPARE(without.checks, QStringLiteral("none"));
    QCOMPARE(without.review, QStringLiteral("none"));
    QCOMPARE(without.mergeable, QStringLiteral("yes"));
}

void TstPrSync::reportsGhMissing()
{
    PrSyncOutcome outcome;
    runSync(QStringLiteral("/nonexistent/belka-test-gh"), {{QStringLiteral("acme/demo-app"), 12}}, &outcome);
    QCOMPARE(outcome.errorCode, QStringLiteral("gh_missing"));
    QVERIFY(outcome.pullRequests.isEmpty());
}

void TstPrSync::reportsGhAuthError()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString gh = writeScript(dir.path(), QStringLiteral("gh"),
                                   QStringLiteral("echo 'To get started with GitHub CLI, please run:  gh auth login' >&2\nexit 4\n"));
    PrSyncOutcome outcome;
    runSync(gh, {{QStringLiteral("acme/demo-app"), 12}}, &outcome);
    QCOMPARE(outcome.errorCode, QStringLiteral("gh_auth"));
}

void TstPrSync::reportsGhFailureFirstLine()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString gh = writeScript(dir.path(), QStringLiteral("gh"),
                                   QStringLiteral("echo 'HTTP 502: bad gateway' >&2\necho 'more detail' >&2\nexit 1\n"));
    PrSyncOutcome outcome;
    runSync(gh, {{QStringLiteral("acme/demo-app"), 12}}, &outcome);
    QCOMPARE(outcome.errorCode, QStringLiteral("gh_failed"));
    QCOMPARE(outcome.errorMessage, QStringLiteral("HTTP 502: bad gateway"));
}

void TstPrSync::keepsPartialDataOnGraphqlError()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile response(dir.path() + QStringLiteral("/response.json"));
    QVERIFY(response.open(QIODevice::WriteOnly | QIODevice::Truncate));
    response.write(kResponse);
    response.close();
    const QString gh = writeScript(dir.path(), QStringLiteral("gh"),
                                   QStringLiteral("cat '%1'\necho 'GraphQL: Could not resolve to a PullRequest with the number of 999.' >&2\nexit 1\n")
                                       .arg(response.fileName()));
    PrSyncOutcome outcome;
    runSync(gh, {{QStringLiteral("acme/demo-app"), 12}, {QStringLiteral("acme/demo-app"), 999}}, &outcome);
    QCOMPARE(outcome.errorCode, QStringLiteral("gh_failed"));
    QCOMPARE(outcome.pullRequests.size(), 1);
    QCOMPARE(outcome.pullRequests.first().number, 12);
}

void TstPrSync::discoversOnlyWorkBranchCandidates()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString gh = writeScript(dir.path(), QStringLiteral("gh"), QString::fromUtf8(R"sh(if [ "$1" = repo ]; then
  echo '{"defaultBranchRef":{"name":"main"}}'
  exit 0
fi
if [ "$1" = pr ]; then
  printf '[{"number":3,"url":"https://github.com/acme/demo-app/pull/3","title":"Add demo","headRefName":"%s"}]\n' "$4"
  exit 0
fi
exit 1
)sh"));
    QList<PrSyncWorktree> worktrees;
    const QStringList branches = {QStringLiteral("feat/demo"), QStringLiteral("release/1.2"), QStringLiteral("develop"),
                                  QStringLiteral("main")};
    for (int i = 0; i < branches.size(); ++i) {
        const QString path = makeWorktree(dir.path() + QStringLiteral("/w%1").arg(i), branches.at(i));
        worktrees.append({QStringLiteral("t%1").arg(i), QStringLiteral("worker%1").arg(i), path});
    }

    PrSync sync;
    sync.setProgramOverride(gh);
    QList<PrSyncCandidates> results;
    sync.findCandidates(worktrees, [&results](const PrSyncCandidates& found) { results.append(found); });
    QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty(), 20000);

    QVERIFY(results.first().errorCode.isEmpty());
    const QList<belka::protocol::PullRequestCandidate>& candidates = results.first().candidates;
    QCOMPARE(candidates.size(), 1);
    QCOMPARE(candidates.first().repo, QStringLiteral("acme/demo-app"));
    QCOMPARE(candidates.first().number, 3);
    QCOMPARE(candidates.first().headRef, QStringLiteral("feat/demo"));
    QCOMPARE(candidates.first().terminalId, QStringLiteral("t0"));
    QCOMPARE(candidates.first().agentName, QStringLiteral("worker0"));
}

void TstPrSync::fetchesReviewThreadsWithSideStateAndNewFlags()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString gh = fakeGhWithThreads(dir.path());
    QVERIFY(!gh.isEmpty());

    PrSyncThreads outcome;
    runThreads(gh, QStringLiteral("acme/demo-app"), 12, QStringLiteral("2026-12-19T12:00:00Z"), &outcome);
    QVERIFY(outcome.errorCode.isEmpty());
    QVERIFY(outcome.found);
    QCOMPARE(outcome.threads.size(), 2);

    const belka::protocol::PullRequestThread& open = outcome.threads.first();
    QCOMPARE(open.path, QStringLiteral("src/export.cpp"));
    QCOMPARE(open.line, 42);
    QCOMPARE(open.originalLine, 40);
    QCOMPARE(open.side, QStringLiteral("RIGHT"));
    QVERIFY(!open.resolved);
    QVERIFY(!open.outdated);
    QCOMPARE(open.url, QStringLiteral("https://github.com/acme/demo-app/pull/12#discussion_r1"));
    QCOMPARE(open.comments.size(), 2);
    QCOMPARE(open.comments.first().author, QStringLiteral("octo"));
    QCOMPARE(open.comments.first().body, QStringLiteral("Use a guard here."));
    QVERIFY(!open.comments.first().isNew);
    QVERIFY(open.comments.last().isNew);

    const belka::protocol::PullRequestThread& old = outcome.threads.last();
    QCOMPARE(old.side, QStringLiteral("LEFT"));
    QCOMPARE(old.line, 0);
    QCOMPARE(old.originalLine, 7);
    QVERIFY(old.resolved);
    QVERIFY(old.outdated);
    QVERIFY(!old.comments.first().isNew);
}

void TstPrSync::reportsGhErrorOnReviewThreads()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString gh = writeScript(dir.path(), QStringLiteral("gh"),
                                   QStringLiteral("echo 'To get started with GitHub CLI, please run:  gh auth login' >&2\nexit 4\n"));

    PrSyncThreads outcome;
    runThreads(gh, QStringLiteral("acme/demo-app"), 12, QString(), &outcome);
    QCOMPARE(outcome.errorCode, QStringLiteral("gh_auth"));
    QVERIFY(!outcome.errorMessage.isEmpty());
    QVERIFY(outcome.threads.isEmpty());
}

void TstPrSync::reportsMissingPullRequestOnReviewThreads()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString gh = writeScript(dir.path(), QStringLiteral("gh"),
                                   QStringLiteral("echo '{\"data\":{\"repository\":{\"pullRequest\":null}}}'\nexit 0\n"));

    PrSyncThreads outcome;
    runThreads(gh, QStringLiteral("acme/demo-app"), 99, QString(), &outcome);
    QVERIFY(outcome.errorCode.isEmpty());
    QVERIFY(!outcome.found);
    QVERIFY(outcome.threads.isEmpty());
}

QTEST_GUILESS_MAIN(TstPrSync)

#include "tst_prsync.moc"
