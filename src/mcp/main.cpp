#include "mcp/boardclient.h"
#include "mcp/mcpserver.h"
#include "protocol/protocol.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

using namespace belka;

namespace {

void writeMessage(QFile& out, const QJsonObject& message)
{
    out.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    out.flush();
}

}

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("belka-mcp"));
    QCoreApplication::setApplicationVersion(QStringLiteral(BELKA_VERSION));

    const QString token = qEnvironmentVariable("BELKA_TERMINAL_TOKEN");
    mcp::BoardClient board(protocol::defaultSocketPath(), token);
    if (token.isEmpty()) {
        QTextStream(stderr) << "BELKA_TERMINAL_TOKEN missing: the Belka MCP only works inside a Belka terminal." << Qt::endl;
    } else {
        QString error;
        if (!board.identify(&error)) {
            QTextStream(stderr) << "identification refused: " << error << Qt::endl;
        }
    }

    mcp::McpServer server(&board, QCoreApplication::applicationVersion());
    const int pollMs = qEnvironmentVariableIntValue("BELKA_MCP_REFRESH_POLL_MS");
    const int timeoutMs = qEnvironmentVariableIntValue("BELKA_MCP_REFRESH_TIMEOUT_MS");
    if (pollMs > 0 && timeoutMs > 0) {
        server.setRefreshTiming(pollMs, timeoutMs);
    }
    QFile in;
    in.open(stdin, QIODevice::ReadOnly);
    QFile out;
    out.open(stdout, QIODevice::WriteOnly);
    while (!in.atEnd()) {
        const QByteArray line = in.readLine().trimmed();
        if (line.isEmpty()) {
            continue;
        }
        const std::optional<QJsonObject> reply = server.handleLine(line);
        if (reply) {
            writeMessage(out, *reply);
        }
    }
    return 0;
}
