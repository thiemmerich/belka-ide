#include "backend/belkabackend.h"
#include "protocol/protocol.h"
#include "server/controlserver.h"
#include "server/serverstate.h"
#include "terminal/pty.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>
#include <utility>

#define BELKA_STRINGIFY_(value) #value
#define BELKA_STRINGIFY(value) BELKA_STRINGIFY_(value)

using namespace belka;

namespace {

struct Fixture {
    Fixture()
        : socketPath(dir.path() + QStringLiteral("/run/belka.sock")),
          dataDir(dir.path() + QStringLiteral("/data")),
          workDir(dir.path() + QStringLiteral("/work"))
    {
        QDir().mkpath(workDir);
        qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
        qputenv("BELKA_DATA_DIR", dataDir.toLocal8Bit());
        qputenv("SHELL", "/bin/sh");
        state = std::make_unique<server::ServerState>(dataDir, socketPath);
        server = std::make_unique<server::ControlServer>(state.get());
        QString error;
        started = state->isReady() && server->start(socketPath, &error);
        agentBackend = std::make_unique<backend::BelkaBackend>();
        agentBackend->start();
    }

    QTemporaryDir dir;
    QString socketPath;
    QString dataDir;
    QString workDir;
    std::unique_ptr<server::ServerState> state;
    std::unique_ptr<server::ControlServer> server;
    std::unique_ptr<backend::BelkaBackend> agentBackend;
    bool started = false;
};

void createSpaceThrough(backend::BelkaBackend& agentBackend, const QString& cwd, QString& spaceId)
{
    agentBackend.createSpace(QStringLiteral("demo"), cwd, [&spaceId](bool ok, const QString& id, const QString&) {
        if (ok) {
            spaceId = id;
        }
    });
    QVERIFY(QTest::qWaitFor([&spaceId] { return !spaceId.isEmpty(); }, 5000));
}

class FakeServer {
public:
    FakeServer(const QString& path, const QJsonObject& info, const QJsonObject& state = {}) : m_info(info), m_state(state)
    {
        m_server.listen(path);
        QObject::connect(&m_server, &QLocalServer::newConnection, &m_server, [this] {
            while (QLocalSocket* socket = m_server.nextPendingConnection()) {
                socket->setParent(&m_server);
                m_sockets.append(socket);
                QObject::connect(socket, &QLocalSocket::readyRead, socket, [this, socket] { answer(socket); });
            }
        });
    }

    void push(const QString& event, const QJsonObject& data)
    {
        const QByteArray line =
            QJsonDocument(QJsonObject {{QStringLiteral("event"), event}, {QStringLiteral("data"), data}})
                .toJson(QJsonDocument::Compact)
            + '\n';
        for (QLocalSocket* socket : std::as_const(m_sockets)) {
            socket->write(line);
        }
    }

private:
    void answer(QLocalSocket* socket)
    {
        QByteArray& buffer = m_buffers[socket];
        buffer.append(socket->readAll());
        for (qsizetype newline = buffer.indexOf('\n'); newline >= 0; newline = buffer.indexOf('\n')) {
            const QJsonObject request = QJsonDocument::fromJson(buffer.left(newline)).object();
            buffer.remove(0, newline + 1);
            const QString method = request.value(QStringLiteral("method")).toString();
            if (method == QLatin1String("server.shutdown")) {
                socket->disconnectFromServer();
                return;
            }
            QJsonObject reply {{QStringLiteral("id"), request.value(QStringLiteral("id"))}};
            if (method == QLatin1String("server.info")) {
                reply.insert(QStringLiteral("result"), m_info);
            } else if (method == QLatin1String("state.snapshot")) {
                reply.insert(QStringLiteral("result"),
                             m_state.isEmpty() ? QJsonObject {{QStringLiteral("spaces"), QJsonArray()},
                                                              {QStringLiteral("terminals"), QJsonArray()}}
                                               : m_state);
            } else if (method == QLatin1String("note.list")) {
                QJsonObject error {{QStringLiteral("code"), QStringLiteral("bad_request")},
                                   {QStringLiteral("message"), m_keyedErrors ? QStringLiteral("unknown method: note.list")
                                                                              : QStringLiteral("método desconhecido: note.list")}};
                if (m_keyedErrors) {
                    error.insert(QStringLiteral("key"), QStringLiteral("unknown_method"));
                }
                reply.insert(QStringLiteral("error"), error);
            } else if (method == QLatin1String("note.update")) {
                reply.insert(QStringLiteral("result"),
                             QJsonObject {{QStringLiteral("id"), QStringLiteral("n1")},
                                          {QStringLiteral("boardId"), QStringLiteral("b1")},
                                          {QStringLiteral("locked"), false}});
            } else {
                reply.insert(QStringLiteral("result"), QJsonObject());
            }
            socket->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
        }
    }

