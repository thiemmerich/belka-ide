#include "protocol/protocol.h"
#include "server/controlserver.h"
#include "server/serverstate.h"
#include "server/store.h"
#include "server/terminalsession.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QPoint>
#include <QProcess>
#include <QRect>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace belka;

namespace {

template <typename Predicate>
bool waitUntil(Predicate predicate, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QTest::qWait(20);
    }
    return true;
}

QJsonObject resultOf(const QJsonObject& response)
{
    return response.value(QStringLiteral("result")).toObject();
}

QString errorCodeOf(const QJsonObject& response)
{
    return response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString();
}

QString errorKeyOf(const QJsonObject& response)
{
    return response.value(QStringLiteral("error")).toObject().value(QStringLiteral("key")).toString();
}

class TestClient {
public:
    explicit TestClient(const QString& socketPath)
    {
        QObject::connect(&m_socket, &QLocalSocket::readyRead, [this] { onReadyRead(); });
        m_socket.connectToServer(socketPath);
        waitUntil([this] { return connected(); });
    }

    bool connected() const { return m_socket.state() == QLocalSocket::ConnectedState; }

    QJsonObject request(const QString& method, const QJsonObject& params = {})
    {
        const int id = ++m_lastId;
        m_socket.write(protocol::encodeLine({{QStringLiteral("id"), id},
                                             {QStringLiteral("method"), method},
                                             {QStringLiteral("params"), params}}));
        waitUntil([this, id] { return m_responses.contains(id); });
        return m_responses.value(id);
    }

    bool waitForEvent(const QString& name)
    {
        return waitUntil([this, name] { return hasEvent(name); });
    }

    void enterRawMode()
    {
        m_raw = m_buffer;
        m_buffer.clear();
        m_rawMode = true;
    }

    void sendRaw(const QByteArray& data) { m_socket.write(data); }
    QByteArray raw() const { return m_raw; }
    QList<QJsonObject> events() const { return m_events; }

private:
    bool hasEvent(const QString& name) const
    {
        for (const QJsonObject& event : m_events) {
            if (event.value(QStringLiteral("event")).toString() == name) {
                return true;
            }
        }
        return false;
    }

    void onReadyRead()
    {
        if (m_rawMode) {
            m_raw.append(m_socket.readAll());
            return;
        }
        m_buffer.append(m_socket.readAll());
        for (qsizetype newline = m_buffer.indexOf('\n'); newline >= 0; newline = m_buffer.indexOf('\n')) {
            const QJsonObject message = QJsonDocument::fromJson(m_buffer.left(newline)).object();
            m_buffer.remove(0, newline + 1);
            if (message.contains(QStringLiteral("event"))) {
                m_events.append(message);
            } else {
                m_responses.insert(message.value(QStringLiteral("id")).toInt(), message);
            }
        }
    }

    QLocalSocket m_socket;
    QByteArray m_buffer;
    QByteArray m_raw;
    bool m_rawMode = false;
    int m_lastId = 0;
    QHash<int, QJsonObject> m_responses;
    QList<QJsonObject> m_events;
};

class Harness {
public:
    Harness()
        : socketPath(dir.path() + QStringLiteral("/run/belka.sock")),
          dataDir(dir.path() + QStringLiteral("/data")),
          workDir(dir.path() + QStringLiteral("/work"))
    {
        QDir().mkpath(workDir);
        start();
    }

    void start()
    {
        state = std::make_unique<server::ServerState>(dataDir, socketPath);
        server = std::make_unique<server::ControlServer>(state.get());
        QString error;
        started = state->isReady() && server->start(socketPath, &error);
    }

    void stop()
    {
        server.reset();
        state.reset();
    }

    QTemporaryDir dir;
    QString socketPath;
    QString dataDir;
    QString workDir;
    std::unique_ptr<server::ServerState> state;
    std::unique_ptr<server::ControlServer> server;
    bool started = false;
};

QString createSpace(TestClient& client, const Harness& harness)
{
    return resultOf(client.request(QStringLiteral("space.create"),
                                   {{QStringLiteral("name"), QStringLiteral("demo")},
                                    {QStringLiteral("cwd"), harness.workDir}}))
        .value(QStringLiteral("id"))
        .toString();
}

QString createTerminal(TestClient& client, const QString& spaceId, const QStringList& command)
{
    QJsonArray commandArray;
    for (const QString& argument : command) {
        commandArray.append(argument);
    }
    return resultOf(client.request(QStringLiteral("terminal.create"),
                                   {{QStringLiteral("spaceId"), spaceId},
                                    {QStringLiteral("command"), commandArray},
                                    {QStringLiteral("cols"), 80},
                                    {QStringLiteral("rows"), 24}}))
        .value(QStringLiteral("id"))
        .toString();
}

QString readText(TestClient& client, const QString& terminalId)
{
    return resultOf(client.request(QStringLiteral("terminal.read"), {{QStringLiteral("terminalId"), terminalId}}))
        .value(QStringLiteral("text"))
        .toString();
}

QString readTokenFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

struct Spawned {
    QString terminalId;
    QString token;
};

Spawned spawnAgentTerminal(TestClient& client, const Harness& harness, const QString& spaceId, const QString& tag)
{
    const QString tokenFile = harness.workDir + QStringLiteral("/token-") + tag;
    const QString terminalId = createTerminal(client, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                               QStringLiteral("printf %s \"$BELKA_TERMINAL_TOKEN\" > \"$0\"; sleep 5"),
                                               tokenFile});
    QString token;
    waitUntil([&] {
        token = readTokenFile(tokenFile);
        return token.size() == 64;
    });
    return {terminalId, token};
}

QJsonObject identify(TestClient& client, const QString& token)
{
    return client.request(QStringLiteral("session.identify"), {{QStringLiteral("token"), token}});
}

QJsonObject identifyAs(TestClient& client, const QString& token, const QString& kind)
{
    return client.request(QStringLiteral("session.identify"),
                          {{QStringLiteral("token"), token}, {QStringLiteral("client"), kind}});
}

bool mcpConnectedIn(TestClient& client, const QString& terminalId)
{
    const QJsonArray terminals = resultOf(client.request(QStringLiteral("state.snapshot"))).value(QStringLiteral("terminals")).toArray();
    for (const QJsonValue& terminal : terminals) {
        if (terminal.toObject().value(QStringLiteral("id")).toString() == terminalId)
            return terminal.toObject().value(QStringLiteral("mcpConnected")).toBool();
    }
    return false;
}

bool terminalUpdatedTo(const TestClient& client, const QString& terminalId, bool connected)
{
    for (const QJsonObject& event : client.events()) {
        const QJsonObject data = event.value(QStringLiteral("data")).toObject();
        if (event.value(QStringLiteral("event")).toString() == QLatin1String("terminal.updated")
            && data.value(QStringLiteral("id")).toString() == terminalId
            && data.value(QStringLiteral("mcpConnected")).toBool() == connected) {
            return true;
        }
    }
    return false;
}

QJsonObject createNoteOn(TestClient& client, const QString& boardId, const QString& title)
{
    return resultOf(client.request(QStringLiteral("note.create"),
                                   {{QStringLiteral("boardId"), boardId}, {QStringLiteral("title"), title}}));
}

QJsonObject createNoteAt(TestClient& client, const QString& boardId, const QString& title, int x, int y)
{
    return resultOf(client.request(QStringLiteral("note.create"),
                                   {{QStringLiteral("boardId"), boardId},
                                    {QStringLiteral("title"), title},
                                    {QStringLiteral("x"), x},
                                    {QStringLiteral("y"), y}}));
}

QRect rectOf(const QJsonObject& note)
{
    return QRect(note.value(QStringLiteral("x")).toInt(), note.value(QStringLiteral("y")).toInt(),
                 protocol::kNoteWidth, protocol::kNoteHeight);
}

bool sawEvent(const TestClient& client, const QString& name, const QString& key, const QString& id)
{
    for (const QJsonObject& event : client.events()) {
        if (event.value(QStringLiteral("event")).toString() == name
            && event.value(QStringLiteral("data")).toObject().value(key).toString() == id) {
            return true;
        }
    }
    return false;
}

QHash<QString, int> queuePositions(TestClient& client, const QString& boardId)
{
    QHash<QString, int> positions;
    const QJsonArray notes = resultOf(client.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), boardId}}))
                                 .value(QStringLiteral("notes"))
                                 .toArray();
    for (const QJsonValue& value : notes) {
        const QJsonObject note = value.toObject();
        positions.insert(note.value(QStringLiteral("id")).toString(), note.value(QStringLiteral("queuePosition")).toInt());
    }
    return positions;
}

QJsonArray queueCall(TestClient& client, const QString& method, const QString& noteId, const QJsonObject& extra = {})
{
    QJsonObject params = extra;
    params.insert(QStringLiteral("noteId"), noteId);
    return resultOf(client.request(method, params)).value(QStringLiteral("notes")).toArray();
}

QJsonObject createActivityOn(TestClient& client, const QString& terminalId, const QString& text, bool current = false)
{
    return resultOf(client.request(QStringLiteral("activity.create"),
                                   {{QStringLiteral("terminalId"), terminalId},
                                    {QStringLiteral("text"), text},
                                    {QStringLiteral("current"), current}}));
}

QJsonArray activitiesOf(TestClient& client, const QString& spaceId)
{
    return resultOf(client.request(QStringLiteral("activity.list"), {{QStringLiteral("spaceId"), spaceId}}))
        .value(QStringLiteral("activities"))
        .toArray();
}

}

#ifdef Q_OS_WIN
#define SKIP_ON_WINDOWS(reason) QSKIP(reason)
#else
#define SKIP_ON_WINDOWS(reason) do {} while (false)
#endif

class TstServer : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void controlProtocolAndSpaceEvents();
    void terminalRunsCommandAndReadsOutput();
    void commandRunsInsideShellThatSurvivesIt();
    void commandArgumentsReachProgramIntact();
    void restartTypesCommandInNewShell();
    void agentIsRecognizedAsChildOfShell();
    void attachedClientReachesProcess();
    void promptIsRefusedWhenAgentBlocked();
    void promptSendsEnterAsSeparateWrite();
    void onlyWindowMarksManagerAndOnePerSpace();
    void managerActsOnlyInItsSpaceAndOnItsWorkers();
    void agentStopAndClearRespectWorkingAndBlocked();
    void agentStartTypesCommandOnLiveTerminal();
    void agentStartResumesStoppedTerminalAfterRestart();
    void agentStartWithCommandDoesNotResume();
    void agentRefusesWhenOtherProgramIsInFront();
    void agentStartOnShellSavesKnownCommand();
    void agentStartRefusesUnsafeOrUnknownCommand();
    void agentCommandBypassFlagsDependOnClient();
    void agentForgetsSavedCommandAndBecomesShell();
    void stateSurvivesRestartWithTerminalsDead();
    void identifyRequiresValidToken();
    void mcpConnectedFollowsMcpClients();
    void identifiedClientSeesOnlyItsSpace();
    void identifiedClientIsRefusedOutsideItsSpace();
    void identifiedClientReceivesOnlyItsEvents();
    void spaceConfigureStoresPatternsAndRefusesAgents();
    void spaceConfigureChangesTheFolder();
    void noteCreateListUpdateMove();
    void noteRejectsBadInput();
    void noteDoneThenUndoRestoresSameId();
    void noteUndoExpires();
    void noteDoneKeepsRowForListDoneAndReopen();
    void doneNoteRejectsEditsAndStaleUndo();
    void notesSurviveRestart();
    void closeSpaceDeletesItsNotes();
    void identifiedAgentWritesOnlyItsBoardAndGeneralWhenAllowed();
    void identifiedAgentReceivesOnlyItsBoardNoteEvents();
    void noteWithoutPositionTakesFreeSlot();
    void noteWithoutPositionSkipsOccupiedSlot();
    void explicitNotePositionIsKept();
    void noteWithoutPositionIgnoresOtherBoards();
    void queueEnqueueAppendsAndIsIdempotent();
    void queueReorderShiftsOthersAndClamps();
    void queueDequeueCompacts();
    void queueDoneCompactsAndEmitsChanges();
    void queueUndoLeavesQueue();
    void queueIsRefusedForAgents();
    void noteUpdateIgnoresQueuePosition();
void lockedNoteIsRedactedForAgents();
void lockedNoteRefusesAgentActions();
void lockedFieldIsWindowOnly();
void lockedEventsAreRedactedForAgents();
void lockedNoteRefusesTerminalManager();
    void worktreeSetValidatesPath();
    void worktreeSetRepeatUpdatesBase();
    void worktreeTwoOnSameTerminal();
    void worktreeClearRemovesOne();
    void worktreeListsOnlyItsSpace();
    void worktreeChangedReachesSpace();
    void worktreeScopeRefusesOtherTerminal();
    void worktreesDieWithTerminalAndSpace();
    void worktreesSurviveRestart();
    void activityCreateListAndStart();
    void activityRejectsBadInput();
    void activityDoneThenUndoRestoresSameId();
    void activityUndoExpires();
    void activityDeleteLeavesNoUndo();
    void activityEventsReachOnlyTheirTerminal();
    void identifiedAgentWorksOnlyItsOwnActivities();
    void activitiesSurviveRestart();
    void activitiesDieWithTheirTerminalAndSpace();
    void titleBurstIsThrottledWithTrailingEdge();
    void statusIsNotThrottledDuringTitleBurst();
    void unchangedTitleEmitsNothing();
    void pullRequestMethodsAndScope();
    void pullRequestsSurviveTerminalAndDieWithSpace();
    void discoverPullRequestsReturnsCandidatesWithoutRegistering();
};

void TstServer::initTestCase()
{
    qputenv("SHELL", "/bin/sh");
    qputenv("ENV", "");
    qputenv("PS1", "$ ");
    qputenv("BELKA_GH_PROGRAM", "/nonexistent/belka-test-gh");
}

void TstServer::controlProtocolAndSpaceEvents()
{
    Harness harness;
    QVERIFY(harness.started);
    TestClient client(harness.socketPath);
    QVERIFY(client.connected());

    const QJsonObject info = resultOf(client.request(QStringLiteral("server.info")));
    QCOMPARE(info.value(QStringLiteral("protocol")).toInt(), protocol::kVersion);
    QCOMPARE(info.value(QStringLiteral("executable")).toString(), QCoreApplication::applicationFilePath());
    QVERIFY(QDateTime::fromString(info.value(QStringLiteral("startedAt")).toString(), Qt::ISODateWithMs).isValid());
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    const QString spaceId = createSpace(client, harness);
    QVERIFY(!spaceId.isEmpty());
    QVERIFY(client.waitForEvent(QStringLiteral("space.created")));

    const QJsonObject snapshot = resultOf(client.request(QStringLiteral("state.snapshot")));
    QCOMPARE(snapshot.value(QStringLiteral("spaces")).toArray().size(), 1);
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("space.create"),
                                        {{QStringLiteral("name"), QStringLiteral("")},
                                         {QStringLiteral("cwd"), harness.workDir}})),
             QStringLiteral("bad_request"));
}

void TstServer::terminalRunsCommandAndReadsOutput()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString spaceId = createSpace(client, harness);
    const QString terminalId = createTerminal(client, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                               QStringLiteral("echo oi; sleep 5")});
    QVERIFY(!terminalId.isEmpty());
    QVERIFY(waitUntil([&] { return readText(client, terminalId).contains(QStringLiteral("oi")); }));
}

