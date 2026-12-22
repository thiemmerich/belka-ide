#include "server/agentdetector.h"
#include "terminal/pty.h"

#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace belka::server;
using belka::protocol::Status;
using belka::terminal::Pty;

namespace {

QStringList fixtureLines(const char* name)
{
    QFile file(QString(BELKA_FIXTURES_DIR) + QLatin1Char('/') + QLatin1String(name));
    file.open(QIODevice::ReadOnly);
    return QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
}

const QDateTime kStart(QDate(2026, 12, 16), QTime(10, 0, 0), Qt::UTC);

}

class TstAgentDetector : public QObject {
    Q_OBJECT

private slots:
    void fixtureWorking() { QCOMPARE(claudeStatusFromScreen(fixtureLines("claude-working.txt"), Status::Unknown), Status::Working); }
    void fixtureBlocked() { QCOMPARE(claudeStatusFromScreen(fixtureLines("claude-blocked.txt"), Status::Unknown), Status::Blocked); }
    void fixtureIdle() { QCOMPARE(claudeStatusFromScreen(fixtureLines("claude-idle.txt"), Status::Unknown), Status::Idle); }
    void fixtureTrust() { QCOMPARE(claudeStatusFromScreen(fixtureLines("claude-trust.txt"), Status::Idle), Status::Blocked); }
    void fixtureTrustMenu() { QCOMPARE(claudeStatusFromScreen(fixtureLines("claude-trust-menu.txt"), Status::Idle), Status::Blocked); }
    void trustQuestionAloneIsNotADialog()
    {
        QCOMPARE(blockedReasonFromScreen({QStringLiteral("Trust this folder?"), QStringLiteral("> ")}), QString());
    }
    void dialogAboveBlankRowsIsFound()
    {
        QStringList screen = fixtureLines("claude-trust-menu.txt");
        for (int i = 0; i < 30; ++i)
            screen.append(QString());
        QCOMPARE(blockedReasonFromScreen(screen), QStringLiteral("trust"));
    }
    void questionInAgentOutputIsNotADialog()
    {
        const QStringList question {QStringLiteral("● Would you like to:"), QStringLiteral("  1. refactor now"), QStringLiteral("  2. leave it"), QString()};
        for (const char* screen : {"claude-idle.txt", "claude-working.txt"}) {
            const QStringList below = fixtureLines(screen);
            QCOMPARE(blockedReasonFromScreen(question + below.mid(below.size() - 6)), QString());
        }
    }
    void quotedTrustDialogIsNotADialog()
    {
        for (const char* dialog : {"claude-trust.txt", "claude-trust-menu.txt"}) {
            const QStringList quoted = fixtureLines(dialog).mid(1);
            const QStringList idle = fixtureLines("claude-idle.txt");
            QCOMPARE(blockedReasonFromScreen(quoted + idle.mid(idle.size() - 5)), QString());
        }
    }
    void permissionDialogQuotingTheTrustQuestionIsPermission()
    {
        const QStringList screen {
            QStringLiteral(" Bash command"),
            QStringLiteral("   grep -rn \"Do you trust the files in this folder?\" src"),
            QStringLiteral(" Do you want to proceed?"),
            QStringLiteral(" ❯ 1. Yes"),
            QStringLiteral("   2. No"),
            QString(),
            QStringLiteral(" Esc to cancel · Tab to amend"),
        };
        QCOMPARE(blockedReasonFromScreen(screen), QStringLiteral("permission"));
    }
    void dialogOnScreenWinsOverFreshReport()
    {
        AgentTracker tracker;
        tracker.observe(QStringLiteral("claude"), fixtureLines("claude-working.txt"), kStart);
        tracker.report(Status::Working, kStart);
        const auto dialog = tracker.observe(QStringLiteral("claude"), fixtureLines("claude-blocked.txt"), kStart.addSecs(1));
        QCOMPARE(dialog.status, Status::Blocked);
        QCOMPARE(dialog.blockedReason, QStringLiteral("permission"));
        QCOMPARE(tracker.observe(QStringLiteral("claude"), fixtureLines("claude-working.txt"), kStart.addSecs(2)).status, Status::Working);
    }
    void blockedReasonReadsTheDialog()
    {
        QCOMPARE(blockedReasonFromScreen(fixtureLines("claude-trust-menu.txt")), QStringLiteral("trust"));
        QCOMPARE(blockedReasonFromScreen(fixtureLines("claude-trust.txt")), QStringLiteral("trust"));
        QCOMPARE(blockedReasonFromScreen(fixtureLines("claude-blocked.txt")), QStringLiteral("permission"));
        QCOMPARE(blockedReasonFromScreen(fixtureLines("claude-idle.txt")), QString());
    }