    QLocalServer m_server;
    QJsonObject m_info;
    QJsonObject m_state;
    QList<QLocalSocket*> m_sockets;
    QHash<QLocalSocket*, QByteArray> m_buffers;

public:
    bool m_keyedErrors = false;
};

QJsonObject terminalJson(const QString& id, const QString& spaceId, const QString& title)
{
    return QJsonObject {{QStringLiteral("id"), id},
                        {QStringLiteral("spaceId"), spaceId},
                        {QStringLiteral("name"), QStringLiteral("sh")},
                        {QStringLiteral("cwd"), QStringLiteral("/tmp")},
                        {QStringLiteral("title"), title},
                        {QStringLiteral("order"), 0}};
}

QJsonObject spaceStateWithTerminal()
{
    const QJsonArray spaces {QJsonObject {{QStringLiteral("id"), QStringLiteral("s1")},
                                          {QStringLiteral("name"), QStringLiteral("demo")},
                                          {QStringLiteral("cwd"), QStringLiteral("/tmp")}}};
    const QJsonArray terminals {terminalJson(QStringLiteral("t1"), QStringLiteral("s1"), QStringLiteral("antigo"))};
    return QJsonObject {{QStringLiteral("spaces"), spaces}, {QStringLiteral("terminals"), terminals}};
}

void createShellThrough(backend::BelkaBackend& agentBackend, const QString& spaceId, QString& paneId)
{
    agentBackend.createTerminal(spaceId, QStringLiteral("sh"), QString(), QString(),
                                [&paneId](bool ok, const QString& id, const QString&) {
                                    if (ok) {
                                        paneId = id;
                                    }
                                });
    QVERIFY(QTest::qWaitFor([&paneId] { return !paneId.isEmpty(); }, 5000));
}

}

#ifdef Q_OS_WIN
#define SKIP_ON_WINDOWS(reason) QSKIP(reason)
#else
#define SKIP_ON_WINDOWS(reason) do {} while (false)
#endif

class TstBelkaBackend : public QObject {
    Q_OBJECT

private slots:
    void connectsWithEmptySnapshot();
    void createSpaceAppearsInSnapshot();
    void shellTerminalHasNoAgent();
    void renameTerminalUpdatesTitle();
    void promptIsRefusedWhenAgentBlocked();
    void attachCommandConnectsTerminalToServer();
    void closeTerminalRemovesFromSnapshot();
    void closeSpaceRemovesSpaceAndTerminals();
    void setTerminalPermissionsUpdatesSnapshot();
    void restartTerminalRevivesDeadTerminal();
    void agentCwdFollowsForegroundDirectory();
    void configureSpaceUpdatesWorkspacePatterns();
    void configureSpaceChangesTheWorkspaceFolder();
    void configureSpaceFailsWhenTheServerIgnoresTheFolder();
    void notesRoundTripThroughServer();
    void lockedNoteKeepsLockWhenTitleIsSaved();
    void setNoteLockedRejectsOutdatedServer();
    void outdatedRuleFollowsBinaryAndStart();
    void outdatedServerIsReportedOnceAndHintsUnknownMethods_data();
    void outdatedServerIsReportedOnceAndHintsUnknownMethods();
    void restartServerReconnectsAfterShutdown();
    void restartSurvivesShutdownWithoutReply();
    void reachesTheServerOnTheLegacySocket();
    void titleOnlyUpdateEmitsTerminalChanged();
    void layoutUpdateEmitsSnapshotChanged();
    void statusChangeEmitsTerminalChanged();
};

void TstBelkaBackend::connectsWithEmptySnapshot()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QSignalSpy snapshots(fixture.agentBackend.get(), &backend::AgentBackend::snapshotChanged);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QTRY_VERIFY(snapshots.count() >= 1);
    QVERIFY(fixture.agentBackend->snapshot().workspaces.isEmpty());
    QVERIFY(fixture.agentBackend->snapshot().agents.isEmpty());
}

