#pragma once

#include "backend/agentbackend.h"
#include "protocol/protocol.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QTimer>

#include <functional>

class QLocalSocket;

namespace belka::backend {

bool isServerOutdated(const QJsonObject& serverInfo, const QString& localExecutable);

// Texto de um erro do servidor: traduzido pelo key quando é conhecido; senão, o message como veio.
QString serverErrorText(const QJsonObject& error);

class BelkaBackend : public AgentBackend {
    Q_OBJECT

public:
    explicit BelkaBackend(QObject* parent = nullptr,
                          const QString& legacySocketPath = protocol::legacySocketPath());
    ~BelkaBackend() override;

    QString name() const override;
    void start() override;
    bool isConnected() const override;
    const model::Snapshot& snapshot() const override;

    QStringList attachCommand(const QString& paneId) const override;

    void createSpace(const QString& name, const QString& cwd, Done done) override;
    void renameSpace(const QString& workspaceId, const QString& name, Done done) override;
    bool supportsSpaceConfig() const override;
    void configureSpace(const QString& workspaceId, const QStringList& worktreePatterns, const QString& cwd,
                        Done done) override;
    void createTerminal(const QString& workspaceId, const QString& name, const QString& cwd,
                        const QString& agentKind, Done done) override;
    void renameTerminal(const QString& paneId, const QString& name, Done done) override;
    void prompt(const QString& paneId, const QString& text, Done done) override;

    bool supportsPlainTerminals() const override;
    void restartTerminal(const QString& paneId, bool resume, Done done) override;
    void closeTerminal(const QString& paneId, Done done) override;
    void setTerminalPermissions(const QString& paneId, bool canWriteGeneral, Done done) override;
    bool supportsAgentManager() const override;
    void setTerminalManager(const QString& paneId, bool manager, Done done) override;
    void forgetAgentCommand(const QString& paneId, Done done) override;
    bool supportsSpaceClose() const override;
    void closeSpace(const QString& workspaceId, Done done) override;
    void shutdownServer(Done done) override;
    void restartServer();
    QString serverVersion() const;
    bool outdated() const;
    bool isRestarting() const;

    bool supportsNotes() const override;
    void listNotes(const QString& boardId, NotesDone done) override;
    void listDoneNotes(const QString& boardId, NotesDone done) override;
    void reopenNote(const QString& noteId, NoteDone done) override;
    void createNote(const protocol::Note& note, NoteDone done) override;
    void updateNote(const protocol::Note& note, NoteDone done) override;
    void setNoteLocked(const protocol::Note& note, bool locked, NoteDone done) override;
    void moveNote(const QString& noteId, int x, int y, NoteDone done) override;
    void doneNote(const QString& noteId, Done done) override;
    void undoNote(const QString& undoToken, NoteDone done) override;
    void enqueueNote(const QString& noteId, NotesDone done) override;
    void reorderNote(const QString& noteId, int position, NotesDone done) override;
    void dequeueNote(const QString& noteId, int x, int y, NotesDone done) override;

    bool supportsActivities() const override;
    void listActivities(const QString& spaceId, ActivitiesDone done) override;
    void createActivity(const QString& terminalId, const QString& text, ActivityDone done) override;
    void startActivity(const QString& activityId, ActivityDone done) override;
    void doneActivity(const QString& activityId, Done done) override;
    void undoActivity(const QString& undoToken, ActivityDone done) override;
    void deleteActivity(const QString& activityId, Done done) override;

    bool supportsPullRequests() const override;
    void listPullRequests(const QString& spaceId, bool closed, PullRequestsDone done) override;
    void discoverPullRequests(const QString& spaceId, PullRequestCandidatesDone done) override;
    void pullRequestThreads(const QString& prId, PullRequestThreadsDone done) override;
    void addPullRequest(const QString& spaceId, const QString& url, PullRequestDone done,
                        const QString& terminalId = {}) override;
    void removePullRequest(const QString& prId, Done done) override;
    void markPullRequestSeen(const QString& prId, PullRequestDone done) override;
    void reopenPullRequest(const QString& prId, PullRequestDone done) override;
    void refreshPullRequests(const QString& spaceId, Done done) override;

    bool supportsAgentWorktrees() const override;
    void listAgentWorktrees(const QString& spaceId, WorktreesDone done) override;
    void setAgentWorktree(const QString& terminalId, const QString& path, const QString& base, WorktreesDone done) override;
    void clearAgentWorktree(const QString& terminalId, const QString& path, WorktreesDone done) override;

signals:
    void serverStateChanged();

private:
    using Reply = std::function<void(const QJsonObject& response)>;

    void connectSocket();
    void handleConnected();
    void checkServerInfo(const QJsonObject& response);
    void handleDisconnected();
    void handleSocketError();
    void handleConnectFailed();
    void handleRestartTimeout();
    void cancelRestart(const QString& message);
    void handleReadyRead();
    void handleLine(const QByteArray& line);
    void handleEvent(const QString& name, const QJsonObject& data);
    void applySnapshot(const QJsonObject& state);
    void rebuildSnapshot();
    bool updateTerminalOnly(const protocol::Terminal& terminal);
    bool patchAgent(const protocol::Terminal& terminal);
    void request(const QString& method, const QJsonObject& params, Reply reply);
    void failPending();

    QLocalSocket* m_socket = nullptr;
    QTimer m_retryTimer;
    QElapsedTimer m_lastLaunch;
    QByteArray m_pending;
    QString m_outdatedDetail;
    QString m_serverVersion;
    QTimer m_restartTimer;
    bool m_outdated = false;
    bool m_restarting = false;
    protocol::Snapshot m_state;
    model::Snapshot m_snapshot;
    QHash<int, Reply> m_replies;
    int m_nextId = 0;
    bool m_connected = false;
    bool m_warned = false;
    bool m_onLegacySocket = false;
    QString m_legacySocketPath;
    bool m_installWarned = false;
};

}
