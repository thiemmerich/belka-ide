#pragma once

#include "protocol/protocol.h"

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

protocol::PullRequest pullRequestFromGraphql(const QString& repo, int number, const QJsonObject& node);

struct PrSyncTarget {
    QString repo;
    int number = 0;
};

struct PrSyncWorktree {
    QString terminalId;
    QString path;
};

struct PrSyncJob {
    QString spaceId;
    QList<PrSyncTarget> targets;
    QList<PrSyncWorktree> worktrees;
};

struct PrSyncDiscovery {
    QString terminalId;
    QString repo;
    int number = 0;
    QString url;
};

struct PrSyncOutcome {
    QString spaceId;
    QList<PrSyncDiscovery> discovered;
    QList<protocol::PullRequest> pullRequests;
    QString errorCode;
    QString errorMessage;
};

struct PrSyncRun;

class PrSync : public QObject {
    Q_OBJECT

public:
    using JobProvider = std::function<std::optional<PrSyncJob>(const QString& spaceId)>;
    using SpacesProvider = std::function<QStringList()>;
    using ResultHandler = std::function<void(const PrSyncOutcome& outcome)>;

    explicit PrSync(QObject* parent = nullptr);
    ~PrSync() override;

    void setJobProvider(JobProvider provider);
    void setSpacesProvider(SpacesProvider provider);
    void setResultHandler(ResultHandler handler);
    void setProgramOverride(const QString& program);
    void setWindowWatching(bool watching);

    void request(const QString& spaceId);
    void requestAll();

private:
    void startNext();
    void discover(const std::shared_ptr<PrSyncRun>& run, int index);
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