void TstServer::commandRunsInsideShellThatSurvivesIt()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient client(harness.socketPath);
    const QString spaceId = createSpace(client, harness);
    const QString terminalId = createTerminal(client, spaceId,
                                              {QStringLiteral("sh"), QStringLiteral("-c"),
                                               QStringLiteral("echo oi; exit")});
    QVERIFY(!terminalId.isEmpty());
    QVERIFY(waitUntil([&] { return readText(client, terminalId).contains(QStringLiteral("\noi")); }));
    QTest::qWait(300);

    TestClient attached(harness.socketPath);
    QVERIFY(attached.request(QStringLiteral("terminal.attach"), {{QStringLiteral("terminalId"), terminalId}})
                .contains(QStringLiteral("result")));
    attached.enterRawMode();
    attached.sendRaw("echo de''pois\r");
    QVERIFY(waitUntil([&] { return readText(client, terminalId).contains(QStringLiteral("depois")); }));
    const QJsonObject terminal = resultOf(client.request(QStringLiteral("state.snapshot")))
                                     .value(QStringLiteral("terminals"))
                                     .toArray()
                                     .first()
                                     .toObject();
    QVERIFY(terminal.value(QStringLiteral("alive")).toBool());
}

void TstServer::commandArgumentsReachProgramIntact()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient client(harness.socketPath);
    const QString spaceId = createSpace(client, harness);
    const QString outFile = harness.workDir + QStringLiteral("/args out");
    const QString terminalId = createTerminal(client, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                               QStringLiteral("printf '%s|' \"$1\" \"$2\" > \"$0\""), outFile,
                                               QStringLiteral("two words"), QStringLiteral("it's $HOME")});
    QVERIFY(!terminalId.isEmpty());
    QString written;
    QVERIFY(waitUntil([&] {
        written = readTokenFile(outFile);
        return !written.isEmpty();
    }));
    QCOMPARE(written, QStringLiteral("two words|it's $HOME|"));
}

void TstServer::restartTypesCommandInNewShell()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    QString terminalId;
    const QString marker = harness.workDir + QStringLiteral("/runs");
    {
        TestClient client(harness.socketPath);
        const QString spaceId = createSpace(client, harness);
        terminalId = createTerminal(client, spaceId,
                                    {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                     QStringLiteral("echo run >> \"$0\""), marker});
        QVERIFY(waitUntil([&] { return readTokenFile(marker) == QStringLiteral("run\n"); }));
    }
    harness.stop();
    harness.start();
    QVERIFY(harness.started);

    TestClient client(harness.socketPath);
    const QJsonObject restarted = resultOf(client.request(QStringLiteral("terminal.restart"),
                                                          {{QStringLiteral("terminalId"), terminalId},
                                                           {QStringLiteral("cols"), 80},
                                                           {QStringLiteral("rows"), 24}}));
    QVERIFY(restarted.value(QStringLiteral("alive")).toBool());
    QVERIFY(waitUntil([&] { return readTokenFile(marker) == QStringLiteral("run\nrun\n"); }));
}

void TstServer::agentIsRecognizedAsChildOfShell()
{
#if !defined(Q_OS_LINUX)
    QSKIP("process name lookup through /proc is Linux only");
#else
    Harness harness;
    const QString fakeAgent = harness.workDir + QStringLiteral("/claude");
    {
        QFile script(fakeAgent);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\nsleep 5\n");
    }
    QVERIFY(QFile::setPermissions(fakeAgent, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    TestClient client(harness.socketPath);
    const QString spaceId = createSpace(client, harness);
    const QString terminalId = createTerminal(client, spaceId, {fakeAgent});
    QVERIFY(!terminalId.isEmpty());
    QVERIFY(waitUntil([&] {
        const QJsonObject terminal = resultOf(client.request(QStringLiteral("state.snapshot")))
                                         .value(QStringLiteral("terminals"))
                                         .toArray()
                                         .first()
                                         .toObject();
        return terminal.value(QStringLiteral("agent")).toString() == QStringLiteral("claude");
    }));
#endif
}

void TstServer::attachedClientReachesProcess()
{
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const QString terminalId = createTerminal(control, spaceId, {QStringLiteral("/bin/cat")});
    QVERIFY(!terminalId.isEmpty());

    TestClient terminal(harness.socketPath);
    const QJsonObject attached = terminal.request(QStringLiteral("terminal.attach"),
                                                  {{QStringLiteral("terminalId"), terminalId}});
    QVERIFY(attached.contains(QStringLiteral("result")));
    QCOMPARE(resultOf(attached).value(QStringLiteral("terminal")).toObject().value(QStringLiteral("id")).toString(),
             terminalId);

    terminal.enterRawMode();
    terminal.sendRaw("ping\n");
    QVERIFY(waitUntil([&] { return terminal.raw().contains("ping"); }));
}

void TstServer::promptSendsEnterAsSeparateWrite()
{
#if !defined(Q_OS_LINUX)
    QSKIP("process name lookup through /proc is Linux only");
#endif
    Harness harness;
    TestClient client(harness.socketPath);
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
    const QString spaceId = createSpace(client, harness);

    const QString ready = harness.workDir + QStringLiteral("/ready");
    const QString log = harness.workDir + QStringLiteral("/reads.log");
    const QString fakeAgent = harness.workDir + QStringLiteral("/claude");
    {
        QFile script(fakeAgent);
        QVERIFY(script.open(QIODevice::WriteOnly));
        const QString body = QStringLiteral(
            "#!/bin/sh\n"
            "stty raw -echo\n"
            "printf ready > '%1'\n"
            "while :; do\n"
            "  c=$(dd bs=4096 count=1 2>/dev/null)\n"
            "  [ -n \"$c\" ] || break\n"
            "  printf '%s|' \"$(printf '%s' \"$c\" | od -An -tx1 | tr -d '\\n')\" >> '%2'\n"
            "done\n")
                                 .arg(ready, log);
        script.write(body.toUtf8());
        script.close();
    }
    QVERIFY(QFile::setPermissions(fakeAgent, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const QString terminalId = createTerminal(client, spaceId, {fakeAgent});
    QVERIFY(!terminalId.isEmpty());
    QVERIFY(waitUntil([&] { return QFile::exists(ready); }));
    QVERIFY(waitUntil([&] {
        const QJsonObject terminal = resultOf(client.request(QStringLiteral("state.snapshot")))
                                         .value(QStringLiteral("terminals"))
                                         .toArray()
                                         .first()
                                         .toObject();
        return terminal.value(QStringLiteral("agent")).toString() == QStringLiteral("claude");
    }));

    QVERIFY(client.request(QStringLiteral("agent.prompt"),
                           {{QStringLiteral("terminalId"), terminalId},
                            {QStringLiteral("text"), QStringLiteral("oi")}})
                .contains(QStringLiteral("result")));
    QVERIFY(client.request(QStringLiteral("agent.prompt"),
                           {{QStringLiteral("terminalId"), terminalId},
                            {QStringLiteral("text"), QStringLiteral("ok")}})
                .contains(QStringLiteral("result")));

    const auto chunks = [&] {
        QStringList parts;
        for (const QString& part : readTokenFile(log).split(QLatin1Char('|')))
            parts.append(part.trimmed());
        return parts;
    };
    QVERIFY(waitUntil([&] { return chunks().count(QStringLiteral("0d")) == 2; }));
    const QStringList reads = chunks();
    QVERIFY(reads.contains(QStringLiteral("6f 69")));
    for (const QString& read : reads)
        QVERIFY(!(read.contains(QStringLiteral("0d")) && read.contains(QStringLiteral("6f"))));
    QCOMPARE(reads.join(QLatin1Char(' ')).simplified(), QStringLiteral("6f 69 0d 6f 6b 0d"));
}

void TstServer::promptIsRefusedWhenAgentBlocked()
{
    Harness harness;
    TestClient client(harness.socketPath);
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
    const QString spaceId = createSpace(client, harness);
    const QString terminalId = createTerminal(client, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                               QStringLiteral("sleep 5")});
    QVERIFY(!terminalId.isEmpty());

    QCOMPARE(errorCodeOf(client.request(QStringLiteral("agent.prompt"),
                                        {{QStringLiteral("terminalId"), terminalId},
                                         {QStringLiteral("text"), QStringLiteral("oi")}})),
             QStringLiteral("bad_request"));

    QVERIFY(client.request(QStringLiteral("agent.report"),
                           {{QStringLiteral("terminalId"), terminalId},
                            {QStringLiteral("status"), QStringLiteral("blocked")}})
                .contains(QStringLiteral("result")));
    QVERIFY(client.waitForEvent(QStringLiteral("terminal.status_changed")));

    const QJsonObject terminal = resultOf(client.request(QStringLiteral("state.snapshot")))
                                     .value(QStringLiteral("terminals"))
                                     .toArray()
                                     .first()
                                     .toObject();
    QCOMPARE(terminal.value(QStringLiteral("status")).toString(), QStringLiteral("blocked"));
    QCOMPARE(terminal.value(QStringLiteral("agent")).toString(), QStringLiteral("claude"));

    QCOMPARE(errorCodeOf(client.request(QStringLiteral("agent.prompt"),
                                        {{QStringLiteral("terminalId"), terminalId},
                                         {QStringLiteral("text"), QStringLiteral("1")}})),
             QStringLiteral("agent_blocked"));
}

void TstServer::stateSurvivesRestartWithTerminalsDead()
{
    Harness harness;
    QString terminalId;
    {
        TestClient client(harness.socketPath);
        const QString spaceId = createSpace(client, harness);
        terminalId = createTerminal(client, spaceId, {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                                      QStringLiteral("sleep 5")});
        QVERIFY(!terminalId.isEmpty());
    }
    harness.stop();
    harness.start();
    QVERIFY(harness.started);

    TestClient client(harness.socketPath);
    const QJsonArray terminals = resultOf(client.request(QStringLiteral("state.snapshot")))
                                     .value(QStringLiteral("terminals"))
                                     .toArray();
    QCOMPARE(terminals.size(), 1);
    const QJsonObject dead = terminals.first().toObject();
    QCOMPARE(dead.value(QStringLiteral("id")).toString(), terminalId);
    QVERIFY(!dead.value(QStringLiteral("alive")).toBool());

    QCOMPARE(createSpace(client, harness), QStringLiteral("s2"));

    const QJsonObject restarted = resultOf(client.request(QStringLiteral("terminal.restart"),
                                                          {{QStringLiteral("terminalId"), terminalId},
                                                           {QStringLiteral("cols"), 80},
                                                           {QStringLiteral("rows"), 24}}));
    QCOMPARE(restarted.value(QStringLiteral("id")).toString(), terminalId);
    QVERIFY(restarted.value(QStringLiteral("alive")).toBool());
}

void TstServer::spaceConfigureStoresPatternsAndRefusesAgents()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    QString spaceId;
    {
        TestClient client(harness.socketPath);
        QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
        spaceId = createSpace(client, harness);
        const QJsonObject configured = resultOf(client.request(
            QStringLiteral("space.configure"),
            {{QStringLiteral("spaceId"), spaceId},
             {QStringLiteral("worktreePatterns"), QJsonArray {QStringLiteral(".worktrees/*/*"), QStringLiteral("  "),
                                                              QStringLiteral("../demo-wt/*")}}}));
        QCOMPARE(configured.value(QStringLiteral("worktreePatterns")).toArray().size(), 2);
        QVERIFY(client.waitForEvent(QStringLiteral("space.updated")));
        QCOMPARE(errorCodeOf(client.request(QStringLiteral("space.configure"),
                                            {{QStringLiteral("spaceId"), QStringLiteral("s404")},
                                             {QStringLiteral("worktreePatterns"), QJsonArray()}})),
                 QStringLiteral("not_found"));
    }

    TestClient control(harness.socketPath);
    const Spawned agent = spawnAgentTerminal(control, harness, spaceId, QStringLiteral("cfg"));
    QVERIFY(!agent.token.isEmpty());
    TestClient rogue(harness.socketPath);
    QVERIFY(resultOf(identify(rogue, agent.token)).contains(QStringLiteral("spaceId")));
    QCOMPARE(errorCodeOf(rogue.request(QStringLiteral("space.configure"),
                                       {{QStringLiteral("spaceId"), spaceId},
                                        {QStringLiteral("worktreePatterns"), QJsonArray()}})),
             QStringLiteral("forbidden"));

    harness.stop();
    harness.start();
    QVERIFY(harness.started);
    TestClient reader(harness.socketPath);
    const QJsonArray patterns = resultOf(reader.request(QStringLiteral("state.snapshot")))
                                    .value(QStringLiteral("spaces"))
                                    .toArray()
                                    .first()
                                    .toObject()
                                    .value(QStringLiteral("worktreePatterns"))
                                    .toArray();
    QCOMPARE(patterns.size(), 2);
    QCOMPARE(patterns.first().toString(), QStringLiteral(".worktrees/*/*"));
}

void TstServer::spaceConfigureChangesTheFolder()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    const QString moved = harness.workDir + QStringLiteral("/moved");
    QVERIFY(QDir().mkpath(moved));
    QString spaceId;
    const auto spaceOf = [](TestClient& client) {
        return resultOf(client.request(QStringLiteral("state.snapshot")))
            .value(QStringLiteral("spaces")).toArray().first().toObject();
    };
    const auto terminalCwd = [](TestClient& client, const QString& id) {
        const QJsonArray terminals = resultOf(client.request(QStringLiteral("state.snapshot")))
                                         .value(QStringLiteral("terminals")).toArray();
        for (const QJsonValue& value : terminals) {
            if (value.toObject().value(QStringLiteral("id")).toString() == id) {
                return value.toObject().value(QStringLiteral("cwd")).toString();
            }
        }
        return QString();
    };
    const auto configure = [&spaceId](TestClient& client, const QJsonValue& cwd, const QJsonArray& patterns) {
        QJsonObject params {{QStringLiteral("spaceId"), spaceId}, {QStringLiteral("worktreePatterns"), patterns}};
        if (!cwd.isUndefined()) {
            params.insert(QStringLiteral("cwd"), cwd);
        }
        return client.request(QStringLiteral("space.configure"), params);
    };
    {
        TestClient client(harness.socketPath);
        QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
        spaceId = createSpace(client, harness);
        const QString before = createTerminal(client, spaceId, {QStringLiteral("/bin/sh")});

        const QJsonObject changed = resultOf(configure(client, QStringLiteral("  ") + moved + QStringLiteral("/ "),
                                                       QJsonArray {QStringLiteral("a/*")}));
        QCOMPARE(changed.value(QStringLiteral("cwd")).toString(), moved);
        QVERIFY(client.waitForEvent(QStringLiteral("space.updated")));
        QCOMPARE(terminalCwd(client, before), harness.workDir);
        const QString after = createTerminal(client, spaceId, {QStringLiteral("/bin/sh")});
        QCOMPARE(terminalCwd(client, after), moved);

        QCOMPARE(resultOf(configure(client, QJsonValue::Undefined, QJsonArray {QStringLiteral("b/*")}))
                     .value(QStringLiteral("cwd")).toString(),
                 moved);

        for (const QString& bad : {moved + QStringLiteral("/nowhere"), QStringLiteral("moved"), QString()}) {
            QCOMPARE(errorCodeOf(configure(client, bad, QJsonArray {QStringLiteral("c/*")})),
                     QStringLiteral("bad_request"));
        }
        QCOMPARE(spaceOf(client).value(QStringLiteral("cwd")).toString(), moved);
        QCOMPARE(spaceOf(client).value(QStringLiteral("worktreePatterns")).toArray(),
                 QJsonArray {QStringLiteral("b/*")});
    }

    harness.stop();
    harness.start();
    QVERIFY(harness.started);
    TestClient reader(harness.socketPath);
    QCOMPARE(spaceOf(reader).value(QStringLiteral("cwd")).toString(), moved);

    QVERIFY(QDir(moved).removeRecursively());
    QCOMPARE(resultOf(configure(reader, moved, QJsonArray {QStringLiteral("d/*")}))
                 .value(QStringLiteral("worktreePatterns")).toArray().size(),
             1);
}

void TstServer::identifyRequiresValidToken()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const Spawned agent = spawnAgentTerminal(control, harness, spaceId, QStringLiteral("a"));
    QVERIFY(!agent.token.isEmpty());

    TestClient rogue(harness.socketPath);
    QCOMPARE(errorCodeOf(identify(rogue, QStringLiteral("0123"))), QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(identify(rogue, QString())), QStringLiteral("forbidden"));

    const QJsonObject identified = identify(rogue, agent.token);
    QCOMPARE(resultOf(identified).value(QStringLiteral("terminalId")).toString(), agent.terminalId);
    QCOMPARE(resultOf(identified).value(QStringLiteral("spaceId")).toString(), spaceId);
    QCOMPARE(errorCodeOf(identify(rogue, agent.token)), QStringLiteral("forbidden"));
}

