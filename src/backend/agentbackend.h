#pragma once

#include "model/modeltypes.h"
#include "protocol/protocol.h"

#include <QCoreApplication>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace belka::backend {

using NotesDone = std::function<void(bool ok, const QList<protocol::Note>& notes, const QString& error)>;
using NoteDone = std::function<void(bool ok, const protocol::Note& note, const QString& error)>;
using WorktreesDone = std::function<void(bool ok, const QList<protocol::AgentWorktree>& worktrees, const QString& error)>;
using ActivitiesDone = std::function<void(bool ok, const QList<protocol::Activity>& activities, const QString& error)>;
using ActivityDone = std::function<void(bool ok, const protocol::Activity& activity, const QString& error)>;
using PullRequestsDone = std::function<void(bool ok, const QList<protocol::PullRequest>& prs, const QString& error)>;
using PullRequestDone = std::function<void(bool ok, const protocol::PullRequest& pr, const QString& error)>;
using PullRequestCandidatesDone =
    std::function<void(bool ok, const QList<protocol::PullRequestCandidate>& candidates, const QString& error)>;
using PullRequestThreadsDone =
    std::function<void(bool ok, const QList<protocol::PullRequestThread>& threads, const QString& error)>;
using Done = std::function<void(bool ok, const QString& id, const QString& error)>;

