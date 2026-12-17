#include "terminal/pty.h"

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>

#ifndef Q_OS_WIN
#include <csignal>
#include <sys/types.h>
#endif

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

using belka::terminal::Pty;

class TstPty : public QObject {
    Q_OBJECT

private slots:
    void echoPrintsOutputAndExitsZero();
    void exitCodeIsForwarded();
    void windowSizeReachesChild();
    void catEchoesWriteAndTerminates();
    void largeWriteToBusyChildIsDeliveredWithoutBlocking();
    void bulkOutputIsDrainedBeforeFinished();
    void destroyDoesNotWaitForChildIgnoringSigterm();
    void destroyAfterExitDoesNotBlock();
    void finishedWithChildStillAliveReportsUnknownExit();
    void childEnvironmentDropsAppImageVariables();
    void ctrlCStopsChild();
    void ctrlCStopsChildWhenParentIgnoresCtrlC();
};

namespace {

struct Command {
    QString program;
    QStringList arguments;
};

Command shell(const QString& script)
{
#ifdef Q_OS_WIN
    return {QStringLiteral("cmd.exe"), {QStringLiteral("/c"), script}};
#else
    return {QStringLiteral("/bin/sh"), {QStringLiteral("-c"), script}};
#endif
}

Command sleeping()
{
#ifdef Q_OS_WIN
    return shell(QStringLiteral("ping -n 30 127.0.0.1 >nul"));
#else
    return shell(QStringLiteral("trap \"\" TERM; sleep 30"));
#endif
}

bool hasVariable(const QByteArray& output, const char* key)
{
    const QByteArray prefix = QByteArray(key) + '=';
    for (const QByteArray& line : output.split('\n')) {
        if (line.trimmed().startsWith(prefix))
            return true;
    }
    return false;
}

struct EnvironmentGuard {
    ~EnvironmentGuard()
    {
        for (const char* key : {"APPIMAGE", "APPDIR", "ARGV0", "OWD", "BELKA_TEST_KEEP"})
            qunsetenv(key);
    }
};

}

void TstPty::echoPrintsOutputAndExitsZero()
{
    Pty pty;
    QByteArray output;
    QObject::connect(&pty, &Pty::dataReceived, [&output](const QByteArray& chunk) { output += chunk; });
    QSignalSpy finished(&pty, &Pty::finished);

    const Command command = shell(QStringLiteral("echo hello"));
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(output.contains("hello"));
    QCOMPARE(finished.at(0).at(0).toInt(), 0);
}

void TstPty::exitCodeIsForwarded()
{
    Pty pty;
    QSignalSpy finished(&pty, &Pty::finished);

    const Command command = shell(QStringLiteral("exit 3"));
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(finished.at(0).at(0).toInt(), 3);
}

void TstPty::windowSizeReachesChild()
{
    Pty pty;
    QByteArray output;
    QObject::connect(&pty, &Pty::dataReceived, [&output](const QByteArray& chunk) { output += chunk; });
    QSignalSpy finished(&pty, &Pty::finished);

#ifdef Q_OS_WIN
    const Command command = shell(QStringLiteral("mode con"));
#else
    const Command command = shell(QStringLiteral("stty size"));
#endif
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(100, 30)));
    QTRY_COMPARE(finished.count(), 1);
#ifdef Q_OS_WIN
    const QString text = QString::fromLocal8Bit(output);
    QVERIFY(QRegularExpression(QStringLiteral("(?:Lines|Linhas):\\s+30\\b")).match(text).hasMatch());
    QVERIFY(QRegularExpression(QStringLiteral("(?:Columns|Colunas):\\s+100\\b")).match(text).hasMatch());
#else
    QVERIFY(output.contains("30 100"));
#endif
}

void TstPty::catEchoesWriteAndTerminates()
{
    Pty pty;
    QByteArray output;
    QObject::connect(&pty, &Pty::dataReceived, [&output](const QByteArray& chunk) { output += chunk; });
    QSignalSpy finished(&pty, &Pty::finished);

#ifdef Q_OS_WIN
    QVERIFY(pty.start(QStringLiteral("cmd.exe"), {}, QString(), QSize(80, 24)));
    QVERIFY(pty.isRunning());
    pty.write("echo ping\r\n");
#else
    QVERIFY(pty.start(QStringLiteral("/bin/cat"), {}, QString(), QSize(80, 24)));
    QVERIFY(pty.isRunning());
    pty.write("ping\n");
#endif
    QTRY_VERIFY(output.contains("ping"));

    pty.terminate();
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(!pty.isRunning());
}

void TstPty::largeWriteToBusyChildIsDeliveredWithoutBlocking()
{
#ifdef Q_OS_WIN
    QSKIP("the stty and head pipeline has no Windows equivalent yet");
#endif
    Pty pty;
    QByteArray output;
    QObject::connect(&pty, &Pty::dataReceived, [&output](const QByteArray& chunk) { output += chunk; });
    QSignalSpy finished(&pty, &Pty::finished);

    const Command command = shell(QStringLiteral("stty raw -echo; echo READY; sleep 3; head -c 200000 | wc -c"));
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
    QTRY_VERIFY(output.contains("READY"));

    QElapsedTimer clock;
    clock.start();
    pty.write(QByteArray(200000, 'x'));
    QVERIFY(clock.elapsed() < 1000);

    QTRY_VERIFY_WITH_TIMEOUT(output.contains("200000"), 30000);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
}