void TstServer::mcpConnectedFollowsMcpClients()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    QVERIFY(control.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
    const QString spaceId = createSpace(control, harness);
    const Spawned agent = spawnAgentTerminal(control, harness, spaceId, QStringLiteral("mcp"));
    QVERIFY(!agent.token.isEmpty());
    QVERIFY(!mcpConnectedIn(control, agent.terminalId));

    {
        TestClient report(harness.socketPath);
        QVERIFY(identifyAs(report, agent.token, QStringLiteral("report")).contains(QStringLiteral("result")));
    }
    QVERIFY(!mcpConnectedIn(control, agent.terminalId));

    {
        TestClient first(harness.socketPath);
        QVERIFY(identifyAs(first, agent.token, QStringLiteral("mcp")).contains(QStringLiteral("result")));
        QVERIFY(mcpConnectedIn(control, agent.terminalId));
        QVERIFY(waitUntil([&] { return terminalUpdatedTo(control, agent.terminalId, true); }));
        {
            TestClient second(harness.socketPath);
            QVERIFY(identifyAs(second, agent.token, QStringLiteral("mcp")).contains(QStringLiteral("result")));
            QVERIFY(mcpConnectedIn(control, agent.terminalId));
        }
        QTest::qWait(200);
        QVERIFY(mcpConnectedIn(control, agent.terminalId));
    }
    QVERIFY(waitUntil([&] { return !mcpConnectedIn(control, agent.terminalId); }));
    QVERIFY(waitUntil([&] { return terminalUpdatedTo(control, agent.terminalId, false); }));

    {
        TestClient attaching(harness.socketPath);
        QVERIFY(identifyAs(attaching, agent.token, QStringLiteral("mcp")).contains(QStringLiteral("result")));
        QVERIFY(mcpConnectedIn(control, agent.terminalId));
        QVERIFY(attaching.request(QStringLiteral("terminal.attach"), {{QStringLiteral("terminalId"), agent.terminalId}})
                    .contains(QStringLiteral("result")));
    }
    QVERIFY(waitUntil([&] { return !mcpConnectedIn(control, agent.terminalId); }));
}

void TstServer::identifiedClientSeesOnlyItsSpace()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceA = createSpace(control, harness);
    const QString spaceB = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("a"));
    const Spawned b = spawnAgentTerminal(control, harness, spaceB, QStringLiteral("b"));
    QCOMPARE(resultOf(control.request(QStringLiteral("state.snapshot"))).value(QStringLiteral("spaces")).toArray().size(),
             2);

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));
    const QJsonObject snapshot = resultOf(agent.request(QStringLiteral("state.snapshot")));
    const QJsonArray spaces = snapshot.value(QStringLiteral("spaces")).toArray();
    QCOMPARE(spaces.size(), 1);
    QCOMPARE(spaces.first().toObject().value(QStringLiteral("id")).toString(), spaceA);
    const QJsonArray terminals = snapshot.value(QStringLiteral("terminals")).toArray();
    QCOMPARE(terminals.size(), 1);
    QCOMPARE(terminals.first().toObject().value(QStringLiteral("id")).toString(), a.terminalId);
    QVERIFY(b.token != a.token);
}

void TstServer::identifiedClientIsRefusedOutsideItsSpace()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceA = createSpace(control, harness);
    const QString spaceB = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("a"));
    const Spawned b = spawnAgentTerminal(control, harness, spaceB, QStringLiteral("b"));
    const QString otherA = createTerminal(control, spaceA,
                                          {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));

    const QString forbidden = QStringLiteral("forbidden");
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("agent.prompt"),
                                       {{QStringLiteral("terminalId"), b.terminalId},
                                        {QStringLiteral("text"), QStringLiteral("oi")}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("terminal.read"),
                                       {{QStringLiteral("terminalId"), b.terminalId}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("terminal.attach"),
                                       {{QStringLiteral("terminalId"), b.terminalId}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("terminal.rename"),
                                       {{QStringLiteral("terminalId"), b.terminalId},
                                        {QStringLiteral("name"), QStringLiteral("x")}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("terminal.resize"),
                                       {{QStringLiteral("terminalId"), b.terminalId},
                                        {QStringLiteral("cols"), 80},
                                        {QStringLiteral("rows"), 24}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("space.create"),
                                       {{QStringLiteral("name"), QStringLiteral("x")},
                                        {QStringLiteral("cwd"), harness.workDir}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("terminal.create"),
                                       {{QStringLiteral("spaceId"), spaceA},
                                        {QStringLiteral("command"), QJsonArray {QStringLiteral("/bin/sh")}},
                                        {QStringLiteral("cols"), 80},
                                        {QStringLiteral("rows"), 24}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("terminal.close"),
                                       {{QStringLiteral("terminalId"), otherA}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("agent.report"),
                                       {{QStringLiteral("terminalId"), otherA},
                                        {QStringLiteral("status"), QStringLiteral("blocked")}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("server.shutdown"))), forbidden);
    QCOMPARE(errorCodeOf(identify(agent, b.token)), forbidden);

    QVERIFY(agent.request(QStringLiteral("terminal.read"), {{QStringLiteral("terminalId"), a.terminalId}})
                .contains(QStringLiteral("result")));
    QVERIFY(agent.request(QStringLiteral("agent.report"),
                          {{QStringLiteral("terminalId"), a.terminalId}, {QStringLiteral("status"), QStringLiteral("idle")}})
                .contains(QStringLiteral("result")));
}

void TstServer::identifiedClientReceivesOnlyItsEvents()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceA = createSpace(control, harness);
    const QString spaceB = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("a"));

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));
    QVERIFY(agent.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    const QString sleepCommand = QStringLiteral("sleep 5");
    const QString bTerminal = createTerminal(control, spaceB,
                                             {QStringLiteral("/bin/sh"), QStringLiteral("-c"), sleepCommand});
    const QString aTerminal = createTerminal(control, spaceA,
                                             {QStringLiteral("/bin/sh"), QStringLiteral("-c"), sleepCommand});
    QVERIFY(waitUntil([&] { return sawEvent(agent, QStringLiteral("terminal.created"), QStringLiteral("id"), aTerminal); }));
    QVERIFY(!sawEvent(agent, QStringLiteral("terminal.created"), QStringLiteral("id"), bTerminal));

    QVERIFY(control.request(QStringLiteral("terminal.close"), {{QStringLiteral("terminalId"), bTerminal}})
                .contains(QStringLiteral("result")));
    QVERIFY(control.request(QStringLiteral("terminal.close"), {{QStringLiteral("terminalId"), aTerminal}})
                .contains(QStringLiteral("result")));
    QVERIFY(waitUntil([&] {
        return sawEvent(agent, QStringLiteral("terminal.closed"), QStringLiteral("terminalId"), aTerminal);
    }));
    QVERIFY(!sawEvent(agent, QStringLiteral("terminal.closed"), QStringLiteral("terminalId"), bTerminal));
}

void TstServer::noteCreateListUpdateMove()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);

    const QJsonObject created = createNoteOn(client, space, QStringLiteral("Revisar PR"));
    QCOMPARE(created.value(QStringLiteral("id")).toString(), QStringLiteral("n1"));
    QCOMPARE(created.value(QStringLiteral("boardId")).toString(), space);
    QCOMPARE(created.value(QStringLiteral("author")).toString(), QStringLiteral("user"));
    QCOMPARE(created.value(QStringLiteral("color")).toString(), QStringLiteral("yellow"));
    QVERIFY(created.value(QStringLiteral("createdAt")).toString().endsWith(QLatin1Char('Z')));

    const QJsonArray listed = resultOf(client.request(QStringLiteral("note.list"),
                                                      {{QStringLiteral("boardId"), space}}))
                                  .value(QStringLiteral("notes"))
                                  .toArray();
    QCOMPARE(listed.size(), 1);

    const QJsonObject updated = resultOf(client.request(
        QStringLiteral("note.update"),
        {{QStringLiteral("noteId"), QStringLiteral("n1")},
         {QStringLiteral("title"), QStringLiteral("Revisar PR 2")},
         {QStringLiteral("tags"), QJsonArray {QStringLiteral("feature")}}}));
    QCOMPARE(updated.value(QStringLiteral("title")).toString(), QStringLiteral("Revisar PR 2"));
    QCOMPARE(updated.value(QStringLiteral("tags")).toArray().size(), 1);

    const QJsonObject moved = resultOf(client.request(QStringLiteral("note.move"),
                                                      {{QStringLiteral("noteId"), QStringLiteral("n1")},
                                                       {QStringLiteral("x"), 40},
                                                       {QStringLiteral("y"), 12}}));
    QCOMPARE(moved.value(QStringLiteral("x")).toInt(), 40);
    QCOMPARE(moved.value(QStringLiteral("y")).toInt(), 12);
    QCOMPARE(moved.value(QStringLiteral("title")).toString(), QStringLiteral("Revisar PR 2"));
}

namespace {

bool mentionsAny(const QJsonObject& object, const QStringList& needles)
{
    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    for (const QString& needle : needles) {
        if (json.contains(needle.toUtf8())) {
            return true;
        }
    }
    return false;
}

const QStringList kLockedSecrets {QStringLiteral("titulo-secreto"), QStringLiteral("corpo-secreto"),
                                  QStringLiteral("tag-secreta"), QStringLiteral("https://segredo.example"),
                                  QStringLiteral("responsavel-secreto")};

QJsonObject secretNote(TestClient& client, const QString& boardId, const QString& title)
{
    const QJsonObject created = resultOf(client.request(
        QStringLiteral("note.create"),
        {{QStringLiteral("boardId"), boardId},
         {QStringLiteral("title"), title},
         {QStringLiteral("body"), QStringLiteral("corpo-secreto")},
         {QStringLiteral("tags"), QJsonArray {QStringLiteral("tag-secreta")}},
         {QStringLiteral("links"), QJsonArray {QStringLiteral("https://segredo.example")}},
         {QStringLiteral("assignee"), QStringLiteral("responsavel-secreto")}}));
    return created;
}

QJsonObject setNoteLocked(TestClient& client, const QString& noteId, bool locked)
{
    return client.request(QStringLiteral("note.update"),
                          {{QStringLiteral("noteId"), noteId}, {QStringLiteral("locked"), locked}});
}

QJsonObject eventData(const TestClient& client, const QString& name, const QString& key, const QString& id)
{
    for (const QJsonObject& event : client.events()) {
        const QJsonObject data = event.value(QStringLiteral("data")).toObject();
        if (event.value(QStringLiteral("event")).toString() == name && data.value(key).toString() == id) {
            return data;
        }
    }
    return {};
}

}

void TstServer::lockedNoteIsRedactedForAgents()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned agentTerminal = spawnAgentTerminal(control, harness, space, QStringLiteral("lk"));
    const QString noteId = secretNote(control, space, QStringLiteral("titulo-secreto")).value(QStringLiteral("id")).toString();
    const QString doneId = secretNote(control, space, QStringLiteral("titulo-secreto")).value(QStringLiteral("id")).toString();
    QVERIFY(resultOf(setNoteLocked(control, noteId, true)).value(QStringLiteral("locked")).toBool());
    QVERIFY(resultOf(setNoteLocked(control, doneId, true)).value(QStringLiteral("locked")).toBool());
    QVERIFY(control.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), doneId}}).contains(QStringLiteral("result")));

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, agentTerminal.token).contains(QStringLiteral("result")));
    const QJsonObject listed = resultOf(agent.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}));
    QVERIFY(!mentionsAny(listed, kLockedSecrets));
    QCOMPARE(listed.value(QStringLiteral("notes")).toArray().size(), 1);
    const QJsonObject redacted = listed.value(QStringLiteral("notes")).toArray().first().toObject();
    QCOMPARE(redacted.value(QStringLiteral("id")).toString(), noteId);
    QVERIFY(redacted.value(QStringLiteral("locked")).toBool());
    QCOMPARE(redacted.value(QStringLiteral("boardId")).toString(), space);
    QVERIFY(!redacted.contains(QStringLiteral("author")));
    QVERIFY(!redacted.contains(QStringLiteral("doneBy")));

    const QJsonObject doneListed = resultOf(agent.request(QStringLiteral("note.listDone"), {{QStringLiteral("boardId"), space}}));
    QVERIFY(!mentionsAny(doneListed, kLockedSecrets));
    QCOMPARE(doneListed.value(QStringLiteral("notes")).toArray().size(), 1);

    QVERIFY(!resultOf(setNoteLocked(control, noteId, false)).value(QStringLiteral("locked")).toBool());
    const QJsonObject unlocked = resultOf(agent.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}));
    QCOMPARE(unlocked.value(QStringLiteral("notes")).toArray().first().toObject().value(QStringLiteral("title")).toString(),
             QStringLiteral("titulo-secreto"));
}

void TstServer::lockedNoteRefusesAgentActions()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned agentTerminal = spawnAgentTerminal(control, harness, space, QStringLiteral("act"));
    const QString lockedId = secretNote(control, space, QStringLiteral("titulo-secreto")).value(QStringLiteral("id")).toString();
    const QString doneId = secretNote(control, space, QStringLiteral("titulo-secreto")).value(QStringLiteral("id")).toString();
    QVERIFY(resultOf(setNoteLocked(control, lockedId, true)).value(QStringLiteral("locked")).toBool());
    QVERIFY(resultOf(setNoteLocked(control, doneId, true)).value(QStringLiteral("locked")).toBool());
    const QString undoToken = resultOf(control.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), doneId}}))
                                  .value(QStringLiteral("undoToken"))
                                  .toString();
    QVERIFY(!undoToken.isEmpty());

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, agentTerminal.token).contains(QStringLiteral("result")));
    const QJsonObject before = resultOf(control.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                                   .value(QStringLiteral("notes")).toArray().first().toObject();

    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("note.update"),
                                      {{QStringLiteral("noteId"), lockedId}, {QStringLiteral("title"), QStringLiteral("troca")}})),
             QStringLiteral("note_locked"));
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("note.move"),
                                      {{QStringLiteral("noteId"), lockedId}, {QStringLiteral("x"), 5}, {QStringLiteral("y"), 6}})),
             QStringLiteral("note_locked"));
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), lockedId}})),
             QStringLiteral("note_locked"));
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("note.reopen"), {{QStringLiteral("noteId"), doneId}})),
             QStringLiteral("note_locked"));
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("note.undo"), {{QStringLiteral("undoToken"), undoToken}})),
             QStringLiteral("note_locked"));

    const QJsonObject after = resultOf(control.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                                  .value(QStringLiteral("notes")).toArray().first().toObject();
    QCOMPARE(after.value(QStringLiteral("title")).toString(), before.value(QStringLiteral("title")).toString());
    QCOMPARE(after.value(QStringLiteral("x")).toInt(), before.value(QStringLiteral("x")).toInt());
    QCOMPARE(after.value(QStringLiteral("y")).toInt(), before.value(QStringLiteral("y")).toInt());
    QVERIFY(resultOf(control.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                .value(QStringLiteral("notes")).toArray().first().toObject().value(QStringLiteral("locked")).toBool());
    QCOMPARE(resultOf(control.request(QStringLiteral("note.listDone"), {{QStringLiteral("boardId"), space}}))
                 .value(QStringLiteral("notes")).toArray().size(), 1);
}

void TstServer::lockedFieldIsWindowOnly()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned agentTerminal = spawnAgentTerminal(control, harness, space, QStringLiteral("fld"));
    const QString noteId = secretNote(control, space, QStringLiteral("livre")).value(QStringLiteral("id")).toString();

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, agentTerminal.token).contains(QStringLiteral("result")));
    QCOMPARE(errorKeyOf(setNoteLocked(agent, noteId, true)), QStringLiteral("window_only"));
    QCOMPARE(errorKeyOf(setNoteLocked(agent, noteId, false)), QStringLiteral("window_only"));
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("note.create"),
                                      {{QStringLiteral("boardId"), space}, {QStringLiteral("title"), QStringLiteral("x")},
                                       {QStringLiteral("locked"), true}})),
             QStringLiteral("window_only"));
    QVERIFY(!resultOf(control.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                 .value(QStringLiteral("notes")).toArray().first().toObject().value(QStringLiteral("locked")).toBool());
}

