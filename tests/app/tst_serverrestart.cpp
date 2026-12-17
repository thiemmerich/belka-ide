#include "app/serverrestart.h"

#include <QTest>

using namespace belka;
using belka::app::ConfirmRequest;

namespace {

herdr::Agent agent(const QString& title, herdr::AgentStatus status, bool alive = true)
{
    herdr::Agent result;
    result.paneId = title;
    result.workspaceId = QStringLiteral("space-1");
    result.title = title;
    result.status = status;
    result.alive = alive;
    return result;
}

herdr::Snapshot snapshotWith(const QList<herdr::Agent>& agents)
{
    herdr::Snapshot snapshot;
    herdr::Workspace workspace;
    workspace.id = QStringLiteral("space-1");
    workspace.label = QStringLiteral("Belka IDE");
    snapshot.workspaces.append(workspace);
    snapshot.agents = agents;
    return snapshot;
}

}

class TstServerRestart : public QObject {
    Q_OBJECT

private slots:
    void noticeAppearsOnlyWhenOutdatedAndConnected();
    void noticeIsBusyWhileRestarting();
    void restartButtonCountsWorkingTerminals();
    void requestListsOnlyLiveTerminals();
    void requestWarnsWhenNothingIsLive();
};

void TstServerRestart::noticeAppearsOnlyWhenOutdatedAndConnected()
{
    QVERIFY(app::serverNotice(true, false, false, QStringLiteral("0.2.0"), QStringLiteral("0.2.0")).text.isEmpty());
    QVERIFY(app::serverNotice(false, false, true, QStringLiteral("0.1.1"), QStringLiteral("0.2.0")).text.isEmpty());

    const app::ServerNotice notice =
        app::serverNotice(true, false, true, QStringLiteral("0.1.1"), QStringLiteral("0.2.0"));
    QCOMPARE(notice.text, QStringLiteral("Server 0.1.1 · restart to use 0.2.0"));
    QVERIFY(!notice.busy);
}

void TstServerRestart::noticeIsBusyWhileRestarting()
{
    const app::ServerNotice notice =
        app::serverNotice(false, true, true, QStringLiteral("0.1.1"), QStringLiteral("0.2.0"));
    QCOMPARE(notice.text, QStringLiteral("Restarting server…"));
    QVERIFY(notice.busy);
}

void TstServerRestart::restartButtonCountsWorkingTerminals()
{
    QCOMPARE(app::restartButtonText(0), QStringLiteral("Restart server"));
    QCOMPARE(app::restartButtonText(2), QStringLiteral("Restart anyway (2 working)"));

    const ConfirmRequest idle = app::restartRequest(snapshotWith({agent(QStringLiteral("worker2"), herdr::AgentStatus::Idle)}),
                                                    true, QStringLiteral("0.1.1"), QStringLiteral("0.2.0"));
    QCOMPARE(idle.confirmText, QStringLiteral("Restart server"));

    const ConfirmRequest busy = app::restartRequest(
        snapshotWith({agent(QStringLiteral("manager"), herdr::AgentStatus::Working),
                      agent(QStringLiteral("worker1"), herdr::AgentStatus::Working)}),
        true, QStringLiteral("0.1.1"), QStringLiteral("0.2.0"));
    QCOMPARE(busy.confirmText, QStringLiteral("Restart anyway (2 working)"));
}

void TstServerRestart::requestListsOnlyLiveTerminals()
{
    const ConfirmRequest request = app::restartRequest(
        snapshotWith({agent(QStringLiteral("manager"), herdr::AgentStatus::Working),
                      agent(QStringLiteral("worker1"), herdr::AgentStatus::Done),
                      agent(QStringLiteral("morto"), herdr::AgentStatus::Working, false)}),
        true, QStringLiteral("0.1.1"), QStringLiteral("0.2.0"));

    QCOMPARE(request.rows.size(), 2);
    QCOMPARE(request.rows.at(0).label, QStringLiteral("manager · Belka IDE"));
    QVERIFY(request.rows.at(0).highlighted);
    QCOMPARE(request.rows.at(0).status, QStringLiteral("working"));
    QCOMPARE(request.rows.at(1).status, QStringLiteral("done"));
    QVERIFY(!request.rows.at(1).highlighted);
    QCOMPARE(request.informative, QStringLiteral("Running: 0.1.1 · This window: 0.2.0"));
    QCOMPARE(request.listHeading, QStringLiteral("These terminals will be closed:"));
}

void TstServerRestart::requestWarnsWhenNothingIsLive()
{
    const ConfirmRequest request =
        app::restartRequest(snapshotWith({}), false, QString(), QStringLiteral("0.2.0"));
    QVERIFY(request.rows.isEmpty());
    QCOMPARE(request.listHeading, QStringLiteral("No open terminal will be closed."));
    QCOMPARE(request.informative, QStringLiteral("Running: unknown · This window: 0.2.0"));
}

QTEST_MAIN(TstServerRestart)
#include "tst_serverrestart.moc"