void TstBelkaBackend::createSpaceAppearsInSnapshot()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    QTRY_COMPARE(fixture.agentBackend->snapshot().workspaces.size(), 1);
    const model::Workspace& workspace = fixture.agentBackend->snapshot().workspaces.first();
    QCOMPARE(workspace.id, spaceId);
    QCOMPARE(workspace.label, QStringLiteral("demo"));
}

void TstBelkaBackend::shellTerminalHasNoAgent()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    QString paneId;
    createShellThrough(*fixture.agentBackend, spaceId, paneId);
    QTRY_COMPARE(fixture.agentBackend->snapshot().agents.size(), 1);
    const model::Agent& agent = fixture.agentBackend->snapshot().agents.first();
    QCOMPARE(agent.paneId, paneId);
    QCOMPARE(agent.workspaceId, spaceId);
    QVERIFY(agent.agent.isEmpty());
    QCOMPARE(agent.title, QStringLiteral("sh"));
}

void TstBelkaBackend::renameTerminalUpdatesTitle()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    QString paneId;
    createShellThrough(*fixture.agentBackend, spaceId, paneId);

    bool renamed = false;
    fixture.agentBackend->renameTerminal(paneId, QStringLiteral("novo nome"),
                                         [&renamed](bool ok, const QString&, const QString&) { renamed = ok; });
    QTRY_VERIFY(renamed);
    QTRY_COMPARE(fixture.agentBackend->snapshot().agents.first().title, QStringLiteral("novo nome"));
}

void TstBelkaBackend::promptIsRefusedWhenAgentBlocked()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    const auto space = fixture.state->createSpace(QStringLiteral("demo"), fixture.workDir);
    QVERIFY(space.ok());
    const auto terminal = fixture.state->createTerminal(space.value.id, QStringLiteral("blocked"), fixture.workDir,
                                                        {QStringLiteral("cat")}, 80, 24);
    QVERIFY(terminal.ok());
    QVERIFY(fixture.state->report(terminal.value.id, QStringLiteral("blocked"), QString()).ok());

    bool called = false;
    bool ok = true;
    QString error;
    fixture.agentBackend->prompt(terminal.value.id, QStringLiteral("oi"),
                                 [&](bool success, const QString&, const QString& message) {
                                     called = true;
                                     ok = success;
                                     error = message;
                                 });
    QTRY_VERIFY(called);
    QVERIFY(!ok);
    QCOMPARE(error, QStringLiteral("blocked agent"));
}

void TstBelkaBackend::attachCommandConnectsTerminalToServer()
{
    SKIP_ON_WINDOWS("cat does not exist on Windows; no ConPTY echo equivalent");
    Fixture fixture;
    QVERIFY(fixture.started);
    const auto space = fixture.state->createSpace(QStringLiteral("attach"), fixture.workDir);
    QVERIFY(space.ok());
    const auto terminal = fixture.state->createTerminal(space.value.id, QStringLiteral("cat"), fixture.workDir,
                                                        {QStringLiteral("cat")}, 80, 24);
    QVERIFY(terminal.ok());

    QByteArray output;
    terminal::Pty pty;
    connect(&pty, &terminal::Pty::dataReceived, this, [&output](const QByteArray& data) { output.append(data); });
    pty.setExtraEnvironment({QStringLiteral("BELKA_SOCKET_PATH=%1").arg(fixture.socketPath)});

    QStringList command = backend::BelkaBackend().attachCommand(terminal.value.id);
    QVERIFY(command.size() == 3);
    command[0] = QStringLiteral(BELKA_STRINGIFY(BELKA_SERVER_BINARY));
    QVERIFY(pty.start(command.at(0), command.mid(1), fixture.workDir, QSize(80, 24)));

    QTRY_VERIFY(!output.isEmpty());
    pty.write(QByteArrayLiteral("belka-attach\n"));
    QTRY_VERIFY(output.count("belka-attach") >= 2);
}

void TstBelkaBackend::closeTerminalRemovesFromSnapshot()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    QString paneId;
    createShellThrough(*fixture.agentBackend, spaceId, paneId);
    QTRY_COMPARE(fixture.agentBackend->snapshot().agents.size(), 1);

    bool closed = false;
    fixture.agentBackend->closeTerminal(paneId, [&closed](bool ok, const QString&, const QString&) { closed = ok; });
    QTRY_VERIFY(closed);
    QTRY_VERIFY(fixture.agentBackend->snapshot().agents.isEmpty());
}