void TstServer::lockedEventsAreRedactedForAgents()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned agentTerminal = spawnAgentTerminal(control, harness, space, QStringLiteral("evt"));
    QVERIFY(control.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, agentTerminal.token).contains(QStringLiteral("result")));
    QVERIFY(agent.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    const QString noteId = secretNote(control, space, QStringLiteral("titulo-secreto")).value(QStringLiteral("id")).toString();
    QVERIFY(waitUntil([&] { return sawEvent(agent, QStringLiteral("note.created"), QStringLiteral("id"), noteId); }));

    QVERIFY(setNoteLocked(control, noteId, true).contains(QStringLiteral("result")));
    QVERIFY(waitUntil([&] { return sawEvent(agent, QStringLiteral("note.updated"), QStringLiteral("id"), noteId); }));
    const QJsonObject updated = eventData(agent, QStringLiteral("note.updated"), QStringLiteral("id"), noteId);
    QVERIFY(updated.value(QStringLiteral("locked")).toBool());
    QVERIFY(!mentionsAny(updated, kLockedSecrets));
    QVERIFY(!updated.contains(QStringLiteral("title")));

    QVERIFY(control.request(QStringLiteral("note.enqueue"), {{QStringLiteral("noteId"), noteId}}).contains(QStringLiteral("result")));
    QVERIFY(waitUntil([&] { return sawEvent(agent, QStringLiteral("note.changed"), QStringLiteral("id"), noteId); }));
    QVERIFY(!mentionsAny(eventData(agent, QStringLiteral("note.changed"), QStringLiteral("id"), noteId), kLockedSecrets));

    QVERIFY(control.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), noteId}}).contains(QStringLiteral("result")));
    QVERIFY(waitUntil([&] { return sawEvent(agent, QStringLiteral("note.done"), QStringLiteral("noteId"), noteId); }));
    const QJsonObject doneForAgent = eventData(agent, QStringLiteral("note.done"), QStringLiteral("noteId"), noteId);
    QVERIFY(!doneForAgent.contains(QStringLiteral("title")));
    QVERIFY(!mentionsAny(doneForAgent, kLockedSecrets));

    QVERIFY(waitUntil([&] { return sawEvent(control, QStringLiteral("note.done"), QStringLiteral("noteId"), noteId); }));
    QCOMPARE(eventData(control, QStringLiteral("note.done"), QStringLiteral("noteId"), noteId)
                 .value(QStringLiteral("title")).toString(),
             QStringLiteral("titulo-secreto"));
    QVERIFY(sawEvent(control, QStringLiteral("note.updated"), QStringLiteral("id"), noteId));
    QVERIFY(!eventData(control, QStringLiteral("note.updated"), QStringLiteral("id"), noteId)
                 .value(QStringLiteral("title")).toString().isEmpty());
}

void TstServer::lockedNoteRefusesTerminalManager()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned manager = spawnAgentTerminal(control, harness, space, QStringLiteral("mgl"));
    const QString noteId = secretNote(control, space, QStringLiteral("titulo-secreto")).value(QStringLiteral("id")).toString();
    QVERIFY(setNoteLocked(control, noteId, true).contains(QStringLiteral("result")));
    QVERIFY(resultOf(control.request(QStringLiteral("terminal.setManager"),
                                     {{QStringLiteral("terminalId"), manager.terminalId},
                                      {QStringLiteral("manager"), true}}))
                .value(QStringLiteral("manager"))
                .toBool());

    TestClient asManager(harness.socketPath);
    QVERIFY(identify(asManager, manager.token).contains(QStringLiteral("result")));
    QCOMPARE(errorKeyOf(asManager.request(QStringLiteral("note.update"),
                                          {{QStringLiteral("noteId"), noteId}, {QStringLiteral("title"), QStringLiteral("x")}})),
             QStringLiteral("note_locked"));
    const QJsonObject listed = resultOf(asManager.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}));
    QVERIFY(!mentionsAny(listed, kLockedSecrets));
}

void TstServer::noteRejectsBadInput()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);

    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.create"),
                                        {{QStringLiteral("boardId"), space}, {QStringLiteral("title"), QStringLiteral("  ")}})),
             QStringLiteral("bad_request"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.create"),
                                        {{QStringLiteral("boardId"), space},
                                         {QStringLiteral("title"), QStringLiteral("x")},
                                         {QStringLiteral("color"), QStringLiteral("roxo")}})),
             QStringLiteral("bad_request"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.create"),
                                        {{QStringLiteral("boardId"), QStringLiteral("s999")},
                                         {QStringLiteral("title"), QStringLiteral("x")}})),
             QStringLiteral("not_found"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.move"),
                                        {{QStringLiteral("noteId"), QStringLiteral("n404")},
                                         {QStringLiteral("x"), 1},
                                         {QStringLiteral("y"), 1}})),
             QStringLiteral("not_found"));
}

void TstServer::noteDoneThenUndoRestoresSameId()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
    createNoteOn(client, space, QStringLiteral("apagar"));

    const QJsonObject done = resultOf(client.request(QStringLiteral("note.done"),
                                                     {{QStringLiteral("noteId"), QStringLiteral("n1")}}));
    const QString token = done.value(QStringLiteral("undoToken")).toString();
    QVERIFY(!token.isEmpty());
    QCOMPARE(resultOf(client.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                 .value(QStringLiteral("notes"))
                 .toArray()
                 .size(),
             0);
    QVERIFY(waitUntil([&] { return sawEvent(client, QStringLiteral("note.done"), QStringLiteral("noteId"), QStringLiteral("n1")); }));

    const QJsonObject back = resultOf(client.request(QStringLiteral("note.undo"),
                                                     {{QStringLiteral("undoToken"), token}}));
    QCOMPARE(back.value(QStringLiteral("id")).toString(), QStringLiteral("n1"));
    QCOMPARE(back.value(QStringLiteral("title")).toString(), QStringLiteral("apagar"));
    QCOMPARE(resultOf(client.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                 .value(QStringLiteral("notes"))
                 .toArray()
                 .size(),
             1);
}

void TstServer::noteUndoExpires()
{
    Harness harness;
    harness.state->setUndoWindowMs(200);
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    createNoteOn(client, space, QStringLiteral("vencido"));

    const QString token = resultOf(client.request(QStringLiteral("note.done"),
                                                  {{QStringLiteral("noteId"), QStringLiteral("n1")}}))
                              .value(QStringLiteral("undoToken"))
                              .toString();
    QTest::qWait(400);
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.undo"), {{QStringLiteral("undoToken"), token}})),
             QStringLiteral("not_found"));
}

void TstServer::noteDoneKeepsRowForListDoneAndReopen()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    createNoteOn(client, space, QStringLiteral("concluir"));
    createNoteOn(client, space, QStringLiteral("fica"));
    const QJsonObject boardParams {{QStringLiteral("boardId"), space}};
    const QJsonObject donePart {{QStringLiteral("noteId"), QStringLiteral("n1")}};
    resultOf(client.request(QStringLiteral("note.done"), donePart));

    const QJsonArray active = resultOf(client.request(QStringLiteral("note.list"), boardParams)).value(QStringLiteral("notes")).toArray();
    QCOMPARE(active.size(), 1);
    QCOMPARE(active.first().toObject().value(QStringLiteral("id")).toString(), QStringLiteral("n2"));

    const QJsonArray done = resultOf(client.request(QStringLiteral("note.listDone"), boardParams)).value(QStringLiteral("notes")).toArray();
    QCOMPARE(done.size(), 1);
    QCOMPARE(done.first().toObject().value(QStringLiteral("id")).toString(), QStringLiteral("n1"));
    QVERIFY(!done.first().toObject().value(QStringLiteral("doneAt")).isNull());
    QCOMPARE(done.first().toObject().value(QStringLiteral("doneBy")).toString(), QStringLiteral("user"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.done"), donePart)), QStringLiteral("not_found"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.reopen"), {{QStringLiteral("noteId"), QStringLiteral("n2")}})),
             QStringLiteral("not_found"));

    const QJsonObject reopened = resultOf(client.request(QStringLiteral("note.reopen"), donePart));
    QCOMPARE(reopened.value(QStringLiteral("id")).toString(), QStringLiteral("n1"));
    QVERIFY(reopened.value(QStringLiteral("doneAt")).isNull());
    QCOMPARE(reopened.value(QStringLiteral("queuePosition")).toInt(), 0);
    QCOMPARE(resultOf(client.request(QStringLiteral("note.list"), boardParams)).value(QStringLiteral("notes")).toArray().size(), 2);
    QCOMPARE(resultOf(client.request(QStringLiteral("note.listDone"), boardParams)).value(QStringLiteral("notes")).toArray().size(), 0);
}

void TstServer::doneNoteRejectsEditsAndStaleUndo()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    createNoteOn(client, space, QStringLiteral("concluir"));
    const QJsonObject notePart {{QStringLiteral("noteId"), QStringLiteral("n1")}};
    const QString token = resultOf(client.request(QStringLiteral("note.done"), notePart))
                              .value(QStringLiteral("undoToken"))
                              .toString();

    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.update"),
                                        {{QStringLiteral("noteId"), QStringLiteral("n1")},
                                         {QStringLiteral("title"), QStringLiteral("editado")}})),
             QStringLiteral("not_found"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.move"),
                                        {{QStringLiteral("noteId"), QStringLiteral("n1")},
                                         {QStringLiteral("x"), 40},
                                         {QStringLiteral("y"), 12}})),
             QStringLiteral("not_found"));

    resultOf(client.request(QStringLiteral("note.reopen"), notePart));
    resultOf(client.request(QStringLiteral("note.update"),
                            {{QStringLiteral("noteId"), QStringLiteral("n1")},
                             {QStringLiteral("title"), QStringLiteral("renomeado")}}));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.undo"), {{QStringLiteral("undoToken"), token}})),
             QStringLiteral("not_found"));
    const QJsonArray active = resultOf(client.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                                  .value(QStringLiteral("notes"))
                                  .toArray();
    QCOMPARE(active.size(), 1);
    QCOMPARE(active.first().toObject().value(QStringLiteral("title")).toString(), QStringLiteral("renomeado"));
}

void TstServer::notesSurviveRestart()
{
    Harness harness;
    QString space;
    {
        TestClient client(harness.socketPath);
        space = createSpace(client, harness);
        createNoteOn(client, space, QStringLiteral("guardado"));
    }
    harness.stop();
    harness.start();
    QVERIFY(harness.started);

    TestClient client(harness.socketPath);
    const QJsonArray notes = resultOf(client.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                                 .value(QStringLiteral("notes"))
                                 .toArray();
    QCOMPARE(notes.size(), 1);
    QCOMPARE(notes.first().toObject().value(QStringLiteral("title")).toString(), QStringLiteral("guardado"));
    QCOMPARE(createNoteOn(client, space, QStringLiteral("depois")).value(QStringLiteral("id")).toString(),
             QStringLiteral("n2"));
}

void TstServer::closeSpaceDeletesItsNotes()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString spaceA = createSpace(client, harness);
    const QString spaceB = createSpace(client, harness);
    createNoteOn(client, spaceA, QStringLiteral("do A"));
    createNoteOn(client, spaceA, QStringLiteral("apagar"));
    const QString noteB = createNoteOn(client, spaceB, QStringLiteral("do B")).value(QStringLiteral("id")).toString();
    const QString token = resultOf(client.request(QStringLiteral("note.done"),
                                                  {{QStringLiteral("noteId"), QStringLiteral("n2")}}))
                              .value(QStringLiteral("undoToken"))
                              .toString();
    QVERIFY(!token.isEmpty());

    QVERIFY(client.request(QStringLiteral("space.close"), {{QStringLiteral("spaceId"), spaceA}})
                .contains(QStringLiteral("result")));

    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), spaceA}})),
             QStringLiteral("not_found"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.undo"), {{QStringLiteral("undoToken"), token}})),
             QStringLiteral("not_found"));
    const QJsonArray kept = resultOf(client.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), spaceB}}))
                                .value(QStringLiteral("notes"))
                                .toArray();
    QCOMPARE(kept.size(), 1);
    QCOMPARE(kept.first().toObject().value(QStringLiteral("id")).toString(), noteB);
}

void TstServer::identifiedAgentWritesOnlyItsBoardAndGeneralWhenAllowed()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceA = createSpace(control, harness);
    const QString spaceB = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("a"));
    const QString foreignNote = createNoteOn(control, spaceB, QStringLiteral("de outro space"))
                                    .value(QStringLiteral("id"))
                                    .toString();

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));

    const QJsonObject own = createNoteOn(agent, spaceA, QStringLiteral("do agente"));
    QCOMPARE(own.value(QStringLiteral("author")).toString(), a.terminalId);
    const QString ownNote = own.value(QStringLiteral("id")).toString();

    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.create"),
                                       {{QStringLiteral("boardId"), spaceB}, {QStringLiteral("title"), QStringLiteral("invasao")}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), spaceB}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.update"),
                                       {{QStringLiteral("noteId"), foreignNote}, {QStringLiteral("title"), QStringLiteral("x")}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), foreignNote}})),
             QStringLiteral("forbidden"));

    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.create"),
                                       {{QStringLiteral("boardId"), QStringLiteral("general")},
                                        {QStringLiteral("title"), QStringLiteral("geral")}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), QStringLiteral("general")}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("terminal.setPermissions"),
                                       {{QStringLiteral("terminalId"), a.terminalId},
                                        {QStringLiteral("canWriteGeneral"), true}})),
             QStringLiteral("forbidden"));

    QVERIFY(control.request(QStringLiteral("terminal.setPermissions"),
                            {{QStringLiteral("terminalId"), a.terminalId}, {QStringLiteral("canWriteGeneral"), true}})
                .contains(QStringLiteral("result")));
    QVERIFY(!createNoteOn(agent, QStringLiteral("general"), QStringLiteral("geral")).value(QStringLiteral("id")).toString().isEmpty());
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.update"),
                                       {{QStringLiteral("noteId"), foreignNote}, {QStringLiteral("title"), QStringLiteral("x")}})),
             QStringLiteral("forbidden"));

    QVERIFY(!ownNote.isEmpty());
}