class AgentBackend : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    virtual QString name() const = 0;
    virtual void start() = 0;
    virtual bool isConnected() const = 0;
    virtual const model::Snapshot& snapshot() const = 0;

    virtual QStringList attachCommand(const QString& paneId) const = 0;

    virtual void createSpace(const QString& name, const QString& cwd, Done done) = 0;
    virtual void renameSpace(const QString& workspaceId, const QString& name, Done done) = 0;
    virtual bool supportsSpaceConfig() const { return false; }
    virtual void configureSpace(const QString& workspaceId, const QStringList& worktreePatterns,
                                const QString& cwd, Done done)
    {
        Q_UNUSED(worktreePatterns);
        Q_UNUSED(cwd);
        done(false, workspaceId, QCoreApplication::translate("AgentBackend", "not supported on this server"));
    }
    virtual void createTerminal(const QString& workspaceId, const QString& name, const QString& cwd,
                                const QString& agentKind, Done done) = 0;
    virtual void renameTerminal(const QString& paneId, const QString& name, Done done) = 0;
    virtual void prompt(const QString& paneId, const QString& text, Done done) = 0;

    virtual bool supportsPlainTerminals() const { return false; }
    virtual void restartTerminal(const QString& paneId, bool resume, Done done)
    {
        Q_UNUSED(paneId);
        Q_UNUSED(resume);
        done(false, {}, QCoreApplication::translate("AgentBackend", "not supported by this backend"));
    }
    virtual void closeTerminal(const QString& paneId, Done done)
    {
        Q_UNUSED(paneId);
        done(false, {}, QCoreApplication::translate("AgentBackend", "not supported by this backend"));
    }
    virtual bool supportsSpaceClose() const { return false; }
    virtual void closeSpace(const QString& workspaceId, Done done)
    {
        Q_UNUSED(workspaceId);
        done(false, {}, QCoreApplication::translate("AgentBackend", "not supported by this backend"));
    }
    virtual void shutdownServer(Done done) { done(false, {}, QCoreApplication::translate("AgentBackend", "not supported by this backend")); }

    virtual void setTerminalPermissions(const QString& paneId, bool canWriteGeneral, Done done)
    {
        Q_UNUSED(paneId); Q_UNUSED(canWriteGeneral);
        done(false, {}, unsupported());
    }
    virtual bool supportsAgentManager() const { return false; }
    virtual void setTerminalManager(const QString& paneId, bool manager, Done done)
    {
        Q_UNUSED(paneId); Q_UNUSED(manager);
        done(false, {}, unsupported());
    }
    virtual void forgetAgentCommand(const QString& paneId, Done done)
    {
        Q_UNUSED(paneId);
        done(false, {}, unsupported());
    }
    virtual bool supportsNotes() const { return false; }
    virtual void listNotes(const QString& boardId, NotesDone done) { Q_UNUSED(boardId); done(false, {}, unsupported()); }
    virtual void listDoneNotes(const QString& boardId, NotesDone done) { Q_UNUSED(boardId); done(false, {}, unsupported()); }
    virtual void reopenNote(const QString& noteId, NoteDone done) { Q_UNUSED(noteId); done(false, {}, unsupported()); }
    virtual void createNote(const protocol::Note& note, NoteDone done) { Q_UNUSED(note); done(false, {}, unsupported()); }
    virtual void updateNote(const protocol::Note& note, NoteDone done) { Q_UNUSED(note); done(false, {}, unsupported()); }
    virtual void setNoteLocked(const protocol::Note& note, bool locked, NoteDone done)
    {
        Q_UNUSED(note); Q_UNUSED(locked);
        done(false, {}, unsupported());
    }
    virtual void moveNote(const QString& noteId, int x, int y, NoteDone done)
    {
        Q_UNUSED(noteId); Q_UNUSED(x); Q_UNUSED(y);
        done(false, {}, unsupported());
    }
    virtual void doneNote(const QString& noteId, Done done) { Q_UNUSED(noteId); done(false, {}, unsupported()); }
    virtual void undoNote(const QString& undoToken, NoteDone done) { Q_UNUSED(undoToken); done(false, {}, unsupported()); }
    virtual void enqueueNote(const QString& noteId, NotesDone done) { Q_UNUSED(noteId); done(false, {}, unsupported()); }
    virtual void reorderNote(const QString& noteId, int position, NotesDone done)
    {
        Q_UNUSED(noteId); Q_UNUSED(position);
        done(false, {}, unsupported());
    }
    virtual void dequeueNote(const QString& noteId, int x, int y, NotesDone done)
    {
        Q_UNUSED(noteId); Q_UNUSED(x); Q_UNUSED(y);
        done(false, {}, unsupported());
    }

    virtual bool supportsAgentWorktrees() const { return false; }
    virtual void listAgentWorktrees(const QString& spaceId, WorktreesDone done) { Q_UNUSED(spaceId); done(false, {}, unsupported()); }
    virtual void setAgentWorktree(const QString& terminalId, const QString& path, const QString& base, WorktreesDone done)
    {
        Q_UNUSED(terminalId); Q_UNUSED(path); Q_UNUSED(base);
        done(false, {}, unsupported());
    }
    virtual void clearAgentWorktree(const QString& terminalId, const QString& path, WorktreesDone done)
    {
        Q_UNUSED(terminalId); Q_UNUSED(path);
        done(false, {}, unsupported());
    }

    virtual bool supportsActivities() const { return false; }
    virtual void listActivities(const QString& spaceId, ActivitiesDone done) { Q_UNUSED(spaceId); done(false, {}, unsupported()); }
    virtual void createActivity(const QString& terminalId, const QString& text, ActivityDone done)
    {
        Q_UNUSED(terminalId); Q_UNUSED(text);
        done(false, {}, unsupported());
    }
    virtual void startActivity(const QString& activityId, ActivityDone done) { Q_UNUSED(activityId); done(false, {}, unsupported()); }
    virtual void doneActivity(const QString& activityId, Done done) { Q_UNUSED(activityId); done(false, {}, unsupported()); }
    virtual void undoActivity(const QString& undoToken, ActivityDone done) { Q_UNUSED(undoToken); done(false, {}, unsupported()); }
    virtual void deleteActivity(const QString& activityId, Done done) { Q_UNUSED(activityId); done(false, {}, unsupported()); }

    virtual bool supportsPullRequests() const { return false; }
    virtual void listPullRequests(const QString& spaceId, bool closed, PullRequestsDone done)
    {
        Q_UNUSED(spaceId); Q_UNUSED(closed);
        done(false, {}, unsupported());
    }
    virtual void discoverPullRequests(const QString& spaceId, PullRequestCandidatesDone done)
    {
        Q_UNUSED(spaceId);
        done(false, {}, unsupported());
    }
    virtual void pullRequestThreads(const QString& prId, PullRequestThreadsDone done)
    {
        Q_UNUSED(prId);
        done(false, {}, unsupported());
    }
    virtual void addPullRequest(const QString& spaceId, const QString& url, PullRequestDone done,
                                const QString& terminalId = {})
    {
        Q_UNUSED(spaceId); Q_UNUSED(url); Q_UNUSED(terminalId);
        done(false, {}, unsupported());
    }
    virtual void removePullRequest(const QString& prId, Done done) { Q_UNUSED(prId); done(false, {}, unsupported()); }
    virtual void markPullRequestSeen(const QString& prId, PullRequestDone done) { Q_UNUSED(prId); done(false, {}, unsupported()); }
    virtual void reopenPullRequest(const QString& prId, PullRequestDone done) { Q_UNUSED(prId); done(false, {}, unsupported()); }
    virtual void refreshPullRequests(const QString& spaceId, Done done) { Q_UNUSED(spaceId); done(false, {}, unsupported()); }

protected:
    static QString unsupported() { return QCoreApplication::translate("AgentBackend", "not supported by this backend"); }

signals:
    void noteChanged(const belka::protocol::Note& note);
    void noteDone(const QString& noteId, const QString& boardId, const QString& title, const QString& byTerminalId);
    void agentWorktreesChanged(const QString& spaceId);
    void activityChanged(const belka::protocol::Activity& activity);
    void activityRemoved(const QString& activityId, const QString& terminalId, const QString& text, const QString& byTerminalId);
    void pullRequestChanged(const belka::protocol::PullRequest& pr);
    void pullRequestRemoved(const QString& prId, const QString& spaceId);
    void pullRequestSyncError(const QString& spaceId, const QString& code, const QString& message);
    void connectedChanged(bool connected);
    void serverOutdated(const QString& detail);
    void snapshotChanged();
    void terminalChanged(const QString& terminalId);
    void agentStatusChanged(const QString& paneId, belka::model::AgentStatus status);
    void errorOccurred(const QString& message);
};

}
