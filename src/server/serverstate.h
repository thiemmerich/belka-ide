#pragma once

#include "protocol/protocol.h"
#include "server/prsync.h"
#include "server/store.h"

#include <QByteArray>
#include <QSet>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <QDeadlineTimer>
#include <QElapsedTimer>

#include <memory>
#include <optional>
#include <optional>
#include <optional>
#include <utility>

class QTimer;

namespace belka::server {

inline constexpr const char* kServerVersion = BELKA_VERSION;

struct Empty {};

struct NotePatch {
    std::optional<QString> title;
    std::optional<QString> body;
    std::optional<QString> color;
    std::optional<QString> assignee;
    std::optional<QStringList> tags;
    std::optional<QStringList> links;
    std::optional<bool> locked;
};

struct Problem {
    QString key;
    QString message;

    explicit operator bool() const { return !key.isEmpty(); }
};

template <typename T>
struct Result {
    T value {};
    QString code;
    QString key;
    QString message;

    bool ok() const { return code.isEmpty(); }

    static Result success(T result) { return Result {std::move(result), {}, {}, {}}; }
    static Result failure(QString errorCode, QString errorKey, QString errorMessage)
    {
        return Result {T {}, std::move(errorCode), std::move(errorKey), std::move(errorMessage)};
    }
};

class TerminalSession;

class ServerState : public QObject {
    Q_OBJECT

public:
    ServerState(const QString& dataDir, const QString& socketPath, QObject* parent = nullptr);
    ~ServerState() override;

    bool isReady() const;
    QString errorText() const;

    protocol::Snapshot snapshot() const;

    Result<protocol::Space> createSpace(const QString& name, const QString& cwd);
    Result<protocol::Space> renameSpace(const QString& spaceId, const QString& name);
    Result<protocol::Space> configureSpace(const QString& spaceId, const QStringList& worktreePatterns,
                                           const std::optional<QString>& cwd = std::nullopt);
    Result<Empty> closeSpace(const QString& spaceId);

    Result<protocol::Terminal> createTerminal(const QString& spaceId, const QString& name, const QString& cwd,
                                              const QStringList& command, int cols, int rows);
    Result<protocol::Terminal> renameTerminal(const QString& terminalId, const QString& name);
    Result<Empty> closeTerminal(const QString& terminalId);
    Result<Empty> resizeTerminal(const QString& terminalId, int cols, int rows);
    Result<protocol::Terminal> restartTerminal(const QString& terminalId, bool resume, int cols, int rows);
    Result<QString> readTerminal(const QString& terminalId, int lines) const;
    Result<Empty> prompt(const QString& terminalId, const QString& text);
    Result<Empty> report(const QString& terminalId, const QString& status, const QString& agentSession);

    Result<QList<protocol::Note>> listNotes(const QString& boardId) const;
    Result<protocol::Note> createNote(protocol::Note draft);
    Result<protocol::Note> updateNote(const QString& noteId, const NotePatch& patch);
    Result<protocol::Note> moveNote(const QString& noteId, int x, int y);
    Result<QList<protocol::Note>> enqueueNote(const QString& noteId);
    Result<QList<protocol::Note>> reorderNote(const QString& noteId, int position);
    Result<QList<protocol::Note>> dequeueNote(const QString& noteId, int x, int y);
    Result<QString> doneNote(const QString& noteId, const QString& actorTerminalId);
    Result<QList<protocol::Note>> listDoneNotes(const QString& boardId) const;
    Result<protocol::Note> reopenNote(const QString& noteId);
    Result<protocol::Note> undoNote(const QString& undoToken);
    Result<protocol::Terminal> setTerminalPermissions(const QString& terminalId, bool canWriteGeneral);
    Result<protocol::Terminal> setTerminalManager(const QString& terminalId, bool manager);
    Result<protocol::Terminal> startAgent(const QString& terminalId,
                                          const std::optional<QStringList>& agentCommand = std::nullopt);
    Result<protocol::Terminal> forgetAgentCommand(const QString& terminalId);
    Result<Empty> stopAgent(const QString& terminalId);
    Result<Empty> clearAgent(const QString& terminalId);
    QString noteBoard(const QString& noteId) const;
    QString undoBoard(const QString& undoToken) const;
    bool noteLocked(const QString& noteId) const;
    bool undoLocked(const QString& undoToken) const;
    void setUndoWindowMs(int milliseconds);

    Result<QList<protocol::Activity>> listActivities(const QString& spaceId) const;
    Result<protocol::Activity> createActivity(const QString& terminalId, const QString& text, bool current,
                                              const QString& author);
    Result<protocol::Activity> startActivity(const QString& activityId);
    Result<QString> doneActivity(const QString& activityId, const QString& actorTerminalId);
    Result<protocol::Activity> undoActivity(const QString& undoToken);
    Result<Empty> deleteActivity(const QString& activityId, const QString& actorTerminalId);
    QString activityTerminal(const QString& activityId) const;
    QString activityUndoTerminal(const QString& undoToken) const;

    Result<QList<protocol::AgentWorktree>> listAgentWorktrees(const QString& spaceId) const;
    Result<QList<protocol::AgentWorktree>> setAgentWorktree(const QString& terminalId, const QString& path,
                                                            const QString& base);
    Result<QList<protocol::AgentWorktree>> clearAgentWorktree(const QString& terminalId, const QString& path);