void TstServer::identifiedAgentReceivesOnlyItsBoardNoteEvents()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceA = createSpace(control, harness);
    const QString spaceB = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("a"));

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));
    QVERIFY(agent.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    const QString noteB = createNoteOn(control, spaceB, QStringLiteral("so do B")).value(QStringLiteral("id")).toString();
    const QString noteA = createNoteOn(control, spaceA, QStringLiteral("do A")).value(QStringLiteral("id")).toString();
    QVERIFY(waitUntil([&] { return sawEvent(agent, QStringLiteral("note.created"), QStringLiteral("id"), noteA); }));
    QVERIFY(!sawEvent(agent, QStringLiteral("note.created"), QStringLiteral("id"), noteB));

    QVERIFY(control.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), noteB}}).contains(QStringLiteral("result")));
    QVERIFY(control.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), noteA}}).contains(QStringLiteral("result")));
    QVERIFY(waitUntil([&] { return sawEvent(agent, QStringLiteral("note.done"), QStringLiteral("noteId"), noteA); }));
    QVERIFY(!sawEvent(agent, QStringLiteral("note.done"), QStringLiteral("noteId"), noteB));
}

void TstServer::noteWithoutPositionTakesFreeSlot()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);

    const QJsonObject first = createNoteOn(client, space, QStringLiteral("um"));
    const QJsonObject second = createNoteOn(client, space, QStringLiteral("dois"));
    const QJsonObject third = createNoteOn(client, space, QStringLiteral("tres"));
    QCOMPARE(rectOf(first).topLeft(), QPoint(24, 24));
    QVERIFY(!rectOf(first).intersects(rectOf(second)));
    QVERIFY(!rectOf(first).intersects(rectOf(third)));
    QVERIFY(!rectOf(second).intersects(rectOf(third)));
}

void TstServer::noteWithoutPositionSkipsOccupiedSlot()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);

    createNoteAt(client, space, QStringLiteral("ocupa"), 24, 24);
    const QJsonObject next = createNoteOn(client, space, QStringLiteral("livre"));
    QCOMPARE(rectOf(next).topLeft(), QPoint(264, 24));
}

void TstServer::explicitNotePositionIsKept()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);

    const QJsonObject origin = createNoteAt(client, space, QStringLiteral("origem"), 0, 0);
    QCOMPARE(origin.value(QStringLiteral("x")).toInt(), 0);
    QCOMPARE(origin.value(QStringLiteral("y")).toInt(), 0);
}

void TstServer::noteWithoutPositionIgnoresOtherBoards()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString spaceA = createSpace(client, harness);
    const QString spaceB = createSpace(client, harness);

    createNoteAt(client, spaceB, QStringLiteral("de outro quadro"), 24, 24);
    const QJsonObject here = createNoteOn(client, spaceA, QStringLiteral("aqui"));
    QCOMPARE(rectOf(here).topLeft(), QPoint(24, 24));
}

void TstServer::activityCreateListAndStart()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});

    const QJsonObject first = createActivityOn(client, terminal, QStringLiteral("  primeira  "), true);
    const QJsonObject second = createActivityOn(client, terminal, QStringLiteral("segunda"));
    QCOMPARE(first.value(QStringLiteral("text")).toString(), QStringLiteral("primeira"));
    QCOMPARE(first.value(QStringLiteral("spaceId")).toString(), space);
    QCOMPARE(first.value(QStringLiteral("author")).toString(), QStringLiteral("user"));
    QVERIFY(first.value(QStringLiteral("current")).toBool());
    QVERIFY(!second.value(QStringLiteral("current")).toBool());

    QJsonArray list = activitiesOf(client, space);
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).toObject().value(QStringLiteral("id")).toString(), first.value(QStringLiteral("id")).toString());
    QCOMPARE(list.at(1).toObject().value(QStringLiteral("id")).toString(), second.value(QStringLiteral("id")).toString());

    const QString secondId = second.value(QStringLiteral("id")).toString();
    const QJsonObject started = resultOf(client.request(QStringLiteral("activity.start"),
                                                        {{QStringLiteral("activityId"), secondId}}));
    QVERIFY(started.value(QStringLiteral("current")).toBool());
    list = activitiesOf(client, space);
    QVERIFY(!list.at(0).toObject().value(QStringLiteral("current")).toBool());
    QVERIFY(list.at(1).toObject().value(QStringLiteral("current")).toBool());
}

void TstServer::activityRejectsBadInput()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});

    QCOMPARE(errorCodeOf(client.request(QStringLiteral("activity.create"),
                                        {{QStringLiteral("terminalId"), terminal}, {QStringLiteral("text"), QStringLiteral("   ")}})),
             QStringLiteral("bad_request"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("activity.create"),
                                        {{QStringLiteral("terminalId"), QStringLiteral("t999")},
                                         {QStringLiteral("text"), QStringLiteral("x")}})),
             QStringLiteral("not_found"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("activity.start"), {{QStringLiteral("activityId"), QStringLiteral("a999")}})),
             QStringLiteral("not_found"));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("activity.list"), {{QStringLiteral("spaceId"), QStringLiteral("s999")}})),
             QStringLiteral("not_found"));
}

void TstServer::activityDoneThenUndoRestoresSameId()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    const QString id = createActivityOn(client, terminal, QStringLiteral("tarefa"), true).value(QStringLiteral("id")).toString();
    const QString token = resultOf(client.request(QStringLiteral("activity.done"), {{QStringLiteral("activityId"), id}}))
                              .value(QStringLiteral("undoToken"))
                              .toString();
    QVERIFY(!token.isEmpty());
    QVERIFY(activitiesOf(client, space).isEmpty());
    QVERIFY(waitUntil([&] { return sawEvent(client, QStringLiteral("activity.removed"), QStringLiteral("activityId"), id); }));

    const QJsonObject restored = resultOf(client.request(QStringLiteral("activity.undo"), {{QStringLiteral("undoToken"), token}}));
    QCOMPARE(restored.value(QStringLiteral("id")).toString(), id);
    QVERIFY(restored.value(QStringLiteral("current")).toBool());
    QCOMPARE(activitiesOf(client, space).size(), 1);
    QVERIFY(waitUntil([&] { return sawEvent(client, QStringLiteral("activity.changed"), QStringLiteral("id"), id); }));
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("activity.undo"), {{QStringLiteral("undoToken"), token}})),
             QStringLiteral("not_found"));
}

void TstServer::activityUndoExpires()
{
    Harness harness;
    harness.state->setUndoWindowMs(100);
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});

    const QString id = createActivityOn(client, terminal, QStringLiteral("vence")).value(QStringLiteral("id")).toString();
    const QString token = resultOf(client.request(QStringLiteral("activity.done"), {{QStringLiteral("activityId"), id}}))
                              .value(QStringLiteral("undoToken"))
                              .toString();
    QTest::qWait(250);
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("activity.undo"), {{QStringLiteral("undoToken"), token}})),
             QStringLiteral("not_found"));
    QVERIFY(activitiesOf(client, space).isEmpty());
}

void TstServer::activityDeleteLeavesNoUndo()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    const QString id = createActivityOn(client, terminal, QStringLiteral("apagar")).value(QStringLiteral("id")).toString();
    QVERIFY(client.request(QStringLiteral("activity.delete"), {{QStringLiteral("activityId"), id}}).contains(QStringLiteral("result")));
    QVERIFY(activitiesOf(client, space).isEmpty());
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("activity.delete"), {{QStringLiteral("activityId"), id}})),
             QStringLiteral("not_found"));
    QVERIFY(waitUntil([&] { return sawEvent(client, QStringLiteral("activity.removed"), QStringLiteral("activityId"), id); }));
}

void TstServer::activityEventsReachOnlyTheirTerminal()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, space, QStringLiteral("a"));
    const Spawned b = spawnAgentTerminal(control, harness, space, QStringLiteral("b"));
    QVERIFY(control.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));
    QVERIFY(agent.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    createActivityOn(control, b.terminalId, QStringLiteral("de b"));
    createActivityOn(control, a.terminalId, QStringLiteral("de a"));
    QVERIFY(waitUntil([&] {
        return sawEvent(agent, QStringLiteral("activity.changed"), QStringLiteral("terminalId"), a.terminalId);
    }));
    QVERIFY(waitUntil([&] {
        return sawEvent(control, QStringLiteral("activity.changed"), QStringLiteral("terminalId"), b.terminalId);
    }));
    QVERIFY(!sawEvent(agent, QStringLiteral("activity.changed"), QStringLiteral("terminalId"), b.terminalId));
}

void TstServer::pullRequestMethodsAndScope()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const QString otherSpace = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, space, QStringLiteral("a"));
    const Spawned b = spawnAgentTerminal(control, harness, space, QStringLiteral("b"));
    spawnAgentTerminal(control, harness, otherSpace, QStringLiteral("c"));
    QVERIFY(control.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));
    QVERIFY(agent.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    const QJsonObject added = resultOf(agent.request(QStringLiteral("pr.add"),
                                                     {{QStringLiteral("spaceId"), space},
                                                      {QStringLiteral("url"), QStringLiteral("acme/demo-app#12")},
                                                      {QStringLiteral("terminalId"), b.terminalId}}));
    const QString prId = added.value(QStringLiteral("id")).toString();
    QVERIFY(!prId.isEmpty());
    QCOMPARE(added.value(QStringLiteral("terminalId")).toString(), a.terminalId);
    QCOMPARE(added.value(QStringLiteral("url")).toString(), QStringLiteral("https://github.com/acme/demo-app/pull/12"));
    QVERIFY(waitUntil([&] { return sawEvent(agent, QStringLiteral("pr.changed"), QStringLiteral("id"), prId); }));

    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("pr.add"), {{QStringLiteral("spaceId"), space},
                                                                 {QStringLiteral("url"), QStringLiteral("acme/demo-app#12")}})),
             QStringLiteral("already_tracked"));
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("pr.add"), {{QStringLiteral("spaceId"), space},
                                                                 {QStringLiteral("url"), QStringLiteral("not a pr")}})),
             QStringLiteral("invalid_pr_ref"));
    QCOMPARE(resultOf(agent.request(QStringLiteral("pr.list"), {{QStringLiteral("spaceId"), space}}))
                 .value(QStringLiteral("prs")).toArray().size(), 1);
    QCOMPARE(resultOf(agent.request(QStringLiteral("pr.list"), {{QStringLiteral("spaceId"), space},
                                                                {QStringLiteral("closed"), true}}))
                 .value(QStringLiteral("prs")).toArray().size(), 0);

    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("pr.add"), {{QStringLiteral("spaceId"), otherSpace},
                                                                  {QStringLiteral("url"), QStringLiteral("acme/demo-app#5")}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("pr.list"), {{QStringLiteral("spaceId"), otherSpace}})),
             QStringLiteral("outside_space"));

    const QJsonObject foreign = resultOf(control.request(QStringLiteral("pr.add"),
                                                         {{QStringLiteral("spaceId"), otherSpace},
                                                          {QStringLiteral("url"), QStringLiteral("acme/demo-app#5")}}));
    const QString foreignId = foreign.value(QStringLiteral("id")).toString();
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("pr.remove"), {{QStringLiteral("prId"), foreignId}})),
             QStringLiteral("outside_space"));
    QVERIFY(!sawEvent(agent, QStringLiteral("pr.changed"), QStringLiteral("id"), foreignId));
    QCOMPARE(resultOf(control.request(QStringLiteral("pr.list"), {{QStringLiteral("spaceId"), space}}))
                 .value(QStringLiteral("prs")).toArray().size(), 1);

    const QJsonObject seen = resultOf(agent.request(QStringLiteral("pr.seen"), {{QStringLiteral("prId"), prId}}));
    QCOMPARE(seen.value(QStringLiteral("newComments")).toInt(), 0);
    QVERIFY(seen.value(QStringLiteral("comments")).toArray().isEmpty());

    QVERIFY(agent.request(QStringLiteral("pr.remove"), {{QStringLiteral("prId"), prId}}).contains(QStringLiteral("result")));
    QVERIFY(waitUntil([&] { return sawEvent(control, QStringLiteral("pr.removed"), QStringLiteral("prId"), prId); }));
    QCOMPARE(errorKeyOf(agent.request(QStringLiteral("pr.seen"), {{QStringLiteral("prId"), prId}})),
             QStringLiteral("pull_request_not_found"));
    QCOMPARE(resultOf(agent.request(QStringLiteral("pr.list"), {{QStringLiteral("spaceId"), space}}))
                 .value(QStringLiteral("prs")).toArray().size(), 0);

    QVERIFY(resultOf(control.request(QStringLiteral("pr.refresh"), {{QStringLiteral("spaceId"), space}})).isEmpty());
    QCOMPARE(errorKeyOf(control.request(QStringLiteral("pr.refresh"), {{QStringLiteral("spaceId"), QStringLiteral("nope")}})),
             QStringLiteral("space_not_found"));
    QVERIFY(waitUntil([&] { return sawEvent(control, QStringLiteral("pr.syncError"), QStringLiteral("spaceId"), space); }));
    QVERIFY(!sawEvent(agent, QStringLiteral("pr.syncError"), QStringLiteral("spaceId"), otherSpace));
    QVERIFY(!sawEvent(agent, QStringLiteral("pr.changed"), QStringLiteral("spaceId"), otherSpace));
}

void TstServer::pullRequestsSurviveTerminalAndDieWithSpace()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, space, QStringLiteral("a"));
    const QString prId = resultOf(control.request(QStringLiteral("pr.add"),
                                                  {{QStringLiteral("spaceId"), space},
                                                   {QStringLiteral("url"), QStringLiteral("acme/demo-app#12")},
                                                   {QStringLiteral("terminalId"), a.terminalId}}))
                             .value(QStringLiteral("id")).toString();
    QVERIFY(!prId.isEmpty());

    QVERIFY(control.request(QStringLiteral("terminal.close"), {{QStringLiteral("terminalId"), a.terminalId}})
                .contains(QStringLiteral("result")));
    {
        server::Store store(harness.dataDir);
        const QList<server::StoredPullRequest> left = store.loadPullRequests(space, false);
        QCOMPARE(left.size(), 1);
        QCOMPARE(left.first().pullRequest.terminalId, QString());
    }

    QVERIFY(control.request(QStringLiteral("space.close"), {{QStringLiteral("spaceId"), space}}).contains(QStringLiteral("result")));
    server::Store store(harness.dataDir);
    QVERIFY(store.loadPullRequests(space, false).isEmpty());
}

void TstServer::identifiedAgentWorksOnlyItsOwnActivities()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const QString otherSpace = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, space, QStringLiteral("a"));
    const Spawned b = spawnAgentTerminal(control, harness, space, QStringLiteral("b"));
    spawnAgentTerminal(control, harness, otherSpace, QStringLiteral("c"));
    const QString activityA = createActivityOn(control, a.terminalId, QStringLiteral("de a")).value(QStringLiteral("id")).toString();
    const QString activityB = createActivityOn(control, b.terminalId, QStringLiteral("de b")).value(QStringLiteral("id")).toString();

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));

    const QString forbidden = QStringLiteral("forbidden");
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("activity.create"),
                                       {{QStringLiteral("terminalId"), b.terminalId}, {QStringLiteral("text"), QStringLiteral("x")}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("activity.list"), {{QStringLiteral("spaceId"), otherSpace}})), forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("activity.start"), {{QStringLiteral("activityId"), activityB}})), forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("activity.done"), {{QStringLiteral("activityId"), activityB}})), forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("activity.delete"), {{QStringLiteral("activityId"), activityB}})), forbidden);

    QJsonArray visible = activitiesOf(agent, space);
    QCOMPARE(visible.size(), 1);
    QCOMPARE(visible.first().toObject().value(QStringLiteral("id")).toString(), activityA);

    QVERIFY(agent.request(QStringLiteral("activity.start"), {{QStringLiteral("activityId"), activityA}}).contains(QStringLiteral("result")));
    const QJsonObject own = createActivityOn(agent, a.terminalId, QStringLiteral("minha"), true);
    QCOMPARE(own.value(QStringLiteral("author")).toString(), a.terminalId);
    visible = activitiesOf(agent, space);
    QCOMPARE(visible.size(), 2);
    QVERIFY(!visible.first().toObject().value(QStringLiteral("current")).toBool());
    QVERIFY(visible.at(1).toObject().value(QStringLiteral("current")).toBool());
}