void TstBelkaBackend::closeSpaceRemovesSpaceAndTerminals()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    QString paneId;
    createShellThrough(*fixture.agentBackend, spaceId, paneId);
    QTRY_COMPARE(fixture.agentBackend->snapshot().agents.size(), 1);

    bool closed = false;
    fixture.agentBackend->closeSpace(spaceId, [&closed](bool ok, const QString&, const QString&) { closed = ok; });
    QTRY_VERIFY(closed);
    QTRY_VERIFY(fixture.agentBackend->snapshot().workspaces.isEmpty());
    QVERIFY(fixture.agentBackend->snapshot().agents.isEmpty());
}

void TstBelkaBackend::setTerminalPermissionsUpdatesSnapshot()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    QString paneId;
    createShellThrough(*fixture.agentBackend, spaceId, paneId);
    const auto canWrite = [&fixture, &paneId] {
        const model::Agent* agent = fixture.agentBackend->snapshot().findAgent(paneId);
        return agent != nullptr && agent->canWriteGeneral;
    };
    QVERIFY(!canWrite());

    bool granted = false;
    fixture.agentBackend->setTerminalPermissions(paneId, true, [&granted](bool ok, const QString&, const QString&) {
        granted = ok;
    });
    QTRY_VERIFY(granted);
    QTRY_VERIFY(canWrite());

    bool revoked = false;
    fixture.agentBackend->setTerminalPermissions(paneId, false, [&revoked](bool ok, const QString&, const QString&) {
        revoked = ok;
    });
    QTRY_VERIFY(revoked);
    QTRY_VERIFY(!canWrite());
}

void TstBelkaBackend::restartTerminalRevivesDeadTerminal()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    QString paneId;
    createShellThrough(*fixture.agentBackend, spaceId, paneId);
    QTRY_COMPARE(fixture.agentBackend->snapshot().agents.size(), 1);

    fixture.state->shutdown();
    bool renamed = false;
    fixture.agentBackend->renameTerminal(paneId, QStringLiteral("parado"),
                                         [&renamed](bool ok, const QString&, const QString&) { renamed = ok; });
    QTRY_VERIFY(renamed);
    QTRY_VERIFY(!fixture.agentBackend->snapshot().agents.first().alive);

    bool restarted = false;
    fixture.agentBackend->restartTerminal(paneId, false,
                                          [&restarted](bool ok, const QString&, const QString&) { restarted = ok; });
    QTRY_VERIFY(restarted);
    QTRY_VERIFY(fixture.agentBackend->snapshot().agents.first().alive);
}

void TstBelkaBackend::agentCwdFollowsForegroundDirectory()
{
#if !defined(Q_OS_LINUX) && !defined(Q_OS_MACOS)
    QSKIP("foreground directory lookup is implemented for Linux and macOS only");
#else
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);

    const QStringList command {QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                               QStringLiteral("cd /tmp && exec sleep 5")};
    const auto created = fixture.state->createTerminal(spaceId, QStringLiteral("cd"), QString(), command, 80, 24);
    QVERIFY(created.ok());
    const QString tmp = QFileInfo(QStringLiteral("/tmp")).canonicalFilePath();
    QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(fixture.agentBackend->snapshot().agents.value(0).cwd).canonicalFilePath(), tmp,
                              5000);
#endif
}

void TstBelkaBackend::configureSpaceUpdatesWorkspacePatterns()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QVERIFY(fixture.agentBackend->supportsSpaceConfig());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);

    bool configured = false;
    fixture.agentBackend->configureSpace(spaceId, {QStringLiteral(".worktrees/*/*")}, QString(),
                                         [&configured](bool ok, const QString&, const QString&) { configured = ok; });
    QTRY_VERIFY(configured);
    QTRY_COMPARE(fixture.agentBackend->snapshot().workspaces.first().worktreePatterns.size(), 1);
    const model::Workspace& workspace = fixture.agentBackend->snapshot().workspaces.first();
    QCOMPARE(workspace.worktreePatterns.first(), QStringLiteral(".worktrees/*/*"));
    QCOMPARE(workspace.cwd, fixture.workDir);
}