    Result<QList<protocol::PullRequest>> listPullRequests(const QString& spaceId, bool closed) const;
    Result<protocol::PullRequest> addPullRequest(const QString& spaceId, const QString& url, const QString& terminalId);
    Result<Empty> removePullRequest(const QString& prId);
    Result<protocol::PullRequest> markPullRequestSeen(const QString& prId);
    Result<protocol::PullRequest> reopenPullRequest(const QString& prId);
    Result<Empty> refreshPullRequests(const QString& spaceId);
    using PullRequestCandidatesDone = std::function<void(const Result<QList<protocol::PullRequestCandidate>>& result)>;
    void discoverPullRequests(const QString& spaceId, PullRequestCandidatesDone done);
    using PullRequestThreadsDone = std::function<void(const Result<QList<protocol::PullRequestThread>>& result)>;
    void pullRequestThreads(const QString& prId, PullRequestThreadsDone done);
    void setPullRequestWatching(bool watching);
    QString pullRequestSpace(const QString& prId) const;

    Result<protocol::Terminal> findTerminal(const QString& terminalId) const;
    Result<protocol::Terminal> terminalByToken(const QString& token) const;
    TerminalSession* liveSession(const QString& terminalId) const;

    void shutdown();
    void setMcpConnected(const QString& terminalId, bool connected);

signals:
    void spaceCreated(const QJsonObject& data);
    void spaceUpdated(const QJsonObject& data);
    void spaceClosed(const QJsonObject& data);
    void terminalCreated(const QJsonObject& data);
    void terminalUpdated(const QJsonObject& data);
    void terminalClosed(const QJsonObject& data);
    void terminalStatusChanged(const QJsonObject& data);
    void noteCreated(const QJsonObject& data);
    void noteUpdated(const QJsonObject& data);
    void noteDone(const QJsonObject& data);
    void noteChanged(const QJsonObject& data);
    void activityChanged(const QJsonObject& data);
    void activityRemoved(const QJsonObject& data);
    void agentWorktreesChanged(const QJsonObject& data);
    void pullRequestChanged(const QJsonObject& data);
    void pullRequestRemoved(const QJsonObject& data);
    void pullRequestSyncError(const QJsonObject& data);

private:
    struct Entry {
        protocol::Terminal terminal;
        QStringList command;
        TerminalSession* session = nullptr;
        QByteArray token;
        QList<QByteArray> queuedPrompts;
        bool submitPending = false;
    };

    struct PendingUndo {
        protocol::Note note;
        QDeadlineTimer deadline;
    };

    struct PendingActivityUndo {
        protocol::Activity activity;
        QDeadlineTimer deadline;
    };

    struct MetaThrottle {
        QElapsedTimer sinceEmit;
        QTimer* trailing = nullptr;
        bool emitted = false;
        QString title;
        QString cwd;
    };

    bool boardExists(const QString& boardId) const;
    std::optional<PrSyncJob> pullRequestJob(const QString& spaceId) const;
    void applyPullRequestSync(const PrSyncOutcome& outcome);
    void purgeClosedPullRequests(const QString& spaceId);
    Result<Empty> typeIntoIdleAgent(const QString& terminalId, const QString& text);
    Result<QList<protocol::Note>> commitQueue(const QList<protocol::Note>& before, const QList<protocol::Note>& after,
                                              const QString& doneNoteId, const QString& doneBy = {});
    void forgetExpiredUndos();
    void forgetExpiredActivityUndos();
    void unmarkCurrentActivities(const QString& spaceId, const QString& terminalId, const QString& exceptId);
    TerminalSession* launch(const protocol::Terminal& terminal, const QStringList& command, const QByteArray& token);
    void retire(TerminalSession* session);
    bool persist(const Entry& entry);
    bool useAgentCommand(Entry& entry, const QStringList& command);
    void onStatusChanged(const QString& terminalId, TerminalSession* session, const QString& agent,
                         protocol::Status status, const QString& blockedReason);
    void onTitleChanged(const QString& terminalId, TerminalSession* session, const QString& title);
    void onForegroundCwdChanged(const QString& terminalId, TerminalSession* session, const QString& cwd);
    void onExited(const QString& terminalId, TerminalSession* session, int exitCode);
    void publishMeta(const QString& terminalId);
    void writePrompt(const QString& terminalId, const QByteArray& text);
    bool promptSessionIsCurrent(const QString& terminalId, const QPointer<TerminalSession>& session);
    void emitMeta(const QString& terminalId);
    void log(const QString& message) const;

    QString m_dataDir;
    QString m_socketPath;
    std::unique_ptr<Store> m_store;
    std::unique_ptr<PrSync> m_prSync;
    QSet<QString> m_prSyncErrors;
    QHash<QString, protocol::Space> m_spaces;
    QHash<QString, Entry> m_terminals;
    QHash<QString, PendingUndo> m_undos;
    QHash<QString, PendingActivityUndo> m_activityUndos;
    QHash<QString, MetaThrottle> m_metaThrottle;
    int m_undoWindowMs = 10000;
    bool m_ready = false;
    QString m_error;
};

}