void TstPty::bulkOutputIsDrainedBeforeFinished()
{
    Pty pty;
    QByteArray output;
    QByteArray outputAtFinish;
    QObject::connect(&pty, &Pty::dataReceived, [&output](const QByteArray& chunk) { output += chunk; });
    QObject::connect(&pty, &Pty::finished, [&] { outputAtFinish = output; });
    QSignalSpy finished(&pty, &Pty::finished);

#ifdef Q_OS_WIN
    const Command command = shell(QStringLiteral("for /L %i in (1,1,20000) do @echo %i"));
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 30000);
    QVERIFY(outputAtFinish.contains("20000"));
#else
    const Command command = shell(QStringLiteral("seq 1 20000"));
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(outputAtFinish.trimmed().endsWith("20000"));
#endif
}

void TstPty::destroyDoesNotWaitForChildIgnoringSigterm()
{
    QElapsedTimer timer;
    {
        Pty pty;
        const Command command = sleeping();
        QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
        QVERIFY(pty.isRunning());
        timer.start();
    }
    QVERIFY(timer.elapsed() < 1000);
}

void TstPty::destroyAfterExitDoesNotBlock()
{
    QElapsedTimer timer;
    {
        Pty pty;
        QSignalSpy finished(&pty, &Pty::finished);
        const Command command = shell(QStringLiteral("exit 0"));
        QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
        QTRY_COMPARE(finished.count(), 1);
        timer.start();
    }
    QVERIFY(timer.elapsed() < 1000);
}

void TstPty::finishedWithChildStillAliveReportsUnknownExit()
{
#ifdef Q_OS_WIN
    QSKIP("closes the POSIX file descriptors of the child; no Windows equivalent");
#else
#ifdef __APPLE__
    QSKIP("macOS keeps the pty open while the session leader lives, so there is no EOF with the child alive");
#endif
    Pty pty;
    QSignalSpy finished(&pty, &Pty::finished);
    QVERIFY(pty.start(QStringLiteral("/bin/sh"), QStringList {QStringLiteral("-c"), QStringLiteral("exec 0<&- 1>&- 2>&-; exec sleep 30")}, QString(), QSize(80, 24)));

    QVERIFY(finished.wait(10000));
    QCOMPARE(finished.at(0).at(0).toInt(), -1);
    ::kill(static_cast<pid_t>(pty.pid()), SIGKILL);
#endif
}

void TstPty::childEnvironmentDropsAppImageVariables()
{
    EnvironmentGuard guard;
    qputenv("APPIMAGE", "/tmp/Belka_IDE.AppImage");
    qputenv("APPDIR", "/tmp/.mount_Belka");
    qputenv("ARGV0", "belka-ide");
    qputenv("OWD", "/home/someone");
    qputenv("BELKA_TEST_KEEP", "yes");

    Pty pty;
    QByteArray output;
    QObject::connect(&pty, &Pty::dataReceived, [&output](const QByteArray& chunk) { output += chunk; });
    QSignalSpy finished(&pty, &Pty::finished);

#ifdef Q_OS_WIN
    const Command command = shell(QStringLiteral("set"));
#else
    const Command command {QStringLiteral("/usr/bin/env"), {}};
#endif
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(hasVariable(output, "BELKA_TEST_KEEP"));
    QVERIFY(!hasVariable(output, "APPIMAGE"));
    QVERIFY(!hasVariable(output, "APPDIR"));
    QVERIFY(!hasVariable(output, "ARGV0"));
    QVERIFY(!hasVariable(output, "OWD"));
}

#ifdef Q_OS_WIN
namespace {

void expectCtrlCStopsRunningPing(QSignalSpy& finished, QByteArray& output, Pty& pty)
{
    QVERIFY(pty.isRunning());
    QTRY_VERIFY(output.contains("READY"));
    QTest::qWait(1000);
    pty.write(QByteArray(1, '\x03'));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
}

}

void TstPty::ctrlCStopsChild()
{
    Pty pty;
    QByteArray output;
    QObject::connect(&pty, &Pty::dataReceived, [&output](const QByteArray& chunk) { output += chunk; });
    QSignalSpy finished(&pty, &Pty::finished);
    belka::terminal::clearInheritedCtrlCIgnore();
    const Command command = shell(QStringLiteral("echo READY && ping -n 30 127.0.0.1 >nul"));
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
    expectCtrlCStopsRunningPing(finished, output, pty);
}

void TstPty::ctrlCStopsChildWhenParentIgnoresCtrlC()
{
    struct InheritedIgnore {
        InheritedIgnore() { SetConsoleCtrlHandler(nullptr, TRUE); }
        ~InheritedIgnore() { SetConsoleCtrlHandler(nullptr, FALSE); }
    } ignore;
    belka::terminal::clearInheritedCtrlCIgnore();

    Pty pty;
    QByteArray output;
    QObject::connect(&pty, &Pty::dataReceived, [&output](const QByteArray& chunk) { output += chunk; });
    QSignalSpy finished(&pty, &Pty::finished);
    const Command command = shell(QStringLiteral("echo READY && ping -n 30 127.0.0.1 >nul"));
    QVERIFY(pty.start(command.program, command.arguments, QString(), QSize(80, 24)));
    expectCtrlCStopsRunningPing(finished, output, pty);
}
#else
void TstPty::ctrlCStopsChild()
{
    QSKIP("Ctrl+C through the pseudo console is checked on Windows only");
}

void TstPty::ctrlCStopsChildWhenParentIgnoresCtrlC()
{
    QSKIP("the inherited Ctrl+C ignore flag is Windows only");
}
#endif

QTEST_GUILESS_MAIN(TstPty)
#include "tst_pty.moc"