void TstBelkaBackend::configureSpaceChangesTheWorkspaceFolder()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    const QString moved = fixture.workDir + QStringLiteral("/moved");
    QVERIFY(QDir().mkpath(moved));

    bool configured = false;
    fixture.agentBackend->configureSpace(spaceId, {}, moved,
                                         [&configured](bool ok, const QString&, const QString&) { configured = ok; });
    QTRY_VERIFY(configured);
    QTRY_COMPARE(fixture.agentBackend->snapshot().workspaces.first().cwd, moved);
}

void TstBelkaBackend::configureSpaceFailsWhenTheServerIgnoresTheFolder()
{
    QTemporaryDir dir;
    const QString socketPath = dir.path() + QStringLiteral("/fake.sock");
    qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
    FakeServer fake(socketPath, QJsonObject {{QStringLiteral("version"), QStringLiteral("0.1.0")}});

    backend::BelkaBackend agentBackend;
    agentBackend.start();
    QTRY_VERIFY(agentBackend.isConnected());

    bool finished = false;
    bool succeeded = true;
    QString message;
    agentBackend.configureSpace(QStringLiteral("s1"), {}, dir.path(),
                                [&](bool ok, const QString&, const QString& error) {
                                    finished = true;
                                    succeeded = ok;
                                    message = error;
                                });
    QTRY_VERIFY(finished);
    QVERIFY(!succeeded);
    QVERIFY(message.contains(QStringLiteral("outdated")));
}

void TstBelkaBackend::notesRoundTripThroughServer()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);
    QVERIFY(fixture.agentBackend->supportsNotes());

    int changes = 0;
    QStringList doneTitles;
    connect(fixture.agentBackend.get(), &backend::AgentBackend::noteChanged, this,
            [&changes](const protocol::Note&) { ++changes; });
    connect(fixture.agentBackend.get(), &backend::AgentBackend::noteDone, this,
            [&doneTitles](const QString&, const QString&, const QString& title, const QString&) {
                doneTitles.append(title);
            });

    protocol::Note draft;
    draft.boardId = spaceId;
    draft.title = QStringLiteral("Revisar");
    draft.tags = {QStringLiteral("bug")};
    protocol::Note created;
    bool createdOk = false;
    fixture.agentBackend->createNote(draft, [&](bool ok, const protocol::Note& note, const QString&) {
        createdOk = ok;
        created = note;
    });
    QVERIFY(QTest::qWaitFor([&createdOk] { return createdOk; }, 5000));
    QVERIFY(!created.id.isEmpty());
    QCOMPARE(created.author, QStringLiteral("user"));
    QCOMPARE(created.tags, (QStringList {QStringLiteral("bug")}));

    QList<protocol::Note> listed;
    bool listed_ok = false;
    fixture.agentBackend->listNotes(spaceId, [&](bool ok, const QList<protocol::Note>& notes, const QString&) {
        listed_ok = ok;
        listed = notes;
    });
    QVERIFY(QTest::qWaitFor([&listed_ok] { return listed_ok; }, 5000));
    QCOMPARE(listed.size(), 1);

    bool moved = false;
    fixture.agentBackend->moveNote(created.id, 15, 25, [&](bool ok, const protocol::Note& note, const QString&) {
        moved = ok && note.x == 15 && note.y == 25;
    });
    QVERIFY(QTest::qWaitFor([&moved] { return moved; }, 5000));

    bool updated = false;
    protocol::Note edited = created;
    edited.title = QStringLiteral("Revisar tudo");
    fixture.agentBackend->updateNote(edited, [&](bool ok, const protocol::Note& note, const QString&) {
        updated = ok && note.title == QLatin1String("Revisar tudo");
    });
    QVERIFY(QTest::qWaitFor([&updated] { return updated; }, 5000));

    QString undoToken;
    bool doneOk = false;
    fixture.agentBackend->doneNote(created.id, [&](bool ok, const QString& id, const QString&) {
        doneOk = ok;
        undoToken = id;
    });
    QVERIFY(QTest::qWaitFor([&doneOk] { return doneOk; }, 5000));
    QVERIFY(!undoToken.isEmpty());

    protocol::Note restored;
    bool undone = false;
    fixture.agentBackend->undoNote(undoToken, [&](bool ok, const protocol::Note& note, const QString&) {
        undone = ok;
        restored = note;
    });
    QVERIFY(QTest::qWaitFor([&undone] { return undone; }, 5000));
    QCOMPARE(restored.id, created.id);
    QCOMPARE(restored.title, QStringLiteral("Revisar tudo"));

    QTRY_COMPARE(doneTitles, QStringList {QStringLiteral("Revisar tudo")});
    QTRY_VERIFY(changes >= 3);
}

