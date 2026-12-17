#include "backend/herdr/herdrprotocol.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace belka::herdr;
using namespace belka::model;

namespace {

QByteArrayList fixtureLines(const char* name)
{
    QFile file(QString(BELKA_FIXTURES_DIR) + QLatin1Char('/') + QLatin1String(name));
    file.open(QIODevice::ReadOnly);
    return file.readAll().split('\n');
}

QJsonObject fixtureLine(int oneBasedLine)
{
    return QJsonDocument::fromJson(fixtureLines("herdr-events.jsonl").at(oneBasedLine - 1)).object();
}

QJsonObject fixtureSnapshot()
{
    QFile file(QString(BELKA_FIXTURES_DIR) + QLatin1String("/herdr-snapshot.json"));
    file.open(QIODevice::ReadOnly);
    return QJsonDocument::fromJson(file.readAll()).object();
}

}

class tst_HerdrTypes : public QObject {
    Q_OBJECT

private slots:
    void statusFromString();
    void snapshotFromFixture();
    void snapshotError();
    void normalizeEventName();
    void parseEventFixture();
    void encodeRequestLine();
    void subscribeParams();
};

void tst_HerdrTypes::statusFromString()
{
    QCOMPARE(agentStatusFromString(QStringLiteral("idle")), AgentStatus::Idle);
    QCOMPARE(agentStatusFromString(QStringLiteral("working")), AgentStatus::Working);
    QCOMPARE(agentStatusFromString(QStringLiteral("blocked")), AgentStatus::Blocked);
    QCOMPARE(agentStatusFromString(QStringLiteral("done")), AgentStatus::Done);
    QCOMPARE(agentStatusFromString(QStringLiteral("unknown")), AgentStatus::Unknown);
    QCOMPARE(agentStatusFromString(QStringLiteral("xyz")), AgentStatus::Unknown);
    QCOMPARE(agentStatusToString(AgentStatus::Unknown), QStringLiteral("unknown"));
    QCOMPARE(agentStatusToString(AgentStatus::Blocked), QStringLiteral("blocked"));
}

void tst_HerdrTypes::snapshotFromFixture()
{
    QString error;
    const auto snapshot = parseSnapshotResponse(fixtureSnapshot(), &error);
    QVERIFY2(snapshot.has_value(), qPrintable(error));

    QCOMPARE(snapshot->workspaces.size(), 3);
    QCOMPARE(snapshot->agents.size(), 4);
    QCOMPARE(snapshot->workspaces.first().label, QStringLiteral("demo-app"));
    QCOMPARE(snapshot->workspaces.first().status, AgentStatus::Working);

    const Agent* gamma = snapshot->findAgent(QStringLiteral("w1:p3"));
    QVERIFY(gamma);
    QCOMPARE(gamma->cwd, QStringLiteral("/home/user/src/demo-app-wt/gamma"));
    QCOMPARE(gamma->title, QStringLiteral("gamma"));

    QCOMPARE(snapshot->agentsIn(QStringLiteral("w1")).size(), 3);

    const Agent* delta = snapshot->findAgent(QStringLiteral("w2:p1"));
    QVERIFY(delta);
    QCOMPARE(delta->status, AgentStatus::Blocked);

    QCOMPARE(snapshot->findAgent(QStringLiteral("nada")), nullptr);
    QCOMPARE(snapshot->agentPaneIds(),
             QStringList({QStringLiteral("w1:p1"), QStringLiteral("w1:p2"), QStringLiteral("w1:p3"), QStringLiteral("w2:p1")}));
}

void tst_HerdrTypes::snapshotError()
{
    QString error;
    const auto snapshot = parseSnapshotResponse(QJsonDocument::fromJson(fixtureLines("herdr-events.jsonl").at(6)).object(), &error);
    QVERIFY(!snapshot.has_value());
    QVERIFY(error.contains(QStringLiteral("missing field")));
}

void tst_HerdrTypes::normalizeEventName()
{
    QCOMPARE(belka::herdr::normalizeEventName(QStringLiteral("pane_agent_detected")), QStringLiteral("pane.agent_detected"));
    QCOMPARE(belka::herdr::normalizeEventName(QStringLiteral("layout_updated")), QStringLiteral("layout.updated"));
    QCOMPARE(belka::herdr::normalizeEventName(QStringLiteral("pane.agent_status_changed")),
             QStringLiteral("pane.agent_status_changed"));
}

void tst_HerdrTypes::parseEventFixture()
{
    const Event first = parseEvent(fixtureLine(1));
    QCOMPARE(first.kind, EventKind::Other);
    QVERIFY(first.name.isEmpty());

    const Event status = parseEvent(fixtureLine(2));
    QCOMPARE(status.kind, EventKind::AgentStatusChanged);
    QCOMPARE(status.paneId, QStringLiteral("w1:p1"));
    QCOMPARE(status.status, AgentStatus::Blocked);

    const Event detected = parseEvent(fixtureLine(3));
    QCOMPARE(detected.kind, EventKind::Structural);
    QCOMPARE(detected.name, QStringLiteral("pane.agent_detected"));
    QCOMPARE(detected.paneId, QStringLiteral("w3:p1"));

    const Event updated = parseEvent(fixtureLine(4));
    QCOMPARE(updated.kind, EventKind::Structural);
    QCOMPARE(updated.paneId, QStringLiteral("w1:p2"));

    QCOMPARE(parseEvent(fixtureLine(5)).kind, EventKind::Structural);

    const Event layout = parseEvent(fixtureLine(6));
    QCOMPARE(layout.kind, EventKind::Other);
    QCOMPARE(layout.name, QStringLiteral("layout.updated"));
}

void tst_HerdrTypes::encodeRequestLine()
{
    const QByteArray line = encodeRequest(QStringLiteral("r1"), QStringLiteral("session.snapshot"));
    QVERIFY(line.endsWith('\n'));

    const QJsonObject request = QJsonDocument::fromJson(line).object();
    QCOMPARE(request.value(QLatin1String("id")).toString(), QStringLiteral("r1"));
    QCOMPARE(request.value(QLatin1String("method")).toString(), QStringLiteral("session.snapshot"));
    QVERIFY(request.contains(QLatin1String("params")));
}

void tst_HerdrTypes::subscribeParams()
{
    const QJsonArray subscriptions =
        makeSubscribeParams({QStringLiteral("w1:p1"), QStringLiteral("w2:p1")}).value(QLatin1String("subscriptions")).toArray();
    QCOMPARE(subscriptions.size(), 18);
    QCOMPARE(subscriptions.last().toObject().value(QLatin1String("pane_id")).toString(), QStringLiteral("w2:p1"));
    QCOMPARE(subscriptions.last().toObject().value(QLatin1String("type")).toString(), QStringLiteral("pane.agent_status_changed"));
}

QTEST_GUILESS_MAIN(tst_HerdrTypes)
#include "tst_herdrtypes.moc"
