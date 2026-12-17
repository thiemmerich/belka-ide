#include "backend/herdr/herdrclient.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace belka::herdr;
using namespace belka::model;

Q_DECLARE_METATYPE(belka::model::AgentStatus)

namespace {

QByteArrayList fixtureLines(const char* name)
{
    QFile file(QString(BELKA_FIXTURES_DIR) + QLatin1Char('/') + QLatin1String(name));
    file.open(QIODevice::ReadOnly);
    return file.readAll().split('\n');
}

QJsonObject snapshotFixture()
{
    QFile file(QString(BELKA_FIXTURES_DIR) + QLatin1String("/herdr-snapshot.json"));
    file.open(QIODevice::ReadOnly);
    return QJsonDocument::fromJson(file.readAll()).object();
}

struct FakeHerdr {
    FakeHerdr()
    {
        QObject::connect(&server, &QLocalServer::newConnection, &server, [this] { accept(); });
    }

    ~FakeHerdr()
    {
        for (QLocalSocket* client : clients) {
            QObject::disconnect(client, nullptr, nullptr, nullptr);
        }
    }

    bool listen(const QString& path)
    {
        QLocalServer::removeServer(path);
        return server.listen(path);
    }

    void push(const QByteArray& line)
    {
        subscriber->write(line + '\n');
    }

    void closeAll()
    {
        server.close();
        for (QLocalSocket* client : clients) {
            client->disconnectFromServer();
        }
    }

    QLocalServer server;
    QLocalSocket* subscriber = nullptr;
    QList<QLocalSocket*> clients;
    QHash<QLocalSocket*, QByteArray> buffers;
    int snapshotRequests = 0;

private:
    void accept()
    {
        QLocalSocket* client = server.nextPendingConnection();
        client->setParent(&server);
        clients.append(client);
        QObject::connect(client, &QLocalSocket::readyRead, client, [this, client] { onReadyRead(client); });
        QObject::connect(client, &QLocalSocket::disconnected, client, [this, client] {
            clients.removeAll(client);
            if (subscriber == client) {
                subscriber = nullptr;
            }
        });
    }

    void onReadyRead(QLocalSocket* client)
    {
        QByteArray& buffer = buffers[client];
        buffer += client->readAll();
        qsizetype newline = buffer.indexOf('\n');
        while (newline >= 0) {
            const QJsonObject request = QJsonDocument::fromJson(buffer.left(newline)).object();
            buffer.remove(0, newline + 1);
            handle(client, request);
            newline = buffer.indexOf('\n');
        }
    }

    void handle(QLocalSocket* client, const QJsonObject& request)
    {
        const QString id = request.value(QLatin1String("id")).toString();
        const QString method = request.value(QLatin1String("method")).toString();
        if (method == QLatin1String("session.snapshot")) {
            ++snapshotRequests;
            QJsonObject response = snapshotFixture();
            response.insert(QLatin1String("id"), id);
            client->write(QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n');
            client->flush();
            client->disconnectFromServer();
        } else if (method == QLatin1String("events.subscribe")) {
            subscriber = client;
            const QJsonObject response {
                {QLatin1String("id"), id},
                {QLatin1String("result"), QJsonObject {{QLatin1String("type"), QLatin1String("subscription_started")}}},
            };
            client->write(QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n');
        }
    }
};

}

namespace {

struct EnvGuard {
    explicit EnvGuard(const char* name)
        : name(name), wasSet(qEnvironmentVariableIsSet(name)), value(qgetenv(name))
    {
    }

    ~EnvGuard()
    {
        if (wasSet) {
            qputenv(name, value);
        } else {
            qunsetenv(name);
        }
    }