    void transitionWorkingToDoneToIdle()
    {
        QCOMPARE(claudeStatusFromScreen(fixtureLines("claude-working.txt"), Status::Idle), Status::Working);
        QCOMPARE(claudeStatusFromScreen(fixtureLines("claude-idle.txt"), Status::Working), Status::Done);
        QCOMPARE(claudeStatusFromScreen(fixtureLines("claude-idle.txt"), Status::Done), Status::Done);
    }

    void trackerDoneThenMarkSeenIsIdle()
    {
        AgentTracker tracker;
        QCOMPARE(tracker.observe(QStringLiteral("claude"), fixtureLines("claude-working.txt"), kStart).status, Status::Working);
        QCOMPARE(tracker.observe(QStringLiteral("claude"), fixtureLines("claude-idle.txt"), kStart).status, Status::Done);
        tracker.markSeen();
        QCOMPARE(tracker.status(), Status::Idle);
        QCOMPARE(tracker.observe(QStringLiteral("claude"), fixtureLines("claude-idle.txt"), kStart).status, Status::Idle);
    }

    void reportBlockedHoldsForThirtySeconds()
    {
        AgentTracker tracker;
        tracker.observe(QStringLiteral("claude"), fixtureLines("claude-idle.txt"), kStart);
        tracker.report(Status::Blocked, kStart);

        const auto early = tracker.observe(QStringLiteral("claude"), fixtureLines("claude-idle.txt"), kStart.addSecs(10));
        QCOMPARE(early.status, Status::Blocked);

        const auto late = tracker.observe(QStringLiteral("claude"), fixtureLines("claude-idle.txt"), kStart.addSecs(31));
        QCOMPARE(late.status, Status::Done);

        const auto screenAgain = tracker.observe(QStringLiteral("claude"), fixtureLines("claude-blocked.txt"), kStart.addSecs(31));
        QCOMPARE(screenAgain.status, Status::Blocked);
    }

    void markSeenClearsReportedDone()
    {
        AgentTracker tracker;
        tracker.observe(QStringLiteral("claude"), fixtureLines("claude-idle.txt"), kStart);
        tracker.report(Status::Done, kStart);
        tracker.markSeen();
        QCOMPARE(tracker.observe(QStringLiteral("claude"), fixtureLines("claude-idle.txt"), kStart.addSecs(5)).status, Status::Idle);
    }

    void noAgentIsUnknown()
    {
        AgentTracker tracker;
        const auto update = tracker.observe(QStringLiteral("bash"), fixtureLines("claude-working.txt"), kStart);
        QVERIFY(update.agent.isEmpty());
        QCOMPARE(update.status, Status::Unknown);
    }

    void genericAgentFirstScreenIsIdle()
    {
        AgentTracker tracker;
        const auto update = tracker.observe(QStringLiteral("codex"), {QStringLiteral("prompt")}, kStart);
        QCOMPARE(update.agent, QStringLiteral("codex"));
        QCOMPARE(update.status, Status::Idle);
    }

    void genericAgentWorkingWhileScreenChanges()
    {
        AgentTracker tracker;
        const QStringList first{QStringLiteral("prompt")};
        const QStringList second{QStringLiteral("thinking")};
        tracker.observe(QStringLiteral("gemini"), first, kStart);
        QCOMPARE(tracker.observe(QStringLiteral("gemini"), second, kStart.addMSecs(1000)).status, Status::Working);
        QCOMPARE(tracker.observe(QStringLiteral("gemini"), second, kStart.addMSecs(2500)).status, Status::Working);
        QCOMPARE(tracker.observe(QStringLiteral("gemini"), second, kStart.addMSecs(3500)).status, Status::Done);
        tracker.markSeen();
        QCOMPARE(tracker.observe(QStringLiteral("gemini"), second, kStart.addSecs(5)).status, Status::Idle);
    }