void TstBelkaBackend::lockedNoteKeepsLockWhenTitleIsSaved()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QString spaceId;
    createSpaceThrough(*fixture.agentBackend, fixture.workDir, spaceId);

    protocol::Note draft;
    draft.boardId = spaceId;
    draft.title = QStringLiteral("Acesso");
    protocol::Note created;
    bool createdOk = false;
    fixture.agentBackend->createNote(draft, [&](bool ok, const protocol::Note& note, const QString&) {
        createdOk = ok;
        created = note;
    });
    QVERIFY(QTest::qWaitFor([&createdOk] { return createdOk; }, 5000));

    bool lockOk = false;
    bool locked = false;
    fixture.agentBackend->setNoteLocked(created, true, [&](bool ok, const protocol::Note& note, const QString&) {
        lockOk = ok;
        locked = note.locked;
    });
    QVERIFY(QTest::qWaitFor([&lockOk] { return lockOk; }, 5000));
    QVERIFY(locked);

    protocol::Note edited = created;
    edited.title = QStringLiteral("Acesso novo");
    edited.locked = false;
    bool updated = false;
    protocol::Note saved;
    fixture.agentBackend->updateNote(edited, [&](bool ok, const protocol::Note& note, const QString&) {
        updated = ok;
        saved = note;
    });
    QVERIFY(QTest::qWaitFor([&updated] { return updated; }, 5000));
    QCOMPARE(saved.title, QStringLiteral("Acesso novo"));
    QVERIFY(saved.locked);
}

void TstBelkaBackend::setNoteLockedRejectsOutdatedServer()
{
    QTemporaryDir dir;
    const QString socketPath = dir.path() + QStringLiteral("/fake.sock");
    qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
    FakeServer fake(socketPath, QJsonObject {{QStringLiteral("version"), QStringLiteral("0.1.0")}});

    backend::BelkaBackend agentBackend;
    agentBackend.start();
    QTRY_VERIFY(agentBackend.isConnected());

    bool done = false;
    bool ok = true;
    QString error;
    protocol::Note target;
    target.id = QStringLiteral("n1");
    agentBackend.setNoteLocked(target, true, [&](bool result, const protocol::Note&, const QString& text) {
        done = true;
        ok = result;
        error = text;
    });
    QTRY_VERIFY(done);
    QVERIFY(!ok);
    QCOMPARE(error, QStringLiteral("The terminal server is outdated. Restart it to lock post-its."));
}

void TstBelkaBackend::outdatedRuleFollowsBinaryAndStart()
{
    QTemporaryDir dir;
    const QString older = dir.path() + QStringLiteral("/older");
    const QString local = dir.path() + QStringLiteral("/belka-server");
    const QString missing = dir.path() + QStringLiteral("/gone");
    const auto write = [](const QString& path) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
    };
    write(older);
    QTest::qSleep(50);
    write(local);

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const auto info = [](const QDateTime& startedAt, const QString& executable) {
        return QJsonObject {{QStringLiteral("startedAt"), startedAt.toString(Qt::ISODateWithMs)},
                            {QStringLiteral("executable"), executable}};
    };

    QVERIFY(!backend::isServerOutdated(info(now.addSecs(3600), local), local));
    QVERIFY(!backend::isServerOutdated(info(now.addSecs(3600), dir.path() + QStringLiteral("/./belka-server")), local));
    QVERIFY(backend::isServerOutdated(info(now.addSecs(-3600), local), local));
    QVERIFY(backend::isServerOutdated(QJsonObject {{QStringLiteral("executable"), local}}, local));
    QVERIFY(backend::isServerOutdated(info(now.addSecs(3600), older), local));
    QVERIFY(backend::isServerOutdated(info(now.addSecs(3600), missing), local));
    QVERIFY(!backend::isServerOutdated(info(now.addSecs(-3600), local), missing));
}

void TstBelkaBackend::outdatedServerIsReportedOnceAndHintsUnknownMethods_data()
{
    QTest::addColumn<bool>("keyedErrors");
    QTest::newRow("server without key") << false;
    QTest::newRow("server with unknown_method key") << true;
}

