#pragma once

#include "protocol/protocol.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>

#include <cstddef>

namespace belka::server {

QString foregroundProcessName(qint64 pid);
QString foregroundCwd(qint64 pid);
QString agentForProcess(const QString& processName);
bool bypassFlagIn(const QStringList& command);
bool commandLineIsClaude(const QStringList& arguments);
QString agentFromCommandLine(const QStringList& arguments);
QStringList commandLineFromKernArgs(const QByteArray& buffer);
protocol::Status claudeStatusFromScreen(const QStringList& screenLines, protocol::Status previous);
QString blockedReasonFromScreen(const QStringList& screenLines);

class AgentTracker {
public:
    struct Update {
        QString agent;
        protocol::Status status = protocol::Status::Unknown;
        QString blockedReason;
    };

    Update observe(const QString& processName, const QStringList& screenLines, const QDateTime& now);
    void report(protocol::Status status, const QDateTime& now);
    void markSeen();

    QString agent() const { return m_agent; }
    protocol::Status status() const { return m_status; }
    QString blockedReason() const { return m_blockedReason; }

private:
    protocol::Status statusFromScreen(const QStringList& screenLines, const QDateTime& now);
    protocol::Status genericStatusFromScreen(const QStringList& screenLines, const QDateTime& now);

    QString m_agent;
    protocol::Status m_status = protocol::Status::Unknown;
    QString m_blockedReason;
    QDateTime m_reportedAt;
    protocol::Status m_reported = protocol::Status::Unknown;
    bool m_hasScreen = false;
    std::size_t m_screenHash = 0;
    QDateTime m_screenChangedAt;
};

}
