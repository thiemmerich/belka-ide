#include "protocol/protocol.h"
#include "protocol/winsecurity.h"
#include "server/attach.h"
#include "server/controlserver.h"
#include "server/serverlog.h"
#include "server/serverstate.h"
#include "terminal/pty.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLocalSocket>
#include <QTextStream>
#include <QTranslator>

using namespace belka;
using namespace belka::server;

namespace {

int printError(const QString& message)
{
    QTextStream(stderr) << message << Qt::endl;
    return 1;
}

QString requestOver(QLocalSocket& socket, const QJsonObject& request, QJsonObject* reply)
{
    socket.write(protocol::encodeLine(request));
    QByteArray buffer;
    while (!buffer.contains('\n')) {
        if (!socket.waitForReadyRead(2000)) {
            break;
        }
        buffer.append(socket.readAll());
    }
    const qsizetype newline = buffer.indexOf('\n');
    if (newline < 0) {
        return QCoreApplication::translate("CLI", "server did not respond");
    }
    *reply = QJsonDocument::fromJson(buffer.left(newline)).object();
    return {};
}

QString errorMessageOf(const QJsonObject& reply)
{
    return reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
}

int runReport(const QStringList& arguments)
{
    QString status;
    QString agentSession;
    for (int i = 2; i < arguments.size(); ++i) {
        if (arguments.at(i) == QLatin1String("--status") && i + 1 < arguments.size()) {
            status = arguments.at(++i);
        } else if (arguments.at(i) == QLatin1String("--session") && i + 1 < arguments.size()) {
            agentSession = arguments.at(++i);
        } else {
            return printError(QCoreApplication::translate("CLI", "unknown argument: %1").arg(arguments.at(i)));
        }
    }
    const QStringList statuses {QStringLiteral("idle"), QStringLiteral("working"), QStringLiteral("blocked"),
                                QStringLiteral("done")};
    if (!statuses.contains(status)) {
        return printError(QCoreApplication::translate("CLI", "usage: belka-server report --status idle|working|blocked|done [--session ID]"));
    }
    const QString token = qEnvironmentVariable("BELKA_TERMINAL_TOKEN");
    if (token.isEmpty()) {
        return printError(QCoreApplication::translate("CLI", "BELKA_TERMINAL_TOKEN missing: not running in a Belka terminal"));
    }

    QLocalSocket socket;
    socket.connectToServer(protocol::defaultSocketPath());
    if (!socket.waitForConnected(2000)) {
        return printError(QCoreApplication::translate("CLI", "server does not respond"));
    }
    if (!protocol::serverOwnedByCurrentUser(socket)) {
        socket.abort();
        return printError(QCoreApplication::translate("CLI", "belka-server pipe is owned by another user"));
    }
    QJsonObject reply;
    QString error = requestOver(socket, {{QStringLiteral("id"), 1},
                                         {QStringLiteral("method"), QStringLiteral("session.identify")},
                                         {QStringLiteral("params"), QJsonObject {{QStringLiteral("token"), token}, {QStringLiteral("client"), QStringLiteral("report")}}}},
                                &reply);
    if (!error.isEmpty()) {
        return printError(error);
    }
    if (reply.contains(QStringLiteral("error"))) {
        return printError(errorMessageOf(reply));
    }
    const QJsonObject identified = reply.value(QStringLiteral("result")).toObject();
    const QString terminalId = identified.value(QStringLiteral("terminalId")).toString();

    QJsonObject params {{QStringLiteral("terminalId"), terminalId}, {QStringLiteral("status"), status}};
    if (!agentSession.isEmpty()) {
        params.insert(QStringLiteral("agentSession"), agentSession);
    }
    error = requestOver(socket, {{QStringLiteral("id"), 2},
                                 {QStringLiteral("method"), QStringLiteral("agent.report")},
                                 {QStringLiteral("params"), params}},
                        &reply);
    if (!error.isEmpty()) {
        return printError(error);
    }
    if (reply.contains(QStringLiteral("error"))) {
        return printError(errorMessageOf(reply));
    }
    return 0;
}

int runServer(QCoreApplication& app)
{
    const QString dataDir = protocol::defaultDataDir();
    const QString socketPath = protocol::defaultSocketPath();
    const QString logPath = dataDir + QStringLiteral("/server.log");
    QDir().mkpath(dataDir);

    ServerState state(dataDir, socketPath);
    if (!state.isReady()) {
        appendLog(logPath, QStringLiteral("não iniciou: %1").arg(state.errorText()));
        return printError(QCoreApplication::translate("CLI", "could not open the database: %1").arg(state.errorText()));
    }

    ControlServer server(&state);
    QString error;
    if (!server.start(socketPath, &error)) {
        appendLog(logPath, QStringLiteral("não iniciou: %1").arg(error));
        return printError(error);
    }
    QObject::connect(&server, &ControlServer::shutdownRequested, &app, &QCoreApplication::quit);

    appendLog(logPath, QStringLiteral("servidor %1 iniciado (pid %2)")
                           .arg(QLatin1String(kServerVersion))
                           .arg(QCoreApplication::applicationPid()));
    const int code = app.exec();
    appendLog(logPath, QStringLiteral("servidor encerrado"));
    return code;
}

}

namespace {

// QLocale::system() ignores LANG on macOS.
QLocale cliLocale()
{
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const QString value = qEnvironmentVariable(name).section(QLatin1Char('.'), 0, 0);
        if (!value.isEmpty())
            return value == QLatin1String("C") || value == QLatin1String("POSIX") ? QLocale::c() : QLocale(value);
    }
    return QLocale::system();
}

}

int main(int argc, char* argv[])
{
    belka::terminal::clearInheritedCtrlCIgnore();
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("belka-server"));
    QCoreApplication::setApplicationVersion(QLatin1String(server::kServerVersion));

    auto* translator = new QTranslator(&app);
    if (translator->load(cliLocale(), QStringLiteral("belka"), QStringLiteral("_"), QStringLiteral(":/i18n"))) {
        app.installTranslator(translator);
    } else {
        delete translator;
    }

    const QStringList arguments = app.arguments();
    if (arguments.size() == 2 && arguments.at(1) == QLatin1String("--version")) {
        QTextStream(stdout) << QCoreApplication::applicationVersion() << Qt::endl;
        return 0;
    }
    if (arguments.size() > 1 && arguments.at(1) == QLatin1String("report")) {
        return runReport(arguments);
    }
    if (arguments.size() > 1 && arguments.at(1) == QLatin1String("attach")) {
        return server::runAttach(arguments);
    }
    if (arguments.size() > 1) {
        return printError(QCoreApplication::translate("CLI", "usage: belka-server [--version | report --status ... | attach <terminalId>]"));
    }
    return runServer(app);
}