    void genericAgentHookReportHoldsForAnyAgent()
    {
        AgentTracker tracker;
        const QStringList screen{QStringLiteral("prompt")};
        tracker.observe(QStringLiteral("aider"), screen, kStart);
        tracker.report(Status::Blocked, kStart);
        QCOMPARE(tracker.observe(QStringLiteral("aider"), screen, kStart.addSecs(10)).status, Status::Blocked);
    }

    void agentForProcess_data()
    {
        QTest::addColumn<QString>("process");
        QTest::addColumn<QString>("agent");
        QTest::newRow("claude") << QStringLiteral("claude") << QStringLiteral("claude");
        QTest::newRow("codex") << QStringLiteral("codex") << QStringLiteral("codex");
        QTest::newRow("gemini") << QStringLiteral("gemini") << QStringLiteral("gemini");
        QTest::newRow("opencode") << QStringLiteral("opencode") << QStringLiteral("opencode");
        QTest::newRow("aider") << QStringLiteral("aider") << QStringLiteral("aider");
        QTest::newRow("cursor-agent") << QStringLiteral("cursor-agent") << QStringLiteral("cursor-agent");
        QTest::newRow("amp") << QStringLiteral("amp") << QStringLiteral("amp");
        QTest::newRow("goose") << QStringLiteral("goose") << QStringLiteral("goose");
        QTest::newRow("qwen") << QStringLiteral("qwen") << QStringLiteral("qwen");
        QTest::newRow("bash") << QStringLiteral("bash") << QString();
        QTest::newRow("node") << QStringLiteral("node") << QString();
        QTest::newRow("empty") << QString() << QString();
    }

    void agentForProcess()
    {
        QFETCH(QString, process);
        QFETCH(QString, agent);
        QCOMPARE(belka::server::agentForProcess(process), agent);
    }

