#pragma once

#include "protocol/protocol.h"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

class QTimer;

namespace belka::server {

struct PullRequestRef {
    QString repo;
    int number = 0;
};

std::optional<PullRequestRef> parsePullRequestRef(const QString& text);

QDateTime parseIso(const QString& text);
bool isAfterIso(const QString& when, const QString& since);

protocol::PullRequest pullRequestFromGraphql(const QString& repo, int number, const QJsonObject& node);

struct PrSyncTarget {
    QString repo;
    int number = 0;
};

struct PrSyncWorktree {
    QString terminalId;
    QString agentName;
    QString path;
};

struct PrSyncJob {
    QString spaceId;
    QList<PrSyncTarget> targets;
};

struct PrSyncOutcome {
    QString spaceId;
    QList<protocol::PullRequest> pullRequests;
    QString errorCode;
    QString errorMessage;
};

struct PrSyncCandidates {
    QList<protocol::PullRequestCandidate> candidates;
    QString errorCode;
    QString errorMessage;
};

struct PrSyncThreads {
    bool found = false;
    QList<protocol::PullRequestThread> threads;
    QString errorCode;
    QString errorMessage;
};

struct PrSyncRun;
struct PrSyncSearch;

class PrSync : public QObject {
    Q_OBJECT

public:
    using JobProvider = std::function<std::optional<PrSyncJob>(const QString& spaceId)>;
    using SpacesProvider = std::function<QStringList()>;
    using ResultHandler = std::function<void(const PrSyncOutcome& outcome)>;
    using CandidatesHandler = std::function<void(const PrSyncCandidates& candidates)>;
    using ThreadsHandler = std::function<void(const PrSyncThreads& threads)>;

    explicit PrSync(QObject* parent = nullptr);
    ~PrSync() override;

    void setJobProvider(JobProvider provider);
    void setSpacesProvider(SpacesProvider provider);
    void setResultHandler(ResultHandler handler);
    void setProgramOverride(const QString& program);
    void setWindowWatching(bool watching);

    void request(const QString& spaceId);
    void requestAll();
    void findCandidates(const QList<PrSyncWorktree>& worktrees, CandidatesHandler done);
    void fetchThreads(const QString& repo, int number, const QString& lastSeenAt, ThreadsHandler done);

private:
    void startNext();
    void searchWorktree(const std::shared_ptr<PrSyncSearch>& search, int index);
    void resolveRepo(const std::shared_ptr<PrSyncSearch>& search, int index, const PrSyncWorktree& worktree,
                     const QString& branch);
    void listCandidate(const std::shared_ptr<PrSyncSearch>& search, int index, const PrSyncWorktree& worktree,
                       const QString& branch, const QString& defaultBranch);
    void fetch(const std::shared_ptr<PrSyncRun>& run);
    void fetchRepo(const std::shared_ptr<PrSyncRun>& run, int index);
    void finish(const std::shared_ptr<PrSyncRun>& run);
    QString ghProgram() const;

    QString m_programOverride;
    QStringList m_queue;
    bool m_running = false;
    JobProvider m_jobProvider;
    SpacesProvider m_spacesProvider;
    ResultHandler m_resultHandler;
    QTimer* m_timer = nullptr;
};

}