void TstServer::activitiesSurviveRestart()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    createActivityOn(client, terminal, QStringLiteral("persiste"), true);

    harness.stop();
    harness.start();
    TestClient again(harness.socketPath);
    const QJsonArray list = activitiesOf(again, space);
    QCOMPARE(list.size(), 1);
    QCOMPARE(list.first().toObject().value(QStringLiteral("text")).toString(), QStringLiteral("persiste"));
    QVERIFY(list.first().toObject().value(QStringLiteral("current")).toBool());
}

void TstServer::activitiesDieWithTheirTerminalAndSpace()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString closing = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString staying = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    createActivityOn(client, closing, QStringLiteral("some"));
    createActivityOn(client, staying, QStringLiteral("fica"));

    QVERIFY(client.request(QStringLiteral("terminal.close"), {{QStringLiteral("terminalId"), closing}}).contains(QStringLiteral("result")));
    const QJsonArray afterTerminalClose = activitiesOf(client, space);
    QCOMPARE(afterTerminalClose.size(), 1);
    QCOMPARE(afterTerminalClose.first().toObject().value(QStringLiteral("text")).toString(), QStringLiteral("fica"));

    QVERIFY(client.request(QStringLiteral("space.close"), {{QStringLiteral("spaceId"), space}}).contains(QStringLiteral("result")));
    harness.stop();
    server::Store store(harness.dataDir);
    QVERIFY(store.isOpen());
    QVERIFY(store.loadActivities(space).isEmpty());
}

void TstServer::queueEnqueueAppendsAndIsIdempotent()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString n1 = createNoteOn(client, space, QStringLiteral("um")).value(QStringLiteral("id")).toString();
    const QString n2 = createNoteOn(client, space, QStringLiteral("dois")).value(QStringLiteral("id")).toString();
    const QString n3 = createNoteOn(client, space, QStringLiteral("tres")).value(QStringLiteral("id")).toString();

    QCOMPARE(queueCall(client, QStringLiteral("note.enqueue"), n2).size(), 1);
    QCOMPARE(queueCall(client, QStringLiteral("note.enqueue"), n1).size(), 1);
    QCOMPARE(queueCall(client, QStringLiteral("note.enqueue"), n2).size(), 0);

    const QHash<QString, int> positions = queuePositions(client, space);
    QCOMPARE(positions.value(n2), 1);
    QCOMPARE(positions.value(n1), 2);
    QCOMPARE(positions.value(n3), 0);
}

void TstServer::queueReorderShiftsOthersAndClamps()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString n1 = createNoteOn(client, space, QStringLiteral("um")).value(QStringLiteral("id")).toString();
    const QString n2 = createNoteOn(client, space, QStringLiteral("dois")).value(QStringLiteral("id")).toString();
    const QString n3 = createNoteOn(client, space, QStringLiteral("tres")).value(QStringLiteral("id")).toString();
    const QString outside = createNoteOn(client, space, QStringLiteral("fora")).value(QStringLiteral("id")).toString();
    for (const QString& id : {n1, n2, n3}) {
        queueCall(client, QStringLiteral("note.enqueue"), id);
    }

    QCOMPARE(queueCall(client, QStringLiteral("note.reorder"), n3, {{QStringLiteral("position"), 1}}).size(), 3);
    QHash<QString, int> positions = queuePositions(client, space);
    QCOMPARE(positions.value(n3), 1);
    QCOMPARE(positions.value(n1), 2);
    QCOMPARE(positions.value(n2), 3);

    queueCall(client, QStringLiteral("note.reorder"), n1, {{QStringLiteral("position"), 3}});
    positions = queuePositions(client, space);
    QCOMPARE(positions.value(n3), 1);
    QCOMPARE(positions.value(n2), 2);
    QCOMPARE(positions.value(n1), 3);

    QCOMPARE(queueCall(client, QStringLiteral("note.reorder"), n1, {{QStringLiteral("position"), 99}}).size(), 0);
    queueCall(client, QStringLiteral("note.reorder"), n1, {{QStringLiteral("position"), 0}});
    positions = queuePositions(client, space);
    QCOMPARE(positions.value(n1), 1);
    QCOMPARE(positions.value(n3), 2);
    QCOMPARE(positions.value(n2), 3);

    QCOMPARE(errorCodeOf(client.request(QStringLiteral("note.reorder"),
                                        {{QStringLiteral("noteId"), outside}, {QStringLiteral("position"), 1}})),
             QStringLiteral("bad_request"));
}

void TstServer::queueDequeueCompacts()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString n1 = createNoteOn(client, space, QStringLiteral("um")).value(QStringLiteral("id")).toString();
    const QString n2 = createNoteOn(client, space, QStringLiteral("dois")).value(QStringLiteral("id")).toString();
    const QString n3 = createNoteOn(client, space, QStringLiteral("tres")).value(QStringLiteral("id")).toString();
    for (const QString& id : {n1, n2, n3}) {
        queueCall(client, QStringLiteral("note.enqueue"), id);
    }

    QCOMPARE(queueCall(client, QStringLiteral("note.dequeue"), n1,
                       {{QStringLiteral("x"), 300}, {QStringLiteral("y"), 400}})
                 .size(),
             3);
    const QHash<QString, int> positions = queuePositions(client, space);
    QCOMPARE(positions.value(n1), 0);
    QCOMPARE(positions.value(n2), 1);
    QCOMPARE(positions.value(n3), 2);

    const QJsonArray notes = resultOf(client.request(QStringLiteral("note.list"), {{QStringLiteral("boardId"), space}}))
                                 .value(QStringLiteral("notes"))
                                 .toArray();
    for (const QJsonValue& value : notes) {
        if (value.toObject().value(QStringLiteral("id")).toString() == n1) {
            QCOMPARE(value.toObject().value(QStringLiteral("x")).toInt(), 300);
            QCOMPARE(value.toObject().value(QStringLiteral("y")).toInt(), 400);
        }
    }
}

void TstServer::queueDoneCompactsAndEmitsChanges()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString n1 = createNoteOn(client, space, QStringLiteral("um")).value(QStringLiteral("id")).toString();
    const QString n2 = createNoteOn(client, space, QStringLiteral("dois")).value(QStringLiteral("id")).toString();
    const QString n3 = createNoteOn(client, space, QStringLiteral("tres")).value(QStringLiteral("id")).toString();
    for (const QString& id : {n1, n2, n3}) {
        queueCall(client, QStringLiteral("note.enqueue"), id);
    }
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    QVERIFY(!resultOf(client.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), n1}}))
                 .value(QStringLiteral("undoToken"))
                 .toString()
                 .isEmpty());
    QVERIFY(waitUntil([&] { return sawEvent(client, QStringLiteral("note.changed"), QStringLiteral("id"), n2); }));
    QVERIFY(waitUntil([&] { return sawEvent(client, QStringLiteral("note.changed"), QStringLiteral("id"), n3); }));
    QVERIFY(!sawEvent(client, QStringLiteral("note.changed"), QStringLiteral("id"), n1));

    const QHash<QString, int> positions = queuePositions(client, space);
    QVERIFY(!positions.contains(n1));
    QCOMPARE(positions.value(n2), 1);
    QCOMPARE(positions.value(n3), 2);
}

void TstServer::queueUndoLeavesQueue()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString n1 = createNoteOn(client, space, QStringLiteral("um")).value(QStringLiteral("id")).toString();
    queueCall(client, QStringLiteral("note.enqueue"), n1);

    const QString token = resultOf(client.request(QStringLiteral("note.done"), {{QStringLiteral("noteId"), n1}}))
                              .value(QStringLiteral("undoToken"))
                              .toString();
    const QJsonObject back = resultOf(client.request(QStringLiteral("note.undo"), {{QStringLiteral("undoToken"), token}}));
    QCOMPARE(back.value(QStringLiteral("id")).toString(), n1);
    QCOMPARE(back.value(QStringLiteral("queuePosition")).toInt(), 0);
    QCOMPARE(queuePositions(client, space).value(n1), 0);
}

void TstServer::queueIsRefusedForAgents()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, space, QStringLiteral("a"));
    const QString note = createNoteOn(control, space, QStringLiteral("nota")).value(QStringLiteral("id")).toString();

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.enqueue"), {{QStringLiteral("noteId"), note}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.reorder"),
                                       {{QStringLiteral("noteId"), note}, {QStringLiteral("position"), 1}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("note.dequeue"),
                                       {{QStringLiteral("noteId"), note}, {QStringLiteral("x"), 0}, {QStringLiteral("y"), 0}})),
             QStringLiteral("forbidden"));
    QCOMPARE(queuePositions(control, space).value(note), 0);
}

void TstServer::noteUpdateIgnoresQueuePosition()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString n1 = createNoteOn(client, space, QStringLiteral("um")).value(QStringLiteral("id")).toString();
    queueCall(client, QStringLiteral("note.enqueue"), n1);

    const QJsonObject updated = resultOf(client.request(QStringLiteral("note.update"),
                                                        {{QStringLiteral("noteId"), n1},
                                                         {QStringLiteral("title"), QStringLiteral("novo")},
                                                         {QStringLiteral("queuePosition"), 9}}));
    QCOMPARE(updated.value(QStringLiteral("queuePosition")).toInt(), 1);
    QCOMPARE(queuePositions(client, space).value(n1), 1);
}


namespace {

QString makeRepo(const Harness& harness, const QString& name)
{
    const QString path = harness.workDir + QLatin1Char('/') + name;
    QDir().mkpath(path + QStringLiteral("/.git"));
    return QFileInfo(path).canonicalFilePath();
}

void gitInit(const QString& dir, const QString& branch)
{
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start(QStringLiteral("git"), {QStringLiteral("init"), QStringLiteral("-q")});
    git.waitForFinished();
    git.start(QStringLiteral("git"), {QStringLiteral("checkout"), QStringLiteral("-q"), QStringLiteral("-b"), branch});
    git.waitForFinished();
    git.start(QStringLiteral("git"), {QStringLiteral("-c"), QStringLiteral("user.name=test"), QStringLiteral("-c"),
                                      QStringLiteral("user.email=test@example.invalid"), QStringLiteral("commit"),
                                      QStringLiteral("-q"), QStringLiteral("--allow-empty"), QStringLiteral("-m"),
                                      QStringLiteral("init")});
    git.waitForFinished();
}

QJsonArray worktreesOf(const QJsonObject& response)
{
    return resultOf(response).value(QStringLiteral("worktrees")).toArray();
}

QJsonObject setWorktreeOn(TestClient& client, const QString& terminalId, const QString& path,
                          const QString& base = {})
{
    return client.request(QStringLiteral("worktree.set"),
                          {{QStringLiteral("terminalId"), terminalId},
                           {QStringLiteral("path"), path},
                           {QStringLiteral("base"), base}});
}

QJsonArray listWorktreesOf(TestClient& client, const QString& spaceId)
{
    return worktreesOf(client.request(QStringLiteral("worktree.list"), {{QStringLiteral("spaceId"), spaceId}}));
}

}

void TstServer::worktreeSetValidatesPath()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString repo = makeRepo(harness, QStringLiteral("repo-a"));
    const QString plain = harness.workDir + QStringLiteral("/pasta-sem-git");
    QDir().mkpath(plain);
    const QString bad = QStringLiteral("bad_request");

    QCOMPARE(errorCodeOf(setWorktreeOn(client, terminal, QStringLiteral("relativo/repo-a"))), bad);
    QCOMPARE(errorCodeOf(setWorktreeOn(client, terminal, harness.workDir + QStringLiteral("/nao-existe"))), bad);
    QCOMPARE(errorCodeOf(setWorktreeOn(client, terminal, plain)), bad);
    QVERIFY(listWorktreesOf(client, space).isEmpty());

    const QJsonObject accepted = setWorktreeOn(client, terminal, repo);
    QVERIFY(errorCodeOf(accepted).isEmpty());
    const QJsonArray worktrees = worktreesOf(accepted);
    QCOMPARE(worktrees.size(), 1);
    QCOMPARE(worktrees.first().toObject().value(QStringLiteral("path")).toString(), repo);
    QCOMPARE(worktrees.first().toObject().value(QStringLiteral("spaceId")).toString(), space);
}

void TstServer::worktreeSetRepeatUpdatesBase()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString repo = makeRepo(harness, QStringLiteral("repo-a"));

    const QJsonObject first = worktreesOf(setWorktreeOn(client, terminal, repo, QStringLiteral("main"))).first().toObject();
    const QJsonArray again = worktreesOf(setWorktreeOn(client, terminal, repo, QStringLiteral("develop")));
    QCOMPARE(again.size(), 1);
    const QJsonObject updated = again.first().toObject();
    QCOMPARE(updated.value(QStringLiteral("base")).toString(), QStringLiteral("develop"));
    QCOMPARE(updated.value(QStringLiteral("createdAt")).toString(), first.value(QStringLiteral("createdAt")).toString());
}

void TstServer::worktreeTwoOnSameTerminal()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString repoA = makeRepo(harness, QStringLiteral("repo-a"));
    const QString repoB = makeRepo(harness, QStringLiteral("repo-b"));

    setWorktreeOn(client, terminal, repoA);
    const QJsonArray both = worktreesOf(setWorktreeOn(client, terminal, repoB));
    QCOMPARE(both.size(), 2);
    QCOMPARE(listWorktreesOf(client, space).size(), 2);
}

void TstServer::worktreeClearRemovesOne()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString repoA = makeRepo(harness, QStringLiteral("repo-a"));
    const QString repoB = makeRepo(harness, QStringLiteral("repo-b"));
    setWorktreeOn(client, terminal, repoA);
    setWorktreeOn(client, terminal, repoB);

    const QJsonArray left = worktreesOf(client.request(QStringLiteral("worktree.clear"),
                                                       {{QStringLiteral("terminalId"), terminal},
                                                        {QStringLiteral("path"), repoA}}));
    QCOMPARE(left.size(), 1);
    QCOMPARE(left.first().toObject().value(QStringLiteral("path")).toString(), repoB);
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("worktree.clear"),
                                        {{QStringLiteral("terminalId"), terminal},
                                         {QStringLiteral("path"), repoA}})),
             QStringLiteral("not_found"));
}