    void bypassFlagIn_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<bool>("bypass");
        QTest::newRow("claude skip") << QStringLiteral("claude --dangerously-skip-permissions") << true;
        QTest::newRow("claude mode spaced") << QStringLiteral("claude --permission-mode bypassPermissions") << true;
        QTest::newRow("claude mode equals") << QStringLiteral("claude --permission-mode=bypassPermissions") << true;
        QTest::newRow("claude mode other") << QStringLiteral("claude --permission-mode plan") << false;
        QTest::newRow("claude model") << QStringLiteral("claude --model haiku") << false;
        QTest::newRow("claude full path") << QStringLiteral("/usr/bin/claude --dangerously-skip-permissions") << true;
        QTest::newRow("codex bypass") << QStringLiteral("codex --dangerously-bypass-approvals-and-sandbox") << true;
        QTest::newRow("codex yolo") << QStringLiteral("codex --yolo") << true;
        QTest::newRow("codex plain") << QStringLiteral("codex --model o3") << false;
        QTest::newRow("gemini yolo") << QStringLiteral("gemini -y") << true;
        QTest::newRow("gemini approval mode") << QStringLiteral("gemini --approval-mode=yolo") << true;
        QTest::newRow("cursor force") << QStringLiteral("cursor-agent --force") << true;
        QTest::newRow("unknown program with flag") << QStringLiteral("npx --dangerously-skip-permissions") << true;
        QTest::newRow("prefix is not the flag") << QStringLiteral("claude --dangerously-skip-permissions-later") << false;
        QTest::newRow("opencode unchecked") << QStringLiteral("opencode --yolo") << false;
        QTest::newRow("empty") << QString() << false;
    }

    void bypassFlagIn()
    {
        QFETCH(QString, command);
        QFETCH(bool, bypass);
        QCOMPARE(belka::server::bypassFlagIn(command.split(QLatin1Char(' '), Qt::SkipEmptyParts)), bypass);
    }

    void agentFromCommandLine_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<QString>("agent");
        QTest::newRow("claude binary") << QStringList{QStringLiteral("/usr/local/bin/claude")} << QStringLiteral("claude");
        QTest::newRow("codex binary") << QStringList{QStringLiteral("codex")} << QStringLiteral("codex");
        QTest::newRow("node codex script")
            << QStringList{QStringLiteral("node"), QStringLiteral("/usr/lib/node_modules/@openai/codex/bin/codex.js")}
            << QStringLiteral("codex");
        QTest::newRow("node gemini module") << QStringList{QStringLiteral("node"), QStringLiteral("/opt/gemini-cli/bin/gemini.mjs")}
                                             << QStringLiteral("gemini");
        QTest::newRow("python aider module") << QStringList{QStringLiteral("python3"), QStringLiteral("-m"), QStringLiteral("aider")}
                                              << QStringLiteral("aider");
        QTest::newRow("node with flag") << QStringList{QStringLiteral("node"), QStringLiteral("--no-warnings"), QStringLiteral("/x/qwen.js")}
                                        << QStringLiteral("qwen");
        QTest::newRow("cursor-agent") << QStringList{QStringLiteral("/usr/bin/cursor-agent")} << QStringLiteral("cursor-agent");
        QTest::newRow("bash") << QStringList{QStringLiteral("bash")} << QString();
        QTest::newRow("grep naming an agent") << QStringList{QStringLiteral("grep"), QStringLiteral("aider"), QStringLiteral("log.txt")} << QString();
        QTest::newRow("other node") << QStringList{QStringLiteral("node"), QStringLiteral("server.js")} << QString();
        QTest::newRow("claudette") << QStringList{QStringLiteral("claudette")} << QString();
        QTest::newRow("empty") << QStringList() << QString();
        QTest::newRow("windows claude binary") << QStringList{QStringLiteral("C:\\Users\\u\\.local\\bin\\claude.exe")}
                                               << QStringLiteral("claude");
        QTest::newRow("windows node claude script")
            << QStringList{QStringLiteral("C:\\Program Files\\nodejs\\node.exe"),
                           QStringLiteral("C:\\Users\\u\\AppData\\Roaming\\npm\\node_modules\\@anthropic-ai\\claude-code\\cli.js")}
            << QStringLiteral("claude");
        QTest::newRow("windows node codex script")
            << QStringList{QStringLiteral("C:\\Program Files\\nodejs\\node.exe"),
                           QStringLiteral("C:\\Users\\u\\AppData\\Roaming\\npm\\node_modules\\@openai\\codex\\bin\\codex.js")}
            << QStringLiteral("codex");
    }

    void agentFromCommandLine()
    {
        QFETCH(QStringList, arguments);
        QFETCH(QString, agent);
        QCOMPARE(belka::server::agentFromCommandLine(arguments), agent);
    }

    void commandLineIsClaude_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<bool>("claude");
        QTest::newRow("binary") << QStringList{QStringLiteral("/usr/local/bin/claude")} << true;
        QTest::newRow("node script") << QStringList{QStringLiteral("node"), QStringLiteral("/opt/x/@anthropic-ai/claude-code/cli.js")} << true;
        QTest::newRow("other node") << QStringList{QStringLiteral("node"), QStringLiteral("server.js")} << false;
        QTest::newRow("claude word only") << QStringList{QStringLiteral("claudette")} << false;
        QTest::newRow("empty") << QStringList() << false;
    }

    void commandLineIsClaude()
    {
        QFETCH(QStringList, arguments);
        QFETCH(bool, claude);
        QCOMPARE(belka::server::commandLineIsClaude(arguments), claude);
    }

    void commandLineFromKernArgs_data()
    {
        QTest::addColumn<QByteArray>("buffer");
        QTest::addColumn<QStringList>("arguments");
        const QByteArray nul(1, '\0');
        const auto header = [](int argc) {
            return QByteArray(reinterpret_cast<const char*>(&argc), sizeof argc);
        };
        QTest::newRow("node running claude")
            << header(2) + QByteArray("/usr/local/bin/node") + nul + nul + QByteArray("node") + nul
                   + QByteArray("/x/claude") + nul
            << QStringList{QStringLiteral("node"), QStringLiteral("/x/claude")};
        QTest::newRow("padding between path and argv")
            << header(1) + QByteArray("/bin/sh") + nul + nul + nul + nul + QByteArray("sh") + nul
            << QStringList{QStringLiteral("sh")};
        QTest::newRow("argc larger than data")
            << header(5) + QByteArray("/bin/x") + nul + QByteArray("x") + nul
            << QStringList{QStringLiteral("x")};
        QTest::newRow("truncated header") << QByteArray(2, '\0') << QStringList();
    }

    void commandLineFromKernArgs()
    {
        QFETCH(QByteArray, buffer);
        QFETCH(QStringList, arguments);
        QCOMPARE(belka::server::commandLineFromKernArgs(buffer), arguments);
    }

    void foregroundProcessNameOfChild()
    {
#if defined(Q_OS_WIN)
        const QString program = QStringLiteral("ping");
        const QStringList arguments = {QStringLiteral("-n"), QStringLiteral("30"), QStringLiteral("127.0.0.1")};
#else
        const QString program = QStringLiteral("sleep");
        const QStringList arguments = {QStringLiteral("5")};
#endif
        Pty pty;
        QVERIFY(pty.start(program, arguments, QString(), QSize(80, 24)));
        QTRY_COMPARE_WITH_TIMEOUT(foregroundProcessName(pty.foregroundPid()), program, 3000);
        pty.terminate();
    }

    void foregroundChildThenBackToShell()
    {
#if defined(Q_OS_WIN)
        const QString shell = QStringLiteral("cmd.exe");
        const QStringList shellArguments = {QStringLiteral("/q")};
        const QString shellName = QStringLiteral("cmd");
        const QByteArray command = "ping -n 30 127.0.0.1\r";
        const QString childName = QStringLiteral("ping");
#elif defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
        const QString shell = QStringLiteral("/bin/bash");
        if (!QFileInfo::exists(shell))
            QSKIP("bash is not installed");
        const QStringList shellArguments = {QStringLiteral("--norc"), QStringLiteral("--noprofile"), QStringLiteral("-i")};
        const QString shellName = QStringLiteral("bash");
        const QByteArray command = "sleep 30\n";
        const QString childName = QStringLiteral("sleep");
#endif
        belka::terminal::clearInheritedCtrlCIgnore();
        Pty pty;
        QVERIFY(pty.start(shell, shellArguments, QString(), QSize(80, 24)));
        QTRY_COMPARE_WITH_TIMEOUT(foregroundProcessName(pty.foregroundPid()), shellName, 5000);
        pty.write(command);
        QTRY_COMPARE_WITH_TIMEOUT(foregroundProcessName(pty.foregroundPid()), childName, 5000);
        pty.write(QByteArray(1, '\x03'));
        QTRY_COMPARE_WITH_TIMEOUT(foregroundProcessName(pty.foregroundPid()), shellName, 5000);
        pty.terminate();
    }

    void foregroundIsDirectChildNotGrandchild()
    {
#if !defined(Q_OS_WIN)
        QSKIP("direct-child rule is implemented for Windows only");
#else
        belka::terminal::clearInheritedCtrlCIgnore();
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("cmd.exe"), {QStringLiteral("/q")}, QString(), QSize(80, 24)));
        QTRY_COMPARE_WITH_TIMEOUT(foregroundProcessName(pty.foregroundPid()), QStringLiteral("cmd"), 5000);
        pty.write("cmd /c ping -n 30 127.0.0.1\r");
        QTRY_VERIFY_WITH_TIMEOUT(pty.foregroundPid() != pty.pid(), 5000);
        QTest::qWait(1500);
        QVERIFY(pty.foregroundPid() != pty.pid());
        QCOMPARE(foregroundProcessName(pty.foregroundPid()), QStringLiteral("cmd"));
        pty.terminate();
