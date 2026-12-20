#pragma once

#include "protocol/protocol.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace belka::server {

struct StoredTerminal {
    protocol::Terminal terminal;
    QStringList command;
};

struct StoredPullRequest {
    protocol::PullRequest pullRequest;
    QString lastSeenAt;
    bool reopened = false;
};

class Store {
public:
    explicit Store(const QString& dataDir);
    ~Store();

    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    bool isOpen() const;
    QString errorText() const;

    QString nextId(const QString& prefix);

    QList<protocol::Space> loadSpaces() const;
    QList<StoredTerminal> loadTerminals() const;

    bool saveSpace(const protocol::Space& space);
    bool deleteSpace(const QString& spaceId);
    bool saveTerminal(const StoredTerminal& terminal);
    bool deleteTerminal(const QString& terminalId);

    QList<protocol::Note> loadNotes(const QString& boardId) const;
    QList<protocol::Note> loadDoneNotes(const QString& boardId) const;
    std::optional<protocol::Note> loadNote(const QString& noteId) const;
    bool saveNote(const protocol::Note& note);
    bool markNoteDone(const QString& noteId, const QString& doneAt, const QString& doneBy);
    bool deleteNote(const QString& noteId);
    bool deleteNotesOfBoard(const QString& boardId);

    bool beginTransaction();
    bool commitTransaction();
    void rollbackTransaction();

    QList<protocol::Activity> loadActivities(const QString& spaceId) const;
    std::optional<protocol::Activity> loadActivity(const QString& activityId) const;
    bool saveActivity(const protocol::Activity& activity);
    bool deleteActivity(const QString& activityId);
    bool deleteActivitiesOfTerminal(const QString& terminalId);
    bool deleteActivitiesOfSpace(const QString& spaceId);

    QList<StoredPullRequest> loadPullRequests(const QString& spaceId, bool closed) const;
    std::optional<StoredPullRequest> loadPullRequest(const QString& prId) const;
    std::optional<StoredPullRequest> findPullRequest(const QString& spaceId, const QString& repo, int number) const;
    bool savePullRequest(const StoredPullRequest& stored);
    bool deletePullRequest(const QString& prId);
    bool deletePullRequestsOfSpace(const QString& spaceId);
    bool clearPullRequestsTerminal(const QString& terminalId);

    QList<protocol::AgentWorktree> loadAgentWorktrees(const QString& terminalId) const;
    QList<protocol::AgentWorktree> loadAgentWorktreesOfSpace(const QString& spaceId) const;
    bool saveAgentWorktree(const protocol::AgentWorktree& worktree);
    bool deleteAgentWorktree(const QString& terminalId, const QString& path);
    bool deleteAgentWorktreesOfTerminal(const QString& terminalId);
    bool deleteAgentWorktreesOfSpace(const QString& spaceId);

private:
    bool open(const QString& path);
    bool createSchema();
    bool addColumnIfMissing(const QString& table, const QString& column, const QString& definition);
    QList<protocol::Note> loadNotesByDoneState(const QString& boardId, bool done) const;

    QString m_connectionName;
    QString m_error;
    bool m_open = false;
};

}
