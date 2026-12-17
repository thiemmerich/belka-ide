#include "app/splashscreen.h"
#include "backend/agentbackend.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTest>

using belka::app::SplashScreen;
using belka::backend::AgentBackend;
using belka::model::Snapshot;

namespace {

class FakeBackend : public AgentBackend {
    Q_OBJECT

public:
    using AgentBackend::AgentBackend;

    QString name() const override { return QStringLiteral("fake"); }
    void start() override {}
    bool isConnected() const override { return m_connected; }
    const Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }
    void createSpace(const QString&, const QString&, belka::backend::Done) override {}
    void renameSpace(const QString&, const QString&, belka::backend::Done) override {}
    void createTerminal(const QString&, const QString&, const QString&, const QString&,
                        belka::backend::Done) override {}
    void renameTerminal(const QString&, const QString&, belka::backend::Done) override {}
    void prompt(const QString&, const QString&, belka::backend::Done) override {}

    void setConnected(bool connected)
    {
        m_connected = connected;
        emit connectedChanged(connected);
    }
    void emitSnapshot() { emit snapshotChanged(); }

private:
    bool m_connected = false;
    Snapshot m_snapshot;
};

}

class TestSplashScreen : public QObject {
    Q_OBJECT

private slots:
    void stepsInOrder();
    void finishesAtTimeLimit();
    void alreadyConnectedGoesStraightToEnd();
    void keepsMinimumDuration();
    void snapshotPng();
};

void TestSplashScreen::stepsInOrder()
{
    SplashScreen splash;
    splash.setMinimumDurationMs(0);
    splash.setTimeLimitMs(60000);
    FakeBackend backend;
    QSignalSpy finished(&splash, &SplashScreen::finished);

    splash.bind(&backend);
    QCOMPARE(splash.progress(), 30);
    QCOMPARE(splash.status(), QStringLiteral("Starting server…"));
    QCOMPARE(finished.count(), 0);

    backend.setConnected(true);
    QCOMPARE(splash.progress(), 70);
    QCOMPARE(splash.status(), QStringLiteral("Loading spaces…"));
    QCOMPARE(finished.count(), 0);

    backend.emitSnapshot();
    QCOMPARE(splash.progress(), 100);
    QCOMPARE(finished.count(), 1);
}

void TestSplashScreen::finishesAtTimeLimit()
{
    SplashScreen splash;
    splash.setMinimumDurationMs(0);
    splash.setTimeLimitMs(50);
    FakeBackend backend;
    QSignalSpy finished(&splash, &SplashScreen::finished);

    splash.bind(&backend);
    QVERIFY(finished.wait(1000));
    QCOMPARE(finished.count(), 1);
    QCOMPARE(splash.progress(), 30);
}

void TestSplashScreen::alreadyConnectedGoesStraightToEnd()
{
    FakeBackend backend;
    backend.setConnected(true);
    SplashScreen splash;
    splash.setMinimumDurationMs(0);
    QSignalSpy finished(&splash, &SplashScreen::finished);

    splash.bind(&backend);
    QCOMPARE(finished.count(), 1);
    QCOMPARE(splash.progress(), 100);
}

void TestSplashScreen::keepsMinimumDuration()
{
    QElapsedTimer clock;
    clock.start();
    SplashScreen splash;
    splash.setMinimumDurationMs(200);
    FakeBackend backend;
    QSignalSpy finished(&splash, &SplashScreen::finished);

    splash.bind(&backend);
    backend.setConnected(true);
    backend.emitSnapshot();
    QCOMPARE(finished.count(), 0);

    QVERIFY(finished.wait(1000));
    QVERIFY(clock.elapsed() >= 200);
}

void TestSplashScreen::snapshotPng()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG da tela de abertura");

    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    SplashScreen splash;
    FakeBackend backend;
    splash.bind(&backend);
    backend.setConnected(true);
    splash.show();
    QVERIFY(QTest::qWaitForWindowExposed(&splash));
    QTest::qWait(50);
    QVERIFY(splash.grab().save(QDir(dir).filePath(QStringLiteral("59-splash.png"))));
}

QTEST_MAIN(TestSplashScreen)
#include "tst_splashscreen.moc"
