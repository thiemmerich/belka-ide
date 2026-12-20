#pragma once

#include "protocol/protocol.h"
#include "server/agentdetector.h"
#include "terminal/pty.h"
#include "terminal/terminalscreen.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QObject>
#include <QSize>
#include <QStringList>
#include <QTimer>

#include <memory>

class QLocalSocket;

namespace belka::server {

class TerminalSession : public QObject {
    Q_OBJECT

public:
    explicit TerminalSession(QObject* parent = nullptr);
    ~TerminalSession() override;

    bool start(const QStringList& command, const QString& workingDirectory, QSize cells, const QStringList& environment);
    void attach(QLocalSocket* socket, const QByteArray& pending);
    void write(const QByteArray& data);
    void resize(QSize cells);
    void terminate();
    void typeWhenReady(const QByteArray& input);
    bool hasPendingInput() const;
    void report(protocol::Status status, const QDateTime& now);

    bool isRunning() const;
    QString readText(int lines) const;
    QString agent() const;
    protocol::Status status() const;
    QString foregroundCwd() const;
    QString foregroundProcess() const;
    bool shellInForeground() const;

signals:
    void exited(int exitCode);
    void statusChanged(const QString& agent, belka::protocol::Status status, const QString& blockedReason);
    void titleChanged(const QString& title);
    void foregroundCwdChanged(const QString& cwd);

private:
    void handleOutput(const QByteArray& chunk);
    void handleExit(int exitCode);
    void observe(const QDateTime& now);
    void flushPendingInput();

    std::unique_ptr<terminal::Pty> m_pty;
    terminal::TerminalScreen m_screen;
    AgentTracker m_tracker;
    QTimer m_timer;
    QList<QLocalSocket*> m_clients;
    QByteArray m_rawTail;
    QString m_agent;
    protocol::Status m_status = protocol::Status::Unknown;
    QString m_blockedReason;
    QString m_title;
    QString m_foregroundCwd;
    protocol::Status m_reportedStatus = protocol::Status::Unknown;
    QDateTime m_reportedAt;
    QByteArray m_pendingInput;
    QTimer m_inputTimer;
};

}