void TstBelkaBackend::outdatedServerIsReportedOnceAndHintsUnknownMethods()
{
    QFETCH(bool, keyedErrors);
    QTemporaryDir dir;
    const QString socketPath = dir.path() + QStringLiteral("/fake.sock");
    qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
    FakeServer fake(socketPath, QJsonObject {{QStringLiteral("version"), QStringLiteral("0.1.0")}});
    fake.m_keyedErrors = keyedErrors;

    backend::BelkaBackend agentBackend;
    QSignalSpy outdated(&agentBackend, &backend::AgentBackend::serverOutdated);
    agentBackend.start();
    QTRY_VERIFY(agentBackend.isConnected());
    QTRY_COMPARE(outdated.count(), 1);
    QVERIFY(outdated.first().first().toString().contains(QStringLiteral("earlier version")));
    QCOMPARE(agentBackend.serverVersion(), QStringLiteral("0.1.0"));
    QVERIFY(agentBackend.outdated());

    QString listError;
    bool listed = false;
    agentBackend.listNotes(QStringLiteral("general"), [&](bool ok, const QList<protocol::Note>&, const QString& error) {
        listed = !ok;
        listError = error;
    });
    QTRY_VERIFY(listed);
    QVERIFY(listError.contains(QStringLiteral("earlier version")));
    QCOMPARE(outdated.count(), 1);
}

void TstBelkaBackend::restartServerReconnectsAfterShutdown()
{
    Fixture fixture;
    QVERIFY(fixture.started);
    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QSignalSpy outdated(fixture.agentBackend.get(), &backend::AgentBackend::serverOutdated);
    QSignalSpy connection(fixture.agentBackend.get(), &backend::AgentBackend::connectedChanged);
    QSignalSpy shutdown(fixture.server.get(), &server::ControlServer::shutdownRequested);

    fixture.agentBackend->restartServer();
    QVERIFY(fixture.agentBackend->isRestarting());
    QTRY_COMPARE(shutdown.count(), 1);
    fixture.server.reset();
    fixture.state.reset();
    QTRY_COMPARE(connection.count(), 1);
    QVERIFY(!fixture.agentBackend->isConnected());

    fixture.state = std::make_unique<server::ServerState>(fixture.dataDir, fixture.socketPath);
    fixture.server = std::make_unique<server::ControlServer>(fixture.state.get());
    QString error;
    QVERIFY(fixture.server->start(fixture.socketPath, &error));

    QTRY_VERIFY(fixture.agentBackend->isConnected());
    QVERIFY(!fixture.agentBackend->isRestarting());
    QVERIFY(!fixture.agentBackend->outdated());
    QCOMPARE(outdated.count(), 0);
}

void TstBelkaBackend::restartSurvivesShutdownWithoutReply()
{
    QTemporaryDir dir;
    const QString socketPath = dir.path() + QStringLiteral("/fake.sock");
    qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
    FakeServer fake(socketPath, QJsonObject {{QStringLiteral("version"), QStringLiteral("0.1.0")}});

    backend::BelkaBackend agentBackend;
    agentBackend.start();
    QTRY_VERIFY(agentBackend.isConnected());
    QSignalSpy errors(&agentBackend, &backend::AgentBackend::errorOccurred);
    bool restartingWhenDisconnected = false;
    QObject::connect(&agentBackend, &backend::AgentBackend::connectedChanged, &agentBackend,
                     [&](bool connected) {
                         if (!connected)
                             restartingWhenDisconnected = agentBackend.isRestarting();
                     });

    agentBackend.restartServer();
    QTRY_VERIFY(!agentBackend.isConnected());
    QVERIFY(restartingWhenDisconnected);
    QVERIFY(agentBackend.isRestarting());
    QCOMPARE(errors.count(), 0);

    QTRY_VERIFY(agentBackend.isConnected());
    QVERIFY(!agentBackend.isRestarting());
}

void TstBelkaBackend::reachesTheServerOnTheLegacySocket()
{
    QTemporaryDir dir;
    const QString legacyPath = dir.path() + QStringLiteral("/legacy.sock");
    qputenv("BELKA_SOCKET_PATH", (dir.path() + QStringLiteral("/missing.sock")).toLocal8Bit());
    FakeServer fake(legacyPath, QJsonObject {{QStringLiteral("version"), QStringLiteral("0.1.0")}});

    backend::BelkaBackend agentBackend(nullptr, legacyPath);
    agentBackend.start();
    QTRY_VERIFY(agentBackend.isConnected());
    QTRY_VERIFY(agentBackend.outdated());
    QCOMPARE(protocol::defaultSocketPath(), legacyPath);

    bool overrideCleared = false;
    QObject::connect(&agentBackend, &backend::AgentBackend::connectedChanged, &agentBackend,
                     [&](bool) { overrideCleared = qEnvironmentVariableIsEmpty("BELKA_SOCKET_PATH"); });
    agentBackend.restartServer();
    QTRY_VERIFY(!agentBackend.isConnected());
    QVERIFY(overrideCleared);
}

