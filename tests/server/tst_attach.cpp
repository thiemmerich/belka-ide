#include "protocol/protocol.h"
#include "server/controlserver.h"
#include "server/serverstate.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <functional>
#include <memory>

using namespace belka::server;

namespace {

constexpr int kTimeoutMs = 10000;

bool waitFor(const std::function<bool()>& condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > kTimeoutMs) {
            return false;
        }
        QTest::qWait(10);
    }
    return true;
}

struct ProcessKiller {
    QProcess& process;
    ~ProcessKiller()
    {
        process.kill();
        process.waitForFinished(kTimeoutMs);
    }
};

QString socketPathFor(const QTemporaryDir& dir)
{
#ifdef Q_OS_WIN
    Q_UNUSED(dir)
    return QStringLiteral("belka-attach-") + QUuid::createUuid().toString(QUuid::Id128);
#else
    return dir.path() + QStringLiteral("/belka.sock");
#endif
}

QJsonObject call(const QString& socketPath, const QString& method, const QJsonObject& params)
{
    QLocalSocket socket;
    QByteArray buffer;
    socket.connectToServer(socketPath);
    waitFor([&socket] { return socket.state() == QLocalSocket::ConnectedState; });
    socket.write(belka::protocol::encodeLine({{QStringLiteral("id"), 1},
                                       {QStringLiteral("method"), method},
                                       {QStringLiteral("params"), params}}));
    waitFor([&] {
        buffer.append(socket.readAll());
        return buffer.contains('\n');
    });
    const QJsonObject response = QJsonDocument::fromJson(buffer.left(buffer.indexOf('\n'))).object();
    return response.value(QStringLiteral("result")).toObject();
}

}

class TstAttach : public QObject {
    Q_OBJECT

private slots:
    void attachSendsInputAndReceivesOutput();
};

void TstAttach::attachSendsInputAndReceivesOutput()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString socketPath = socketPathFor(dir);

    auto state = std::make_unique<ServerState>(dir.path() + QStringLiteral("/data"), socketPath);
    QVERIFY(state->isReady());
    ControlServer server(state.get());
    QString error;
    QVERIFY2(server.start(socketPath, &error), qPrintable(error));

    const QString spaceId = call(socketPath, QStringLiteral("space.create"),
                                 {{QStringLiteral("name"), QStringLiteral("demo")},
                                  {QStringLiteral("cwd"), dir.path()}})
                                .value(QStringLiteral("id"))
                                .toString();
    QVERIFY(!spaceId.isEmpty());

#ifdef Q_OS_WIN
    const QJsonArray command {QStringLiteral("powershell.exe")};
    const QString input = QStringLiteral("Write-Output ('mar' + 'ca-123')\r\n");
    const QString prompt = QStringLiteral("PS ");
#else
    const QJsonArray command {QStringLiteral("/bin/sh")};
    const QString input = QStringLiteral("echo mar''ca-123\n");
    const QString prompt = QStringLiteral("$ ");
#endif
    const QString terminalId = call(socketPath, QStringLiteral("terminal.create"),
                                    {{QStringLiteral("spaceId"), spaceId},
                                     {QStringLiteral("command"), command},
                                     {QStringLiteral("cols"), 80},
                                     {QStringLiteral("rows"), 24}})
                                   .value(QStringLiteral("id"))
                                   .toString();
    QVERIFY(!terminalId.isEmpty());

    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("BELKA_SOCKET_PATH"), socketPath);
    QProcess attach;
    attach.setProcessEnvironment(environment);
    attach.setProgram(QStringLiteral(BELKA_SERVER_PATH));
    attach.setArguments({QStringLiteral("attach"), terminalId});
    attach.start();
    QVERIFY(attach.waitForStarted(kTimeoutMs));

    const ProcessKiller killer {attach};
    QByteArray output;
    const auto readOutput = [&] {
        output.append(attach.readAllStandardOutput());
        return output.contains(prompt.toUtf8());
    };
    QVERIFY2(waitFor(readOutput), output.constData());
    attach.write(input.toUtf8());
    QVERIFY2(waitFor([&] { return readOutput() && output.contains("marca-123"); }), output.constData());
}

QTEST_GUILESS_MAIN(TstAttach)

#include "tst_attach.moc"