    const char* name;
    bool wasSet;
    QByteArray value;
};

}

class tst_HerdrClient : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void defaultSocketPathFollowsEnvironment();
    void snapshotConnectsAndFillsState();
    void statusEventUpdatesAgent();
    void structuralEventRequestsSnapshot();
    void serverGoneReportsDisconnect();
};

void tst_HerdrClient::initTestCase()
{
    qRegisterMetaType<belka::model::AgentStatus>();
}

void tst_HerdrClient::defaultSocketPathFollowsEnvironment()
{
    EnvGuard socketPathGuard("HERDR_SOCKET_PATH");
    EnvGuard sessionGuard("HERDR_SESSION");
    const QString home = QDir::homePath();

    qunsetenv("HERDR_SOCKET_PATH");
    qunsetenv("HERDR_SESSION");
    QCOMPARE(HerdrClient::defaultSocketPath(), home + QStringLiteral("/.config/herdr/herdr.sock"));

    qputenv("HERDR_SESSION", "dev");
    QCOMPARE(HerdrClient::defaultSocketPath(), home + QStringLiteral("/.config/herdr/sessions/dev/herdr.sock"));

    qputenv("HERDR_SOCKET_PATH", "/run/custom/herdr.sock");
    QCOMPARE(HerdrClient::defaultSocketPath(), QStringLiteral("/run/custom/herdr.sock"));
}

void tst_HerdrClient::snapshotConnectsAndFillsState()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FakeHerdr fake;
    QVERIFY(fake.listen(dir.filePath(QStringLiteral("h.sock"))));

    HerdrClient client;
    QSignalSpy spySnapshot(&client, &HerdrClient::snapshotChanged);
    QSignalSpy spyConnected(&client, &HerdrClient::connectedChanged);
    client.start(dir.filePath(QStringLiteral("h.sock")));

    QTRY_COMPARE(spySnapshot.count(), 1);
    QTRY_COMPARE(spyConnected.count(), 1);
    QCOMPARE(spyConnected.first().first().toBool(), true);
    QCOMPARE(client.snapshot().agents.size(), 4);
}

void tst_HerdrClient::statusEventUpdatesAgent()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FakeHerdr fake;
    QVERIFY(fake.listen(dir.filePath(QStringLiteral("h.sock"))));

    HerdrClient client;
    QSignalSpy spyStatus(&client, &HerdrClient::agentStatusChanged);
    client.start(dir.filePath(QStringLiteral("h.sock")));

    QTRY_VERIFY(fake.subscriber != nullptr);
    fake.push(fixtureLines("herdr-events.jsonl").at(1));

    QTRY_COMPARE(spyStatus.count(), 1);
    QCOMPARE(spyStatus.first().at(0).toString(), QStringLiteral("w1:p1"));
    const Agent* agent = client.snapshot().findAgent(QStringLiteral("w1:p1"));
    QVERIFY(agent);
    QCOMPARE(agent->status, AgentStatus::Blocked);
}

void tst_HerdrClient::structuralEventRequestsSnapshot()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FakeHerdr fake;
    QVERIFY(fake.listen(dir.filePath(QStringLiteral("h.sock"))));

    HerdrClient client;
    QSignalSpy spyConnected(&client, &HerdrClient::connectedChanged);
    client.start(dir.filePath(QStringLiteral("h.sock")));

    QTRY_COMPARE(spyConnected.count(), 1);
    QTRY_VERIFY(fake.subscriber != nullptr);
    QCOMPARE(fake.snapshotRequests, 1);

    fake.push(fixtureLines("herdr-events.jsonl").at(2));
    QTRY_COMPARE(fake.snapshotRequests, 2);
}

void tst_HerdrClient::serverGoneReportsDisconnect()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FakeHerdr fake;
    QVERIFY(fake.listen(dir.filePath(QStringLiteral("h.sock"))));

    HerdrClient client;
    QSignalSpy spyConnected(&client, &HerdrClient::connectedChanged);
    client.start(dir.filePath(QStringLiteral("h.sock")));

    QTRY_COMPARE(spyConnected.count(), 1);
    QTRY_VERIFY(fake.subscriber != nullptr);

    fake.closeAll();

    QTRY_COMPARE(spyConnected.count(), 2);
    QCOMPARE(spyConnected.last().first().toBool(), false);
    QVERIFY(!client.isConnected());
}

QTEST_GUILESS_MAIN(tst_HerdrClient)
#include "tst_herdrclient.moc"