void TstServer::worktreeListsOnlyItsSpace()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString spaceA = createSpace(client, harness);
    const QString spaceB = createSpace(client, harness);
    const QString ta = createTerminal(client, spaceA, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString tb = createTerminal(client, spaceB, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    setWorktreeOn(client, ta, makeRepo(harness, QStringLiteral("repo-a")));
    setWorktreeOn(client, tb, makeRepo(harness, QStringLiteral("repo-b")));

    const QJsonArray onlyA = listWorktreesOf(client, spaceA);
    QCOMPARE(onlyA.size(), 1);
    QCOMPARE(onlyA.first().toObject().value(QStringLiteral("terminalId")).toString(), ta);
    QCOMPARE(listWorktreesOf(client, spaceB).first().toObject().value(QStringLiteral("terminalId")).toString(), tb);
    QCOMPARE(errorCodeOf(client.request(QStringLiteral("worktree.list"),
                                        {{QStringLiteral("spaceId"), QStringLiteral("s999")}})),
             QStringLiteral("not_found"));
}

void TstServer::worktreeChangedReachesSpace()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceA = createSpace(control, harness);
    const QString spaceB = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("a"));
    const Spawned b = spawnAgentTerminal(control, harness, spaceB, QStringLiteral("b"));
    QVERIFY(control.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    TestClient agentA(harness.socketPath);
    QVERIFY(identify(agentA, a.token).contains(QStringLiteral("result")));
    QVERIFY(agentA.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
    TestClient agentB(harness.socketPath);
    QVERIFY(identify(agentB, b.token).contains(QStringLiteral("result")));
    QVERIFY(agentB.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));

    setWorktreeOn(agentA, a.terminalId, makeRepo(harness, QStringLiteral("repo-a")));
    QVERIFY(waitUntil([&] { return sawEvent(control, QStringLiteral("worktree.changed"), QStringLiteral("spaceId"), spaceA); }));
    QVERIFY(waitUntil([&] { return sawEvent(agentA, QStringLiteral("worktree.changed"), QStringLiteral("spaceId"), spaceA); }));
    QVERIFY(!sawEvent(agentB, QStringLiteral("worktree.changed"), QStringLiteral("spaceId"), spaceA));
}

void TstServer::worktreeScopeRefusesOtherTerminal()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceA = createSpace(control, harness);
    const QString spaceB = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("a"));
    const QString otherA = createTerminal(control, spaceA, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString otherB = createTerminal(control, spaceB, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString repo = makeRepo(harness, QStringLiteral("repo-a"));

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));
    const QString forbidden = QStringLiteral("forbidden");
    QCOMPARE(errorCodeOf(setWorktreeOn(agent, otherA, repo)), forbidden);
    QCOMPARE(errorCodeOf(setWorktreeOn(agent, otherB, repo)), forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("worktree.clear"),
                                       {{QStringLiteral("terminalId"), otherA}, {QStringLiteral("path"), repo}})),
             forbidden);
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("worktree.list"), {{QStringLiteral("spaceId"), spaceB}})), forbidden);
    QVERIFY(errorCodeOf(setWorktreeOn(agent, a.terminalId, repo)).isEmpty());
    QCOMPARE(listWorktreesOf(agent, spaceA).size(), 1);
}

void TstServer::worktreesDieWithTerminalAndSpace()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString closing = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString staying = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    setWorktreeOn(client, closing, makeRepo(harness, QStringLiteral("repo-a")));
    const QString keptRepo = makeRepo(harness, QStringLiteral("repo-b"));
    setWorktreeOn(client, staying, keptRepo);

    QVERIFY(client.request(QStringLiteral("terminal.close"), {{QStringLiteral("terminalId"), closing}}).contains(QStringLiteral("result")));
    const QJsonArray afterClose = listWorktreesOf(client, space);
    QCOMPARE(afterClose.size(), 1);
    QCOMPARE(afterClose.first().toObject().value(QStringLiteral("path")).toString(), keptRepo);

    QVERIFY(client.request(QStringLiteral("space.close"), {{QStringLiteral("spaceId"), space}}).contains(QStringLiteral("result")));
    harness.stop();
    server::Store store(harness.dataDir);
    QVERIFY(store.isOpen());
    QVERIFY(store.loadAgentWorktreesOfSpace(space).isEmpty());
    QVERIFY(store.loadAgentWorktrees(staying).isEmpty());
}

void TstServer::worktreesSurviveRestart()
{
    Harness harness;
    TestClient client(harness.socketPath);
    const QString space = createSpace(client, harness);
    const QString terminal = createTerminal(client, space, {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    const QString repo = makeRepo(harness, QStringLiteral("repo-a"));
    setWorktreeOn(client, terminal, repo, QStringLiteral("main"));

    harness.stop();
    harness.start();
    TestClient again(harness.socketPath);
    const QJsonArray list = listWorktreesOf(again, space);
    QCOMPARE(list.size(), 1);
    QCOMPARE(list.first().toObject().value(QStringLiteral("path")).toString(), repo);
    QCOMPARE(list.first().toObject().value(QStringLiteral("base")).toString(), QStringLiteral("main"));
}

QJsonObject terminalInSnapshot(TestClient& client, const QString& terminalId)
{
    for (const QJsonValue& value : resultOf(client.request(QStringLiteral("state.snapshot")))
                                       .value(QStringLiteral("terminals"))
                                       .toArray()) {
        if (value.toObject().value(QStringLiteral("id")).toString() == terminalId) {
            return value.toObject();
        }
    }
    return {};
}

QStringList fakeClaudeCommand(const Harness& harness)
{
    const QString fakeAgent = harness.workDir + QStringLiteral("/claude");
    QFile::remove(fakeAgent);
    QFile::copy(QStringLiteral("/bin/sleep"), fakeAgent);
    QFile::setPermissions(fakeAgent, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return {fakeAgent, QStringLiteral("30")};
}

class ScopedEnvironment {
public:
    ScopedEnvironment(const QByteArray& name, const QString& value)
        : m_name(name), m_wasSet(qEnvironmentVariableIsSet(name)), m_previous(qgetenv(name))
    {
        qputenv(name, value.toLocal8Bit());
    }

    ~ScopedEnvironment()
    {
        if (m_wasSet) {
            qputenv(m_name, m_previous);
        } else {
            qunsetenv(m_name);
        }
    }

    ScopedEnvironment(const ScopedEnvironment&) = delete;
    ScopedEnvironment& operator=(const ScopedEnvironment&) = delete;

private:
    QByteArray m_name;
    bool m_wasSet;
    QByteArray m_previous;
};

bool isManagerInSnapshot(TestClient& client, const QString& terminalId)
{
    const QJsonArray terminals = resultOf(client.request(QStringLiteral("state.snapshot")))
                                     .value(QStringLiteral("terminals"))
                                     .toArray();
    for (const QJsonValue& value : terminals) {
        if (value.toObject().value(QStringLiteral("id")).toString() == terminalId) {
            return value.toObject().value(QStringLiteral("manager")).toBool();
        }
    }
    return false;
}

void TstServer::onlyWindowMarksManagerAndOnePerSpace()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, spaceId, QStringLiteral("ma"));
    const Spawned b = spawnAgentTerminal(control, harness, spaceId, QStringLiteral("mb"));

    TestClient agent(harness.socketPath);
    QVERIFY(identify(agent, a.token).contains(QStringLiteral("result")));
    QCOMPARE(errorCodeOf(agent.request(QStringLiteral("terminal.setManager"),
                                       {{QStringLiteral("terminalId"), a.terminalId},
                                        {QStringLiteral("manager"), true}})),
             QStringLiteral("forbidden"));

    QVERIFY(resultOf(control.request(QStringLiteral("terminal.setManager"),
                                     {{QStringLiteral("terminalId"), a.terminalId},
                                      {QStringLiteral("manager"), true}}))
                .value(QStringLiteral("manager"))
                .toBool());
    QVERIFY(isManagerInSnapshot(control, a.terminalId));

    QVERIFY(resultOf(control.request(QStringLiteral("terminal.setManager"),
                                     {{QStringLiteral("terminalId"), b.terminalId},
                                      {QStringLiteral("manager"), true}}))
                .value(QStringLiteral("manager"))
                .toBool());
    QVERIFY(!isManagerInSnapshot(control, a.terminalId));
    QVERIFY(isManagerInSnapshot(control, b.terminalId));

    harness.stop();
    harness.start();
    QVERIFY(harness.started);
    TestClient reopened(harness.socketPath);
    QVERIFY(!isManagerInSnapshot(reopened, a.terminalId));
    QVERIFY(isManagerInSnapshot(reopened, b.terminalId));
}

void TstServer::managerActsOnlyInItsSpaceAndOnItsWorkers()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceA = createSpace(control, harness);
    const QString spaceB = createSpace(control, harness);
    const Spawned manager = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("mgr"));
    const Spawned worker = spawnAgentTerminal(control, harness, spaceA, QStringLiteral("wrk"));
    const Spawned other = spawnAgentTerminal(control, harness, spaceB, QStringLiteral("oth"));
    QVERIFY(resultOf(control.request(QStringLiteral("terminal.setManager"),
                                     {{QStringLiteral("terminalId"), manager.terminalId},
                                      {QStringLiteral("manager"), true}}))
                .value(QStringLiteral("manager"))
                .toBool());

    TestClient asManager(harness.socketPath);
    QVERIFY(identify(asManager, manager.token).contains(QStringLiteral("result")));
    const QJsonObject created = asManager.request(QStringLiteral("terminal.create"),
                                                  {{QStringLiteral("spaceId"), spaceA},
                                                   {QStringLiteral("name"), QStringLiteral("novo")},
                                                   {QStringLiteral("command"), QJsonArray {QStringLiteral("/bin/sh"),
                                                                                           QStringLiteral("-c"),
                                                                                           QStringLiteral("sleep 5")}}});
    QVERIFY(created.contains(QStringLiteral("result")));
    QCOMPARE(resultOf(created).value(QStringLiteral("spaceId")).toString(), spaceA);
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("terminal.create"),
                                           {{QStringLiteral("spaceId"), spaceB},
                                            {QStringLiteral("name"), QStringLiteral("fora")}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("agent.start"),
                                           {{QStringLiteral("terminalId"), other.terminalId}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("agent.stop"),
                                           {{QStringLiteral("terminalId"), other.terminalId}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("agent.clear"),
                                           {{QStringLiteral("terminalId"), manager.terminalId}})),
             QStringLiteral("forbidden"));

    TestClient asWorker(harness.socketPath);
    QVERIFY(identify(asWorker, worker.token).contains(QStringLiteral("result")));
    QCOMPARE(errorCodeOf(asWorker.request(QStringLiteral("terminal.create"),
                                          {{QStringLiteral("spaceId"), spaceA},
                                           {QStringLiteral("name"), QStringLiteral("nao")}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(asWorker.request(QStringLiteral("agent.stop"),
                                          {{QStringLiteral("terminalId"), worker.terminalId}})),
             QStringLiteral("forbidden"));
    QCOMPARE(errorCodeOf(asWorker.request(QStringLiteral("agent.start"),
                                          {{QStringLiteral("terminalId"), worker.terminalId}})),
             QStringLiteral("forbidden"));
}

void TstServer::agentStopAndClearRespectWorkingAndBlocked()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const Spawned manager = spawnAgentTerminal(control, harness, spaceId, QStringLiteral("stp"));
    const QString plainId = createTerminal(control, spaceId, {});
    const QString workerId = createTerminal(control, spaceId, fakeClaudeCommand(harness));
    QVERIFY(waitUntil([&] { return terminalInSnapshot(control, workerId).value(QStringLiteral("agent")).toString() == QStringLiteral("claude"); }));
    QVERIFY(control.request(QStringLiteral("terminal.setManager"),
                            {{QStringLiteral("terminalId"), manager.terminalId},
                             {QStringLiteral("manager"), true}})
                .contains(QStringLiteral("result")));

    TestClient asManager(harness.socketPath);
    QVERIFY(identify(asManager, manager.token).contains(QStringLiteral("result")));
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("agent.stop"),
                                           {{QStringLiteral("terminalId"), plainId}})),
             QStringLiteral("bad_request"));

    QVERIFY(control.request(QStringLiteral("agent.report"),
                            {{QStringLiteral("terminalId"), workerId},
                             {QStringLiteral("status"), QStringLiteral("working")}})
                .contains(QStringLiteral("result")));
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("agent.stop"),
                                           {{QStringLiteral("terminalId"), workerId}})),
             QStringLiteral("agent_busy"));
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("agent.clear"),
                                           {{QStringLiteral("terminalId"), workerId}})),
             QStringLiteral("agent_busy"));

    QVERIFY(control.request(QStringLiteral("agent.report"),
                            {{QStringLiteral("terminalId"), workerId},
                             {QStringLiteral("status"), QStringLiteral("blocked")}})
                .contains(QStringLiteral("result")));
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("agent.stop"),
                                           {{QStringLiteral("terminalId"), workerId}})),
             QStringLiteral("agent_blocked"));
    QCOMPARE(errorCodeOf(asManager.request(QStringLiteral("agent.clear"),
                                           {{QStringLiteral("terminalId"), workerId}})),
             QStringLiteral("agent_blocked"));

    QVERIFY(control.request(QStringLiteral("agent.report"),
                            {{QStringLiteral("terminalId"), workerId},
                             {QStringLiteral("status"), QStringLiteral("idle")}})
                .contains(QStringLiteral("result")));
    QVERIFY(asManager.request(QStringLiteral("agent.clear"),
                              {{QStringLiteral("terminalId"), workerId}})
                .contains(QStringLiteral("result")));
    QVERIFY(asManager.request(QStringLiteral("agent.stop"),
                              {{QStringLiteral("terminalId"), workerId}})
                .contains(QStringLiteral("result")));
}

void TstServer::agentStartTypesCommandOnLiveTerminal()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const QString marker = harness.workDir + QStringLiteral("/start-runs");
    const QString terminalId = createTerminal(control, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                               QStringLiteral("echo run >> \"$0\""), marker});
    QVERIFY(waitUntil([&] { return readTokenFile(marker) == QStringLiteral("run\n"); }));

    QVERIFY(waitUntil([&] {
        return control.request(QStringLiteral("agent.start"), {{QStringLiteral("terminalId"), terminalId}})
            .contains(QStringLiteral("result"));
    }));
    QVERIFY(waitUntil([&] { return readTokenFile(marker) == QStringLiteral("run\nrun\n"); }));

    const QString plainId = createTerminal(control, spaceId, {});
    QCOMPARE(errorCodeOf(control.request(QStringLiteral("agent.start"),
                                         {{QStringLiteral("terminalId"), plainId}})),
             QStringLiteral("bad_request"));
}

void TstServer::agentRefusesWhenOtherProgramIsInFront()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const QString terminalId = createTerminal(control, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                               QStringLiteral("echo ready; exec cat")});
    QVERIFY(waitUntil([&] { return readText(control, terminalId).contains(QStringLiteral("ready")); }));
    QTest::qWait(200);

    const QString busy = QStringLiteral("another program is running in this terminal");
    const QJsonObject started = control.request(QStringLiteral("agent.start"), {{QStringLiteral("terminalId"), terminalId}});
    QCOMPARE(errorCodeOf(started), QStringLiteral("bad_request"));
    QCOMPARE(started.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString(), busy);
    const QJsonObject stopped = control.request(QStringLiteral("agent.stop"), {{QStringLiteral("terminalId"), terminalId}});
    QCOMPARE(stopped.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString(), busy);
    const QJsonObject cleared = control.request(QStringLiteral("agent.clear"), {{QStringLiteral("terminalId"), terminalId}});
    QCOMPARE(cleared.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString(), busy);
}

void TstServer::agentStartOnShellSavesKnownCommand()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    fakeClaudeCommand(harness);
    const ScopedEnvironment home(QByteArrayLiteral("HOME"), harness.workDir);
    const ScopedEnvironment path(QByteArrayLiteral("PATH"), harness.workDir + QLatin1Char(':') + qEnvironmentVariable("PATH"));
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const QString terminalId = createTerminal(control, spaceId, {});
    QVERIFY(waitUntil([&] { return !readText(control, terminalId).isEmpty(); }));
    QTest::qWait(200);

    const QJsonObject started = resultOf(control.request(QStringLiteral("agent.start"),
                                                         {{QStringLiteral("terminalId"), terminalId},
                                                          {QStringLiteral("command"), QStringLiteral("claude --model haiku")}}));
    QCOMPARE(started.value(QStringLiteral("agentCommand")).toString(), QStringLiteral("claude --model haiku"));
    QVERIFY(waitUntil([&] { return readText(control, terminalId).contains(QStringLiteral("claude --model haiku")); }));
}

