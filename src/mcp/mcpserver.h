#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>

#include <optional>

namespace belka::protocol {
struct Terminal;
struct Note;
struct Activity;
struct AgentWorktree;
struct PullRequest;
struct PullRequestComment;
}

namespace belka::mcp {

class BoardClient;

class McpServer {
public:
    McpServer(BoardClient* board, QString version);

    std::optional<QJsonObject> handleLine(const QByteArray& line);
    void setRefreshTiming(int pollMs, int timeoutMs);

private:
    struct Actors;

    BoardClient* m_board;
    QString m_version;
    int m_refreshPollMs = 1000;
    int m_refreshTimeoutMs = 20000;

    QJsonObject initialize(const QJsonValue& id, const QJsonObject& params) const;
    QJsonObject toolsList(const QJsonValue& id) const;
    QJsonObject callTool(const QJsonValue& id, const QJsonObject& params);
    void dispatchTool(const QString& name, const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const;
    void listNotes(const QString& board, const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const;
    void addNote(const QString& board, const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const;
    void readNote(const QString& board, const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const;
    void updateNote(const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const;
    void doneNote(const QJsonObject& args, QString* text, bool* isError) const;
    void assignToMe(const QJsonObject& args, const Actors& actors, QString* text, bool* isError) const;
    void listActivities(QString* text, bool* isError) const;
    void addActivity(const QJsonObject& args, QString* text, bool* isError) const;
    void startActivity(const QJsonObject& args, QString* text, bool* isError) const;
    void doneActivity(const QJsonObject& args, QString* text, bool* isError) const;
    void setWorktree(const QJsonObject& args, QString* text, bool* isError) const;
    void clearWorktree(const QJsonObject& args, QString* text, bool* isError) const;
    void listWorktrees(QString* text, bool* isError) const;
    void listAgents(QString* text, bool* isError) const;
    void readAgent(const QJsonObject& args, QString* text, bool* isError) const;
    void promptAgent(const QJsonObject& args, QString* text, bool* isError) const;
    void openAgent(const QJsonObject& args, QString* text, bool* isError) const;
    void startAgent(const QJsonObject& args, QString* text, bool* isError) const;
    void stopAgent(const QJsonObject& args, QString* text, bool* isError) const;
    void clearAgent(const QJsonObject& args, QString* text, bool* isError) const;
    void listPrs(const QJsonObject& args, QString* text, bool* isError) const;
    void addPr(const QJsonObject& args, QString* text, bool* isError) const;
    void removePr(const QJsonObject& args, QString* text, bool* isError) const;
    void prFailureLog(const QJsonObject& args, QString* text, bool* isError) const;
    void managerAction(const QString& method, const QJsonObject& args, const QString& done, QString* text,
                       bool* isError, const QJsonObject& extra = {}) const;
    QString noteLine(const protocol::Note& note, const Actors& actors) const;
    QString activityLine(const protocol::Activity& activity) const;
    static QString prLine(const protocol::PullRequest& pr);
    static QString prCommentLine(const protocol::PullRequestComment& comment);
    static QString prFailure(const QString& code, const QString& message);
    QString worktreeLine(const protocol::AgentWorktree& worktree) const;
    QString agentLine(const protocol::Terminal& terminal) const;
    QList<protocol::Terminal> spaceTerminals(QString* error) const;
    std::optional<protocol::Terminal> findAgent(const QString& name, QString* error) const;
    std::optional<protocol::Terminal> awaitFolderTrust(const QString& terminalId) const;
    static QString activityFailure(const QString& code, const QString& message);
    static QString worktreeFailure(const QString& code, const QString& message, const QString& path);
    Actors actors() const;
    QString boardFor(const QJsonObject& args, QString* error) const;
    static void fail(QString* text, bool* isError, const QString& message);
};

}
