#include "server/prsync.h"

#include <algorithm>

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

namespace belka::server {

namespace {

constexpr int kFastIntervalMs = 60 * 1000;
constexpr int kSlowIntervalMs = 300 * 1000;
constexpr int kProcessTimeoutMs = 120 * 1000;

struct ProcessResult {
    bool started = false;
    bool ok = false;
    int exitCode = -1;
    QString out;
    QString err;
};

using ProcessDone = std::function<void(const ProcessResult&)>;

void runProcess(QObject* parent, const QString& program, const QStringList& arguments, const QString& workingDirectory,
                ProcessDone done)
{
    auto* process = new QProcess(parent);
    if (!workingDirectory.isEmpty()) {
        process->setWorkingDirectory(workingDirectory);
    }
    QObject::connect(process, &QProcess::errorOccurred, process,
                     [process, done](QProcess::ProcessError error) {
                         if (error != QProcess::FailedToStart) {
                             return;
                         }
                         ProcessResult result;
                         result.err = process->errorString();
                         done(result);
                         process->deleteLater();
                     });
    QObject::connect(process, &QProcess::finished, process,
                     [process, done](int exitCode, QProcess::ExitStatus status) {
                         ProcessResult result;
                         result.started = true;
                         result.exitCode = exitCode;
                         result.ok = status == QProcess::NormalExit && exitCode == 0;
                         result.out = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
                         result.err = QString::fromUtf8(process->readAllStandardError()).trimmed();
                         done(result);
                         process->deleteLater();
                     });
    QTimer::singleShot(kProcessTimeoutMs, process, [process] {
        if (process->state() != QProcess::NotRunning) {
            process->kill();
        }
    });
    process->start(program, arguments);
}

QString firstLine(const QString& text)
{
    return text.section(QLatin1Char('\n'), 0, 0).trimmed();
}

QString ghErrorCode(const ProcessResult& result)
{
    if (!result.started) {
        return QStringLiteral("gh_missing");
    }
    if (result.exitCode == 4 || result.err.contains(QLatin1String("auth login"))) {
        return QStringLiteral("gh_auth");
    }
    return QStringLiteral("gh_failed");
}

bool isFatalGhError(const QString& code)
{
    return code == QLatin1String("gh_missing") || code == QLatin1String("gh_auth");
}

QString ghMessage(const ProcessResult& result)
{
    return result.started ? firstLine(result.err) : result.err;
}

bool isNotWorkBranch(const QString& branch)
{
    return branch.isEmpty() || branch == QLatin1String("HEAD") || branch == QLatin1String("main")
           || branch == QLatin1String("master") || branch == QLatin1String("dev") || branch == QLatin1String("develop")
           || branch.startsWith(QLatin1String("release")) || branch.startsWith(QLatin1String("staging"));
}

QString stateFrom(const QString& graphqlState)
{
    if (graphqlState == QLatin1String("MERGED")) {
        return QStringLiteral("merged");
    }
    if (graphqlState == QLatin1String("CLOSED")) {
        return QStringLiteral("closed");
    }
    return QStringLiteral("open");
}

QString mergeableFrom(const QString& graphqlMergeable)
{
    if (graphqlMergeable == QLatin1String("MERGEABLE")) {
        return QStringLiteral("yes");
    }
    if (graphqlMergeable == QLatin1String("CONFLICTING")) {
        return QStringLiteral("conflict");
    }
    return QStringLiteral("unknown");
}

QString reviewFrom(const QString& decision)
{
    if (decision == QLatin1String("APPROVED")) {
        return QStringLiteral("approved");
    }
    if (decision == QLatin1String("CHANGES_REQUESTED")) {
        return QStringLiteral("changes_requested");
    }
    if (decision == QLatin1String("REVIEW_REQUIRED")) {
        return QStringLiteral("pending");
    }
    return QStringLiteral("none");
}

QString statusContextState(const QString& state)
{
    if (state == QLatin1String("SUCCESS")) {
        return QStringLiteral("success");
    }
    if (state == QLatin1String("PENDING") || state == QLatin1String("EXPECTED")) {
        return QStringLiteral("pending");
    }
    return QStringLiteral("failure");
}

QString checkRunState(const QString& status, const QString& conclusion)
{
    if (status != QLatin1String("COMPLETED")) {
        return QStringLiteral("pending");
    }
    if (conclusion == QLatin1String("FAILURE") || conclusion == QLatin1String("TIMED_OUT")
        || conclusion == QLatin1String("CANCELLED") || conclusion == QLatin1String("ACTION_REQUIRED")
        || conclusion == QLatin1String("STARTUP_FAILURE") || conclusion == QLatin1String("STALE")) {
        return QStringLiteral("failure");
    }
    return conclusion.toLower();
}

QList<protocol::PullRequestCheck> checksOf(const QJsonObject& node)
{
    QList<protocol::PullRequestCheck> checks;
    const QJsonArray commits = node.value(QStringLiteral("commits")).toObject().value(QStringLiteral("nodes")).toArray();
    if (commits.isEmpty()) {
        return checks;
    }
    const QJsonObject commit = commits.first().toObject().value(QStringLiteral("commit")).toObject();
    const QJsonArray contexts = commit.value(QStringLiteral("statusCheckRollup")).toObject()
                                    .value(QStringLiteral("contexts")).toObject()
                                    .value(QStringLiteral("nodes")).toArray();
    for (const QJsonValue& value : contexts) {
        const QJsonObject item = value.toObject();
        protocol::PullRequestCheck check;
        if (item.contains(QStringLiteral("context"))) {
            check.name = item.value(QStringLiteral("context")).toString();
            check.state = statusContextState(item.value(QStringLiteral("state")).toString());
            check.url = item.value(QStringLiteral("targetUrl")).toString();
        } else {
            check.name = item.value(QStringLiteral("name")).toString();
            check.state = checkRunState(item.value(QStringLiteral("status")).toString(),
                                        item.value(QStringLiteral("conclusion")).toString());
            check.url = item.value(QStringLiteral("detailsUrl")).toString();
        }
        checks.append(check);
    }
    return checks;
}

QString aggregateChecks(const QList<protocol::PullRequestCheck>& checks)
{
    if (checks.isEmpty()) {
        return QStringLiteral("none");
    }
    bool pending = false;
    for (const protocol::PullRequestCheck& check : checks) {
        if (check.state == QLatin1String("failure")) {
            return QStringLiteral("failing");
        }
        pending = pending || check.state == QLatin1String("pending");
    }
    return pending ? QStringLiteral("pending") : QStringLiteral("passing");
}

QList<protocol::PullRequestReview> reviewsOf(const QJsonObject& node)
{
    QList<protocol::PullRequestReview> reviews;
    for (const QJsonValue& value : node.value(QStringLiteral("reviews")).toObject().value(QStringLiteral("nodes")).toArray()) {
        const QJsonObject item = value.toObject();
        protocol::PullRequestReview review;
        review.author = item.value(QStringLiteral("author")).toObject().value(QStringLiteral("login")).toString();
        review.state = item.value(QStringLiteral("state")).toString().toLower();
        review.submittedAt = item.value(QStringLiteral("submittedAt")).toString();
        reviews.append(review);
    }
    return reviews;
}

protocol::PullRequestComment commentFrom(const QJsonObject& item)
{
    protocol::PullRequestComment comment;
    comment.author = item.value(QStringLiteral("author")).toObject().value(QStringLiteral("login")).toString();
    comment.path = item.value(QStringLiteral("path")).toString();
    comment.line = item.value(QStringLiteral("line")).toInt();
    comment.body = item.value(QStringLiteral("body")).toString();
    comment.diffHunk = item.value(QStringLiteral("diffHunk")).toString();
    comment.url = item.value(QStringLiteral("url")).toString();
    comment.createdAt = item.value(QStringLiteral("createdAt")).toString();
    return comment;
}

QList<protocol::PullRequestComment> commentsOf(const QJsonObject& node)
{
    QList<protocol::PullRequestComment> comments;
    for (const QJsonValue& thread : node.value(QStringLiteral("reviewThreads")).toObject()
                                        .value(QStringLiteral("nodes")).toArray()) {
        for (const QJsonValue& value : thread.toObject().value(QStringLiteral("comments")).toObject()
                                           .value(QStringLiteral("nodes")).toArray()) {
            comments.append(commentFrom(value.toObject()));
        }
    }
    for (const QJsonValue& value : node.value(QStringLiteral("comments")).toObject().value(QStringLiteral("nodes")).toArray()) {
        comments.append(commentFrom(value.toObject()));
    }
    std::stable_sort(comments.begin(), comments.end(),
                     [](const protocol::PullRequestComment& a, const protocol::PullRequestComment& b) {
                         return a.createdAt < b.createdAt;
                     });
    return comments;
}

QString threadsQuery(int number)
{
    return QStringLiteral(
               "query($owner: String!, $name: String!) {\n"
               "  repository(owner: $owner, name: $name) {\n"
               "    pullRequest(number: %1) {\n"
               "      reviewThreads(first: 100) { nodes {\n"
               "        path line originalLine diffSide isResolved isOutdated\n"
               "        comments(first: 50) { nodes { author { login } body createdAt url } }\n"
               "      } }\n"
               "    }\n"
               "  }\n"
               "}")
        .arg(number);
}

QList<protocol::PullRequestThread> threadsOf(const QJsonObject& pullRequest)
{
    QList<protocol::PullRequestThread> threads;
    for (const QJsonValue& value : pullRequest.value(QStringLiteral("reviewThreads")).toObject()
                                       .value(QStringLiteral("nodes")).toArray()) {
        const QJsonObject item = value.toObject();
        const QJsonArray comments = item.value(QStringLiteral("comments")).toObject()
                                        .value(QStringLiteral("nodes")).toArray();
        protocol::PullRequestThread thread;
        thread.path = item.value(QStringLiteral("path")).toString();
        thread.line = item.value(QStringLiteral("line")).toInt();
        thread.originalLine = item.value(QStringLiteral("originalLine")).toInt();
        thread.side = item.value(QStringLiteral("diffSide")).toString();
        thread.resolved = item.value(QStringLiteral("isResolved")).toBool();
        thread.outdated = item.value(QStringLiteral("isOutdated")).toBool();
        if (!comments.isEmpty()) {
            thread.url = comments.first().toObject().value(QStringLiteral("url")).toString();
        }
        for (const QJsonValue& commentValue : comments) {
            const QJsonObject comment = commentValue.toObject();
            protocol::PullRequestThreadComment threadComment;
            threadComment.author = comment.value(QStringLiteral("author")).toObject().value(QStringLiteral("login")).toString();
            threadComment.body = comment.value(QStringLiteral("body")).toString();
            threadComment.createdAt = comment.value(QStringLiteral("createdAt")).toString();
            thread.comments.append(threadComment);
        }
        threads.append(thread);
    }
    return threads;
}

QString graphqlQuery(const QList<int>& numbers)
{
    QString query = QStringLiteral("query($owner: String!, $name: String!) {\n  repository(owner: $owner, name: $name) {\n");
    for (const int number : numbers) {
        const QString alias = QStringLiteral("pr%1").arg(number);
        query += QStringLiteral(
            "    %1: pullRequest(number: %2) {\n"
            "      title url state isDraft mergeable headRefName headRefOid baseRefName updatedAt closedAt reviewDecision\n"
            "      commits(last: 1) { nodes { commit { statusCheckRollup { state contexts(first: 50) { nodes {\n"
            "        ... on CheckRun { name conclusion status detailsUrl }\n"
            "        ... on StatusContext { context state targetUrl }\n"
            "      } } } } } }\n"
            "      reviews(last: 20) { nodes { author { login } state submittedAt } }\n"
            "      reviewThreads(last: 50) { nodes { comments(last: 10) { nodes {\n"
            "        author { login } path line body diffHunk url createdAt\n"
            "      } } } }\n"
            "      comments(last: 20) { nodes { author { login } body url createdAt } }\n"
            "    }\n")
                     .arg(alias, QString::number(number));
    }
    query += QStringLiteral("  }\n}");
    return query;
}

}

QDateTime parseIso(const QString& text)
{
    const QDateTime parsed = QDateTime::fromString(text, Qt::ISODateWithMs);
    return parsed.isValid() ? parsed : QDateTime::fromString(text, Qt::ISODate);
}

bool isAfterIso(const QString& when, const QString& since)
{
    const QDateTime a = parseIso(when);
    const QDateTime b = parseIso(since);
    return a.isValid() && b.isValid() && a > b;
}

std::optional<PullRequestRef> parsePullRequestRef(const QString& text)
{
    static const QRegularExpression url(
        QStringLiteral(R"(^(?:https?://)?(?:www\.)?github\.com/([A-Za-z0-9_.-]+)/([A-Za-z0-9_.-]+)/pull/(\d+)(?:[/?#].*)?$)"));
    static const QRegularExpression slug(QStringLiteral(R"(^([A-Za-z0-9_.-]+)/([A-Za-z0-9_.-]+)#(\d+)$)"));
    const QString trimmed = text.trimmed();
    QRegularExpressionMatch match = url.match(trimmed);
    if (!match.hasMatch()) {
        match = slug.match(trimmed);
    }
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    bool ok = false;
    const int number = match.captured(3).toInt(&ok);
    if (!ok || number <= 0) {
        return std::nullopt;
    }
    return PullRequestRef {match.captured(1) + QLatin1Char('/') + match.captured(2), number};
}

protocol::PullRequest pullRequestFromGraphql(const QString& repo, int number, const QJsonObject& node)
{
    protocol::PullRequest pr;
    pr.repo = repo;
    pr.number = number;
    pr.url = node.value(QStringLiteral("url")).toString();
    pr.title = node.value(QStringLiteral("title")).toString();
    pr.headRef = node.value(QStringLiteral("headRefName")).toString();
    pr.headOid = node.value(QStringLiteral("headRefOid")).toString();
    pr.baseRef = node.value(QStringLiteral("baseRefName")).toString();
    pr.state = stateFrom(node.value(QStringLiteral("state")).toString());
    pr.draft = node.value(QStringLiteral("isDraft")).toBool();
    pr.mergeable = mergeableFrom(node.value(QStringLiteral("mergeable")).toString());
    pr.review = reviewFrom(node.value(QStringLiteral("reviewDecision")).toString());
    pr.checkList = checksOf(node);
    pr.checks = aggregateChecks(pr.checkList);
    pr.reviews = reviewsOf(node);
    pr.comments = commentsOf(node);
    pr.updatedAt = node.value(QStringLiteral("updatedAt")).toString();
    pr.closedAt = node.value(QStringLiteral("closedAt")).toString();
    return pr;
}

struct PrSyncRun {
    PrSyncJob job;
    PrSyncOutcome outcome;
    QMap<QString, QList<int>> repos;
    QList<QString> repoOrder;
};

struct PrSyncSearch {
    QList<PrSyncWorktree> worktrees;
    PrSyncCandidates outcome;
    QMap<QString, QString> defaultBranches;
    PrSync::CandidatesHandler done;
};

PrSync::PrSync(QObject* parent) : QObject(parent), m_timer(new QTimer(this))
{
    m_programOverride = QProcessEnvironment::systemEnvironment().value(QStringLiteral("BELKA_GH_PROGRAM"));
    m_timer->setInterval(kSlowIntervalMs);
    connect(m_timer, &QTimer::timeout, this, &PrSync::requestAll);
    m_timer->start();
}

PrSync::~PrSync() = default;

void PrSync::setJobProvider(JobProvider provider)
{
    m_jobProvider = std::move(provider);
}

void PrSync::setSpacesProvider(SpacesProvider provider)
{
    m_spacesProvider = std::move(provider);
}

void PrSync::setResultHandler(ResultHandler handler)
{
    m_resultHandler = std::move(handler);
}

void PrSync::setProgramOverride(const QString& program)
{
    m_programOverride = program;
}

void PrSync::setWindowWatching(bool watching)
{
    const int interval = watching ? kFastIntervalMs : kSlowIntervalMs;
    if (m_timer->interval() != interval) {
        m_timer->setInterval(interval);
    }
}

QString PrSync::ghProgram() const
{
    return m_programOverride.isEmpty() ? QStringLiteral("gh") : m_programOverride;
}

void PrSync::request(const QString& spaceId)
{
    if (!m_queue.contains(spaceId)) {
        m_queue.append(spaceId);
    }
    startNext();
}

void PrSync::requestAll()
{
    if (!m_spacesProvider) {
        return;
    }
    for (const QString& spaceId : m_spacesProvider()) {
        if (!m_queue.contains(spaceId)) {
            m_queue.append(spaceId);
        }
    }
    startNext();
}

void PrSync::startNext()
{
    while (!m_running && !m_queue.isEmpty()) {
        const QString spaceId = m_queue.takeFirst();
        if (!m_jobProvider) {
            continue;
        }
        const std::optional<PrSyncJob> job = m_jobProvider(spaceId);
        if (!job) {
            continue;
        }
        m_running = true;
        auto run = std::make_shared<PrSyncRun>();
        run->job = *job;
        run->outcome.spaceId = job->spaceId;
        fetch(run);
    }
}

void PrSync::findCandidates(const QList<PrSyncWorktree>& worktrees, CandidatesHandler done)
{
    auto search = std::make_shared<PrSyncSearch>();
    search->worktrees = worktrees;
    search->done = std::move(done);
    searchWorktree(search, 0);
}

void PrSync::searchWorktree(const std::shared_ptr<PrSyncSearch>& search, int index)
{
    if (index >= search->worktrees.size()) {
        search->done(search->outcome);
        return;
    }
    const PrSyncWorktree worktree = search->worktrees.at(index);
    QPointer<PrSync> self(this);
    runProcess(this, QStringLiteral("git"), {QStringLiteral("-C"), worktree.path, QStringLiteral("rev-parse"),
                                            QStringLiteral("--abbrev-ref"), QStringLiteral("HEAD")},
               worktree.path, [self, search, index, worktree](const ProcessResult& branchResult) {
                   if (!self) {
                       return;
                   }
                   const QString branch = branchResult.out;
                   if (!branchResult.ok || isNotWorkBranch(branch)) {
                       self->searchWorktree(search, index + 1);
                       return;
                   }
                   self->resolveRepo(search, index, worktree, branch);
               });
}

void PrSync::resolveRepo(const std::shared_ptr<PrSyncSearch>& search, int index, const PrSyncWorktree& worktree,
                         const QString& branch)
{
    QPointer<PrSync> self(this);
    runProcess(this, QStringLiteral("git"),
               {QStringLiteral("-C"), worktree.path, QStringLiteral("rev-parse"), QStringLiteral("--path-format=absolute"),
                QStringLiteral("--git-common-dir")},
               worktree.path, [self, search, index, worktree, branch](const ProcessResult& commonResult) {
                   if (!self) {
                       return;
                   }
                   if (!commonResult.ok) {
                       self->searchWorktree(search, index + 1);
                       return;
                   }
                   const QString repoKey = commonResult.out;
                   if (search->defaultBranches.contains(repoKey)) {
                       self->listCandidate(search, index, worktree, branch, search->defaultBranches.value(repoKey));
                       return;
                   }
                   runProcess(self, self->ghProgram(),
                              {QStringLiteral("repo"), QStringLiteral("view"), QStringLiteral("--json"),
                               QStringLiteral("defaultBranchRef")},
                              worktree.path,
                              [self, search, index, worktree, branch, repoKey](const ProcessResult& viewResult) {
                                  if (!self) {
                                      return;
                                  }
                                  if (viewResult.ok) {
                                      search->defaultBranches.insert(
                                          repoKey, QJsonDocument::fromJson(viewResult.out.toUtf8()).object()
                                                       .value(QStringLiteral("defaultBranchRef")).toObject()
                                                       .value(QStringLiteral("name")).toString());
                                  } else {
                                      const QString code = ghErrorCode(viewResult);
                                      if (isFatalGhError(code)) {
                                          search->outcome.errorCode = code;
                                          search->outcome.errorMessage = ghMessage(viewResult);
                                          search->done(search->outcome);
                                          return;
                                      }
                                      search->defaultBranches.insert(repoKey, QString());
                                  }
                                  self->listCandidate(search, index, worktree, branch, search->defaultBranches.value(repoKey));
                              });
               });
}

void PrSync::listCandidate(const std::shared_ptr<PrSyncSearch>& search, int index, const PrSyncWorktree& worktree,
                           const QString& branch, const QString& defaultBranch)
{
    if (branch == defaultBranch) {
        searchWorktree(search, index + 1);
        return;
    }
    QPointer<PrSync> self(this);
    runProcess(this, ghProgram(),
               {QStringLiteral("pr"), QStringLiteral("list"), QStringLiteral("--head"), branch,
                QStringLiteral("--state"), QStringLiteral("open"), QStringLiteral("--json"),
                QStringLiteral("number,url,title,headRefName"), QStringLiteral("--limit"), QStringLiteral("1")},
               worktree.path, [self, search, index, worktree](const ProcessResult& listResult) {
                   if (!self) {
                       return;
                   }
                   if (!listResult.ok) {
                       const QString code = ghErrorCode(listResult);
                       if (isFatalGhError(code)) {
                           search->outcome.errorCode = code;
                           search->outcome.errorMessage = ghMessage(listResult);
                           search->done(search->outcome);
                           return;
                       }
                       self->searchWorktree(search, index + 1);
                       return;
                   }
                   const QJsonArray found = QJsonDocument::fromJson(listResult.out.toUtf8()).array();
                   if (!found.isEmpty()) {
                       const QJsonObject item = found.first().toObject();
                       const QString url = item.value(QStringLiteral("url")).toString();
                       const std::optional<PullRequestRef> ref = parsePullRequestRef(url);
                       const bool seen = ref && std::any_of(search->outcome.candidates.cbegin(), search->outcome.candidates.cend(),
                                                            [&ref](const protocol::PullRequestCandidate& known) {
                                                                return known.repo == ref->repo && known.number == ref->number;
                                                            });
                       if (ref && !seen) {
                           protocol::PullRequestCandidate candidate;
                           candidate.terminalId = worktree.terminalId;
                           candidate.agentName = worktree.agentName;
                           candidate.repo = ref->repo;
                           candidate.number = ref->number;
                           candidate.url = url;
                           candidate.title = item.value(QStringLiteral("title")).toString();
                           candidate.headRef = item.value(QStringLiteral("headRefName")).toString();
                           search->outcome.candidates.append(candidate);
                       }
                   }
                   self->searchWorktree(search, index + 1);
               });
}

void PrSync::fetch(const std::shared_ptr<PrSyncRun>& run)
{
    auto add = [&run](const QString& repo, int number) {
        if (!run->repos.contains(repo)) {
            run->repoOrder.append(repo);
        }
        QList<int>& numbers = run->repos[repo];
        if (!numbers.contains(number)) {
            numbers.append(number);
        }
    };
    for (const PrSyncTarget& target : run->job.targets) {
        add(target.repo, target.number);
    }
    fetchRepo(run, 0);
}

void PrSync::fetchRepo(const std::shared_ptr<PrSyncRun>& run, int index)
{
    if (index >= run->repoOrder.size()) {
        finish(run);
        return;
    }
    const QString repo = run->repoOrder.at(index);
    const QList<int> numbers = run->repos.value(repo);
    const QStringList slug = repo.split(QLatin1Char('/'));
    if (slug.size() != 2) {
        fetchRepo(run, index + 1);
        return;
    }
    QPointer<PrSync> self(this);
    runProcess(this, ghProgram(),
               {QStringLiteral("api"), QStringLiteral("graphql"),
                QStringLiteral("-f"), QStringLiteral("owner=") + slug.at(0),
                QStringLiteral("-f"), QStringLiteral("name=") + slug.at(1),
                QStringLiteral("-f"), QStringLiteral("query=") + graphqlQuery(numbers)},
               QString(), [self, run, index, repo, numbers](const ProcessResult& result) {
                   if (!self) {
                       return;
                   }
                   if (!result.ok) {
                       const QString code = ghErrorCode(result);
                       if (run->outcome.errorCode.isEmpty()) {
                           run->outcome.errorCode = code;
                           run->outcome.errorMessage = ghMessage(result);
                       }
                       if (isFatalGhError(code)) {
                           self->finish(run);
                           return;
                       }
                   }
                   const QJsonObject repository = QJsonDocument::fromJson(result.out.toUtf8()).object()
                                                      .value(QStringLiteral("data")).toObject()
                                                      .value(QStringLiteral("repository")).toObject();
                   for (const int number : numbers) {
                       const QJsonObject node = repository.value(QStringLiteral("pr%1").arg(number)).toObject();
                       if (!node.isEmpty()) {
                           run->outcome.pullRequests.append(pullRequestFromGraphql(repo, number, node));
                       }
                   }
                   self->fetchRepo(run, index + 1);
               });
}

void PrSync::fetchThreads(const QString& repo, int number, const QString& lastSeenAt, ThreadsHandler done)
{
    const QStringList slug = repo.split(QLatin1Char('/'));
    if (slug.size() != 2) {
        done(PrSyncThreads {});
        return;
    }
    QPointer<PrSync> self(this);
    runProcess(this, ghProgram(),
               {QStringLiteral("api"), QStringLiteral("graphql"),
                QStringLiteral("-f"), QStringLiteral("owner=") + slug.at(0),
                QStringLiteral("-f"), QStringLiteral("name=") + slug.at(1),
                QStringLiteral("-f"), QStringLiteral("query=") + threadsQuery(number)},
               QString(), [self, done, lastSeenAt](const ProcessResult& result) {
                   if (!self) {
                       return;
                   }
                   PrSyncThreads outcome;
                   if (!result.ok) {
                       outcome.errorCode = ghErrorCode(result);
                       outcome.errorMessage = ghMessage(result);
                       done(outcome);
                       return;
                   }
                   const QJsonObject node = QJsonDocument::fromJson(result.out.toUtf8()).object()
                                                .value(QStringLiteral("data")).toObject()
                                                .value(QStringLiteral("repository")).toObject()
                                                .value(QStringLiteral("pullRequest")).toObject();
                   outcome.found = !node.isEmpty();
                   outcome.threads = threadsOf(node);
                   for (protocol::PullRequestThread& thread : outcome.threads) {
                       for (protocol::PullRequestThreadComment& comment : thread.comments) {
                           comment.isNew = isAfterIso(comment.createdAt, lastSeenAt);
                       }
                   }
                   done(outcome);
               });
}

void PrSync::finish(const std::shared_ptr<PrSyncRun>& run)
{
    if (m_resultHandler) {
        m_resultHandler(run->outcome);
    }
    m_running = false;
    startNext();
}

}
