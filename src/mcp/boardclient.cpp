#include "mcp/boardclient.h"

#include "protocol/protocol.h"
#include "protocol/winsecurity.h"

#include <QJsonDocument>
#include <QJsonValue>

namespace belka::mcp {

namespace {

constexpr int kConnectTimeoutMs = 2000;
constexpr int kReplyTimeoutMs = 5000;

}

BoardClient::BoardClient(QString socketPath, QString token)
    : m_socketPath(std::move(socketPath))
    , m_token(std::move(token))
{
}

bool BoardClient::identify(QString* error)
{
    m_socket.connectToServer(m_socketPath);
    if (!m_socket.waitForConnected(kConnectTimeoutMs)) {
        *error = QStringLiteral("server does not respond");
        return false;
    }
    if (!protocol::serverOwnedByCurrentUser(m_socket)) {
        m_socket.abort();
        *error = QStringLiteral("belka-server pipe is owned by another user");
        return false;
    }
    const Reply reply = request(QStringLiteral("session.identify"),
                                {{QStringLiteral("token"), m_token}, {QStringLiteral("client"), QStringLiteral("mcp")}});
    if (!reply.ok) {
        *error = reply.errorMessage;
        return false;
    }
    m_terminalId = reply.result.value(QStringLiteral("terminalId")).toString();
    m_spaceId = reply.result.value(QStringLiteral("spaceId")).toString();
    m_identified = !m_terminalId.isEmpty() && !m_spaceId.isEmpty();
    if (!m_identified) {
        *error = QStringLiteral("incomplete identification reply");
    }
    return m_identified;
}

bool BoardClient::identified() const
{
    return m_identified;
}

QString BoardClient::spaceId() const
{
    return m_spaceId;
}

QString BoardClient::terminalId() const
{
    return m_terminalId;
}

BoardClient::Reply BoardClient::request(const QString& method, const QJsonObject& params)
{
    Reply reply;
    if (m_socket.state() != QLocalSocket::ConnectedState) {
        reply.errorCode = QStringLiteral("internal");
        reply.errorMessage = QStringLiteral("no connection to the Belka server");
        return reply;
    }
    const qint64 id = m_nextId++;
    m_socket.write(protocol::encodeLine({{QStringLiteral("id"), id},
                                         {QStringLiteral("method"), method},
                                         {QStringLiteral("params"), params}}));
    m_socket.flush();

    for (;;) {
        QByteArray line;
        if (!readLine(&line)) {
            reply.errorCode = QStringLiteral("internal");
            reply.errorMessage = QStringLiteral("server did not respond");
            return reply;
        }
        const QJsonObject message = QJsonDocument::fromJson(line).object();
        if (message.value(QStringLiteral("id")).toInteger(-1) != id) {
            continue;
        }
        if (message.contains(QStringLiteral("error"))) {
            const QJsonObject error = message.value(QStringLiteral("error")).toObject();
            reply.errorCode = error.value(QStringLiteral("code")).toString(QStringLiteral("internal"));
            reply.errorMessage = error.value(QStringLiteral("message")).toString();
            return reply;
        }
        reply.ok = true;
        reply.result = message.value(QStringLiteral("result")).toObject();
        return reply;
    }
}

bool BoardClient::readLine(QByteArray* line)
{
    while (!m_buffer.contains('\n')) {
        if (!m_socket.waitForReadyRead(kReplyTimeoutMs)) {
            return false;
        }
        m_buffer.append(m_socket.readAll());
    }
    const qsizetype newline = m_buffer.indexOf('\n');
    *line = m_buffer.left(newline);
    m_buffer.remove(0, newline + 1);
    return true;
}

}