#endif
    }

    void foregroundCwdFollowsCd()
    {
#if !defined(Q_OS_LINUX) && !defined(Q_OS_MACOS)
        QSKIP("foreground directory lookup is implemented for Linux and macOS only");
#else
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("cd /tmp && exec sleep 5")},
                          QString(), QSize(80, 24)));
        const QString tmp = QFileInfo(QStringLiteral("/tmp")).canonicalFilePath();
        QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(foregroundCwd(pty.foregroundPid())).canonicalFilePath(), tmp, 3000);
        pty.terminate();
#endif
    }

    void foregroundProcessNameOfNodeRunningClaude()
    {
#if !defined(Q_OS_LINUX)
        QSKIP("command line lookup is implemented for Linux only");
#else
        const QString node = QStandardPaths::findExecutable(QStringLiteral("node"));
        if (node.isEmpty())
            QSKIP("node is not installed");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString script = dir.filePath(QStringLiteral("claude"));
        QFile file(script);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("setTimeout(() => {}, 5000);\n");
        file.close();

        Pty pty;
        QVERIFY(pty.start(node, {script}, QString(), QSize(80, 24)));
        QTRY_COMPARE_WITH_TIMEOUT(foregroundProcessName(pty.foregroundPid()), QStringLiteral("claude"), 3000);
        pty.terminate();
#endif
    }
};

QTEST_GUILESS_MAIN(TstAgentDetector)
#include "tst_agentdetector.moc"