void TstServer::agentStartRefusesUnsafeOrUnknownCommand()
{
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const QString terminalId = createTerminal(control, spaceId, {});

    const QStringList refused {QStringLiteral("rm -rf x"), QStringLiteral("claude; ls"), QStringLiteral("   "),
                               QStringLiteral("claude --append-system-prompt \"be brief\"")};
    for (const QString& command : refused) {
        const QJsonObject response = control.request(QStringLiteral("agent.start"),
                                                     {{QStringLiteral("terminalId"), terminalId},
                                                      {QStringLiteral("command"), command}});
        QCOMPARE(errorCodeOf(response), QStringLiteral("bad_request"));
    }
    const QJsonObject plain = control.request(QStringLiteral("agent.start"), {{QStringLiteral("terminalId"), terminalId}});
    QCOMPARE(errorCodeOf(plain), QStringLiteral("bad_request"));
}

void TstServer::agentCommandBypassFlagsDependOnClient()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const Spawned manager = spawnAgentTerminal(control, harness, spaceId, QStringLiteral("byp"));
    const QString plainId = createTerminal(control, spaceId, {});
    QVERIFY(waitUntil([&] { return !readText(control, plainId).isEmpty(); }));
    QVERIFY(control.request(QStringLiteral("terminal.setManager"),
                            {{QStringLiteral("terminalId"), manager.terminalId},
                             {QStringLiteral("manager"), true}})
                .contains(QStringLiteral("result")));

    const QString bypassKey = QStringLiteral("command_bypass_flag");
    TestClient asManager(harness.socketPath);
    QVERIFY(identify(asManager, manager.token).contains(QStringLiteral("result")));
    const QStringList refused {QStringLiteral("claude --dangerously-skip-permissions"),
                               QStringLiteral("claude --permission-mode bypassPermissions"),
                               QStringLiteral("claude --permission-mode=bypassPermissions")};
    for (const QString& command : refused) {
        const QJsonObject started = asManager.request(QStringLiteral("agent.start"),
                                                      {{QStringLiteral("terminalId"), plainId},
                                                       {QStringLiteral("command"), command}});
        QCOMPARE(errorCodeOf(started), QStringLiteral("forbidden"));
        QCOMPARE(errorKeyOf(started), bypassKey);
    }
    const QJsonObject created = asManager.request(QStringLiteral("terminal.create"),
                                                  {{QStringLiteral("spaceId"), spaceId},
                                                   {QStringLiteral("name"), QStringLiteral("byp-novo")},
                                                   {QStringLiteral("command"), QJsonArray {QStringLiteral("claude"),
                                                                                           QStringLiteral("--dangerously-skip-permissions")}}});
    QCOMPARE(errorKeyOf(created), bypassKey);
    const QList<QJsonArray> wrapped {
        {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("claude --dangerously-skip-permissions")},
        {QStringLiteral("bash"), QStringLiteral("-c"), QStringLiteral("codex '--yolo'")},
        {QStringLiteral("sh"), QStringLiteral("-c"), QStringLiteral("claude\t--permission-mode \"bypassPermissions\"")},
    };
    for (const QJsonArray& command : wrapped) {
        const QJsonObject refusedCreate = asManager.request(QStringLiteral("terminal.create"),
                                                            {{QStringLiteral("spaceId"), spaceId},
                                                             {QStringLiteral("name"), QStringLiteral("byp-embrulhado")},
                                                             {QStringLiteral("command"), command}});
        QCOMPARE(errorKeyOf(refusedCreate), bypassKey);
    }
    QVERIFY(asManager.request(QStringLiteral("agent.start"),
                              {{QStringLiteral("terminalId"), plainId},
                               {QStringLiteral("command"), QStringLiteral("claude --model haiku")}})
                .contains(QStringLiteral("result")));

    const QString windowPlainId = createTerminal(control, spaceId, {});
    QVERIFY(waitUntil([&] { return !readText(control, windowPlainId).isEmpty(); }));
    QTest::qWait(200);
    QVERIFY(control.request(QStringLiteral("agent.start"),
                            {{QStringLiteral("terminalId"), windowPlainId},
                             {QStringLiteral("command"), QStringLiteral("claude --dangerously-skip-permissions")}})
                .contains(QStringLiteral("result")));
    QVERIFY(control.request(QStringLiteral("terminal.create"),
                            {{QStringLiteral("spaceId"), spaceId},
                             {QStringLiteral("name"), QStringLiteral("janela")},
                             {QStringLiteral("command"), QJsonArray {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                                                     QStringLiteral("sleep 30"),
                                                                     QStringLiteral("--dangerously-skip-permissions")}}})
                .contains(QStringLiteral("result")));

    const QString savedId = createTerminal(control, spaceId,
                                           {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("exit 0"),
                                            QStringLiteral("--dangerously-skip-permissions")});
    QVERIFY(waitUntil([&] { return !readText(control, savedId).isEmpty(); }));
    QTest::qWait(300);
    QVERIFY(asManager.request(QStringLiteral("agent.start"),
                              {{QStringLiteral("terminalId"), savedId}})
                .contains(QStringLiteral("result")));
}

void TstServer::agentForgetsSavedCommandAndBecomesShell()
{
    Harness harness;
    TestClient control(harness.socketPath);
    const QString spaceId = createSpace(control, harness);
    const QString terminalId = createTerminal(control, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});

    const QJsonObject forgotten = resultOf(control.request(QStringLiteral("agent.forgetCommand"),
                                                           {{QStringLiteral("terminalId"), terminalId}}));
    QVERIFY(forgotten.value(QStringLiteral("agentCommand")).isNull());
    const QJsonObject started = control.request(QStringLiteral("agent.start"), {{QStringLiteral("terminalId"), terminalId}});
    QCOMPARE(started.value(QStringLiteral("error")).toObject().value(QStringLiteral("key")).toString(),
             QStringLiteral("terminal_without_agent_command"));
    QCOMPARE(started.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString(),
             QStringLiteral("terminal has no agent command"));
}

void TstServer::agentStartWithCommandDoesNotResume()
{
#if !defined(Q_OS_LINUX)
    QSKIP("process name lookup through /proc is Linux only");
#endif
    Harness harness;
    const QString fakeAgent = harness.workDir + QStringLiteral("/claude");
    {
        QFile script(fakeAgent);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\necho \"args: $*\"\nsleep 30\n");
    }
    QVERIFY(QFile::setPermissions(fakeAgent, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const ScopedEnvironment path(QByteArrayLiteral("PATH"), harness.workDir + QLatin1Char(':') + qEnvironmentVariable("PATH"));
    QString terminalId;
    {
        TestClient control(harness.socketPath);
        const QString spaceId = createSpace(control, harness);
        terminalId = createTerminal(control, spaceId,
                                    {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
        QVERIFY(control.request(QStringLiteral("agent.report"),
                                {{QStringLiteral("terminalId"), terminalId},
                                 {QStringLiteral("status"), QStringLiteral("idle")},
                                 {QStringLiteral("agentSession"), QStringLiteral("sessao-208")}})
                    .contains(QStringLiteral("result")));
    }
    harness.stop();
    harness.start();
    QVERIFY(harness.started);

    TestClient control(harness.socketPath);
    const QJsonObject started = resultOf(control.request(QStringLiteral("agent.start"),
                                                         {{QStringLiteral("terminalId"), terminalId},
                                                          {QStringLiteral("command"), QStringLiteral("claude --model haiku")}}));
    QVERIFY(started.value(QStringLiteral("alive")).toBool());
    QVERIFY(waitUntil([&] { return readText(control, terminalId).contains(QStringLiteral("args: --model haiku")); }));
    QVERIFY(!readText(control, terminalId).contains(QStringLiteral("--resume")));
}

void TstServer::agentStartResumesStoppedTerminalAfterRestart()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    Harness harness;
    QString terminalId;
    {
        TestClient control(harness.socketPath);
        const QString spaceId = createSpace(control, harness);
        terminalId = createTerminal(control, spaceId,
                                    {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
        QVERIFY(control.request(QStringLiteral("agent.report"),
                                {{QStringLiteral("terminalId"), terminalId},
                                 {QStringLiteral("status"), QStringLiteral("idle")},
                                 {QStringLiteral("agentSession"), QStringLiteral("sessao-181")}})
                    .contains(QStringLiteral("result")));
    }
    harness.stop();
    harness.start();
    QVERIFY(harness.started);

    TestClient control(harness.socketPath);
    const QJsonObject started = resultOf(control.request(QStringLiteral("agent.start"),
                                                         {{QStringLiteral("terminalId"), terminalId}}));
    QVERIFY(started.value(QStringLiteral("alive")).toBool());
    QVERIFY(waitUntil([&] { return readText(control, terminalId).contains(QStringLiteral("--resume sessao-181")); }));
}

namespace {

int terminalUpdatesFor(const TestClient& client, const QString& terminalId)
{
    int count = 0;
    for (const QJsonObject& event : client.events()) {
        if (event.value(QStringLiteral("event")).toString() == QLatin1String("terminal.updated")
            && event.value(QStringLiteral("data")).toObject().value(QStringLiteral("id")).toString() == terminalId) {
            ++count;
        }
    }
    return count;
}

QString lastTitleFor(const TestClient& client, const QString& terminalId)
{
    QString title;
    for (const QJsonObject& event : client.events()) {
        const QJsonObject data = event.value(QStringLiteral("data")).toObject();
        if (event.value(QStringLiteral("event")).toString() == QLatin1String("terminal.updated")
            && data.value(QStringLiteral("id")).toString() == terminalId) {
            title = data.value(QStringLiteral("title")).toString();
        }
    }
    return title;
}

}

void TstServer::titleBurstIsThrottledWithTrailingEdge()
{
    Harness harness;
    TestClient client(harness.socketPath);
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
    const QString spaceId = createSpace(client, harness);
    const QString terminalId = createTerminal(client, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    server::TerminalSession* session = harness.state->liveSession(terminalId);
    QVERIFY(session);
    QTest::qWait(1200);
    const int before = terminalUpdatesFor(client, terminalId);

    for (int i = 0; i < 20; ++i) {
        emit session->titleChanged(QStringLiteral("t%1").arg(i));
        QTest::qWait(10);
    }
    QTest::qWait(1500);

    const int burst = terminalUpdatesFor(client, terminalId) - before;
    QVERIFY(burst >= 1 && burst <= 2);
    QCOMPARE(lastTitleFor(client, terminalId), QStringLiteral("t19"));
}

void TstServer::statusIsNotThrottledDuringTitleBurst()
{
    Harness harness;
    TestClient client(harness.socketPath);
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
    const QString spaceId = createSpace(client, harness);
    const QString terminalId = createTerminal(client, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    server::TerminalSession* session = harness.state->liveSession(terminalId);
    QVERIFY(session);
    QTest::qWait(1200);

    for (int i = 0; i < 5; ++i) {
        emit session->titleChanged(QStringLiteral("rajada %1").arg(i));
    }
    emit session->statusChanged(QStringLiteral("claude"), protocol::Status::Working, QString());
    QVERIFY(waitUntil([&] {
        return sawEvent(client, QStringLiteral("terminal.status_changed"), QStringLiteral("terminalId"), terminalId);
    }, 300));
}

void TstServer::unchangedTitleEmitsNothing()
{
    Harness harness;
    TestClient client(harness.socketPath);
    QVERIFY(client.request(QStringLiteral("events.subscribe")).contains(QStringLiteral("result")));
    const QString spaceId = createSpace(client, harness);
    const QString terminalId = createTerminal(client, spaceId,
                                              {QStringLiteral("/bin/sh"), QStringLiteral("-c"), QStringLiteral("sleep 5")});
    server::TerminalSession* session = harness.state->liveSession(terminalId);
    QVERIFY(session);
    QTest::qWait(1200);

    emit session->titleChanged(QStringLiteral("fixo"));
    QTest::qWait(1200);
    const int before = terminalUpdatesFor(client, terminalId);
    emit session->titleChanged(QStringLiteral("fixo"));
    QTest::qWait(1500);
    QCOMPARE(terminalUpdatesFor(client, terminalId), before);
}

void TstServer::discoverPullRequestsReturnsCandidatesWithoutRegistering()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    QTemporaryDir ghDir;
    QVERIFY(ghDir.isValid());
    const QString gh = ghDir.path() + QStringLiteral("/gh");
    {
        QFile file(gh);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(R"sh(#!/bin/sh
if [ "$1" = repo ]; then
  echo '{"defaultBranchRef":{"name":"main"}}'
  exit 0
fi
if [ "$1" = pr ] && [ "$3" = --head ]; then
  printf '[{"number":12,"url":"https://github.com/acme/demo-app/pull/12","title":"Add export","headRefName":"%s"}]\n' "$4"
  exit 0
fi
exit 1
)sh");
        file.close();
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
    qputenv("BELKA_GH_PROGRAM", gh.toUtf8());

    Harness harness;
    TestClient control(harness.socketPath);
    const QString space = createSpace(control, harness);
    const Spawned a = spawnAgentTerminal(control, harness, space, QStringLiteral("a"));
    const QString feature = harness.workDir + QStringLiteral("/feature");
    const QString develop = harness.workDir + QStringLiteral("/develop");
    QDir().mkpath(feature);
    QDir().mkpath(develop);
    gitInit(feature, QStringLiteral("feat/demo"));
    gitInit(develop, QStringLiteral("develop"));
    QVERIFY(setWorktreeOn(control, a.terminalId, feature).contains(QStringLiteral("result")));

    const QJsonArray found = resultOf(control.request(QStringLiteral("pr.discover"), {{QStringLiteral("spaceId"), space}}))
                                 .value(QStringLiteral("candidates")).toArray();
    QCOMPARE(found.size(), 1);
    const QJsonObject candidate = found.first().toObject();
    QCOMPARE(candidate.value(QStringLiteral("terminalId")).toString(), a.terminalId);
    QCOMPARE(candidate.value(QStringLiteral("repo")).toString(), QStringLiteral("acme/demo-app"));
    QCOMPARE(candidate.value(QStringLiteral("number")).toInt(), 12);
    QCOMPARE(candidate.value(QStringLiteral("headRef")).toString(), QStringLiteral("feat/demo"));
    QCOMPARE(resultOf(control.request(QStringLiteral("pr.list"), {{QStringLiteral("spaceId"), space}}))
                 .value(QStringLiteral("prs")).toArray().size(), 0);

    const QString prId = resultOf(control.request(QStringLiteral("pr.add"),
                                                  {{QStringLiteral("spaceId"), space},
                                                   {QStringLiteral("url"), QStringLiteral("acme/demo-app#12")},
                                                   {QStringLiteral("terminalId"), a.terminalId}}))
                             .value(QStringLiteral("id")).toString();
    QVERIFY(!prId.isEmpty());
    QCOMPARE(resultOf(control.request(QStringLiteral("pr.discover"), {{QStringLiteral("spaceId"), space}}))
                 .value(QStringLiteral("candidates")).toArray().size(), 0);

    qputenv("BELKA_GH_PROGRAM", "/nonexistent/belka-test-gh");
}

QTEST_GUILESS_MAIN(TstServer)
#include "tst_server.moc"