void TstBelkaBackend::titleOnlyUpdateEmitsTerminalChanged()
{
    QTemporaryDir dir;
    const QString socketPath = dir.path() + QStringLiteral("/fake.sock");
    qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
    FakeServer fake(socketPath, QJsonObject {{QStringLiteral("version"), QStringLiteral("0.1.0")}},
                    spaceStateWithTerminal());

    backend::BelkaBackend agentBackend;
    agentBackend.start();
    QTRY_VERIFY(agentBackend.isConnected());
    QTRY_COMPARE(agentBackend.snapshot().agents.size(), 1);
    QSignalSpy snapshots(&agentBackend, &backend::AgentBackend::snapshotChanged);
    QSignalSpy changes(&agentBackend, &backend::AgentBackend::terminalChanged);

    fake.push(QStringLiteral("terminal.updated"),
              terminalJson(QStringLiteral("t1"), QStringLiteral("s1"), QStringLiteral("titulo novo")));
    QTRY_COMPARE(changes.count(), 1);
    QCOMPARE(changes.first().first().toString(), QStringLiteral("t1"));
    QCOMPARE(snapshots.count(), 0);
}

void TstBelkaBackend::layoutUpdateEmitsSnapshotChanged()
{
    QTemporaryDir dir;
    const QString socketPath = dir.path() + QStringLiteral("/fake.sock");
    qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
    FakeServer fake(socketPath, QJsonObject {{QStringLiteral("version"), QStringLiteral("0.1.0")}},
                    spaceStateWithTerminal());

    backend::BelkaBackend agentBackend;
    agentBackend.start();
    QTRY_VERIFY(agentBackend.isConnected());
    QTRY_COMPARE(agentBackend.snapshot().agents.size(), 1);
    QSignalSpy snapshots(&agentBackend, &backend::AgentBackend::snapshotChanged);
    QSignalSpy changes(&agentBackend, &backend::AgentBackend::terminalChanged);

    QJsonObject renamed = terminalJson(QStringLiteral("t1"), QStringLiteral("s1"), QStringLiteral("titulo"));
    renamed.insert(QStringLiteral("name"), QStringLiteral("renomeado"));
    fake.push(QStringLiteral("terminal.updated"), renamed);
    QTRY_COMPARE(snapshots.count(), 1);
    QCOMPARE(changes.count(), 0);
    QCOMPARE(agentBackend.snapshot().agents.first().title, QStringLiteral("renomeado"));
}

void TstBelkaBackend::statusChangeEmitsTerminalChanged()
{
    QTemporaryDir dir;
    const QString socketPath = dir.path() + QStringLiteral("/fake.sock");
    qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
    FakeServer fake(socketPath, QJsonObject {{QStringLiteral("version"), QStringLiteral("0.1.0")}},
                    spaceStateWithTerminal());

    backend::BelkaBackend agentBackend;
    agentBackend.start();
    QTRY_VERIFY(agentBackend.isConnected());
    QTRY_COMPARE(agentBackend.snapshot().agents.size(), 1);
    QSignalSpy statuses(&agentBackend, &backend::AgentBackend::agentStatusChanged);
    QSignalSpy changes(&agentBackend, &backend::AgentBackend::terminalChanged);

    fake.push(QStringLiteral("terminal.status_changed"),
              QJsonObject {{QStringLiteral("terminalId"), QStringLiteral("t1")},
                           {QStringLiteral("status"), QStringLiteral("working")},
                           {QStringLiteral("agent"), QStringLiteral("claude")}});
    QTRY_COMPARE(changes.count(), 1);
    QCOMPARE(statuses.count(), 1);
    QCOMPARE(agentBackend.snapshot().agents.first().status, model::AgentStatus::Working);
}

QTEST_MAIN(TstBelkaBackend)
#include "tst_belkabackend.moc"
