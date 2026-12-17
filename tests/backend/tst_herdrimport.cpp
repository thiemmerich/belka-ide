#include "backend/belkabackend.h"
#include "backend/herdr/herdrimport.h"
#include "backend/herdr/herdrprotocol.h"
#include "server/controlserver.h"
#include "server/serverstate.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

using namespace belka;

namespace {

model::Workspace workspaceOf(const QString& id, const QString& label)
{
    model::Workspace workspace;
    workspace.id = id;
    workspace.label = label;
    return workspace;
}

model::Agent agentOf(const QString& paneId, const QString& workspaceId, const QString& cwd, const QString& title,
                     const QString& session)
{
    model::Agent agent;
    agent.paneId = paneId;
    agent.workspaceId = workspaceId;
    agent.agent = QStringLiteral("claude");
    agent.cwd = cwd;
    agent.title = title;
    agent.agentSession = session;
    return agent;
}

model::Snapshot herdrSample()
{
    model::Snapshot snapshot;
    snapshot.workspaces = {workspaceOf(QStringLiteral("w1"), QStringLiteral("demo")),
                           workspaceOf(QStringLiteral("w2"), QStringLiteral("vazio"))};
    snapshot.agents = {agentOf(QStringLiteral("w1:p1"), QStringLiteral("w1"), QStringLiteral("/src/alpha"),
                               QStringLiteral("alpha"), QStringLiteral("s1")),
                       agentOf(QStringLiteral("w1:p2"), QStringLiteral("w1"), QStringLiteral("/src/beta"),
                               QStringLiteral("beta"), QString())};
    return snapshot;
}

class FakeBackend : public backend::AgentBackend {
public:
    explicit FakeBackend(QObject* parent = nullptr) : AgentBackend(parent) {}

    QString name() const override { return QStringLiteral("fake"); }
    void start() override {}
    bool isConnected() const override { return true; }
    const model::Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }

    void createSpace(const QString& name, const QString& cwd, backend::Done done) override
    {
        calls.append(QStringLiteral("space|%1|%2").arg(name, cwd));
        if (failingSpaces.contains(name)) {
            done(false, {}, QStringLiteral("falhou %1").arg(name));
            return;
        }
        done(true, QStringLiteral("sp-%1").arg(name), {});
    }

    void renameSpace(const QString&, const QString&, backend::Done done) override { done(true, {}, {}); }

    void createTerminal(const QString& workspaceId, const QString& name, const QString& cwd, const QString& agentKind,
                        backend::Done done) override
    {
        Q_UNUSED(name);
        calls.append(QStringLiteral("terminal|%1|%2|%3").arg(workspaceId, cwd, agentKind));
        if (failingKinds.contains(agentKind)) {
            done(false, {}, QStringLiteral("falhou %1").arg(agentKind));
            return;
        }
        done(true, QStringLiteral("p-%1").arg(calls.size()), {});
    }

    void renameTerminal(const QString&, const QString&, backend::Done done) override { done(true, {}, {}); }
    void prompt(const QString&, const QString&, backend::Done done) override { done(false, {}, {}); }

    QStringList calls;
    QStringList failingSpaces;
    QStringList failingKinds;

private:
    model::Snapshot m_snapshot;
};

}

class TstHerdrImport : public QObject {
    Q_OBJECT

private slots:
    void parsesAgentSession();
    void planBuildsOneItemPerWorkspace();
    void planMarksExistingSpaces();
    void agentKindWithAndWithoutSession();
    void runImportCreatesSpacesAndTerminalsInOrder();
    void runImportContinuesAfterSpaceError();
    void runImportCollectsTerminalErrors();
    void importsIntoBelkaServer();
};

void TstHerdrImport::parsesAgentSession()
{
    const QJsonObject response {
        {QStringLiteral("result"),
         QJsonObject {{QStringLiteral("snapshot"),
                       QJsonObject {
                           {QStringLiteral("workspaces"),
                            QJsonArray {QJsonObject {{QStringLiteral("workspace_id"), QStringLiteral("w1")},
                                                     {QStringLiteral("label"), QStringLiteral("demo")}}}},
                           {QStringLiteral("agents"),
                            QJsonArray {QJsonObject {{QStringLiteral("pane_id"), QStringLiteral("w1:p1")},
                                                     {QStringLiteral("workspace_id"), QStringLiteral("w1")},
                                                     {QStringLiteral("cwd"), QStringLiteral("/src/alpha")},
                                                     {QStringLiteral("agent_session"), QStringLiteral("s-42")}}}}}}}}};
    QString error;
    const auto snapshot = herdr::parseSnapshotResponse(response, &error);
    QVERIFY2(snapshot.has_value(), qPrintable(error));
    QCOMPARE(snapshot->agents.size(), 1);
    QCOMPARE(snapshot->agents.first().agentSession, QStringLiteral("s-42"));
}

void TstHerdrImport::planBuildsOneItemPerWorkspace()
{
    const QList<backend::ImportItem> items = backend::planImport(herdrSample(), model::Snapshot());
    QCOMPARE(items.size(), 2);

    const backend::ImportItem& demo = items.at(0);
    QCOMPARE(demo.herdrWorkspaceId, QStringLiteral("w1"));
    QCOMPARE(demo.name, QStringLiteral("demo"));
    QCOMPARE(demo.folder, QStringLiteral("/src/alpha"));
    QVERIFY(!demo.alreadyExists);
    QCOMPARE(demo.agents.size(), 2);
    QCOMPARE(demo.agents.at(0).title, QStringLiteral("alpha"));
    QCOMPARE(demo.agents.at(0).cwd, QStringLiteral("/src/alpha"));
    QCOMPARE(demo.agents.at(0).agentSession, QStringLiteral("s1"));
    QVERIFY(demo.agents.at(1).agentSession.isEmpty());

    const backend::ImportItem& empty = items.at(1);
    QCOMPARE(empty.name, QStringLiteral("vazio"));
    QCOMPARE(empty.folder, QDir::homePath());
    QVERIFY(empty.agents.isEmpty());
}

void TstHerdrImport::planMarksExistingSpaces()
{
    model::Snapshot belka;
    belka.workspaces = {workspaceOf(QStringLiteral("sp-1"), QStringLiteral("demo"))};
    const QList<backend::ImportItem> items = backend::planImport(herdrSample(), belka);
    QVERIFY(items.at(0).alreadyExists);
    QVERIFY(!items.at(1).alreadyExists);
}

void TstHerdrImport::agentKindWithAndWithoutSession()
{
    QCOMPARE(backend::agentKindFor({QStringLiteral("a"), QStringLiteral("/x"), QStringLiteral("s1")}),
             QStringLiteral("claude --resume s1"));
    QCOMPARE(backend::agentKindFor({QStringLiteral("a"), QStringLiteral("/x"), QString()}), QStringLiteral("claude"));
}

void TstHerdrImport::runImportCreatesSpacesAndTerminalsInOrder()
{
    FakeBackend fake;
    const QList<backend::ImportItem> items = backend::planImport(herdrSample(), model::Snapshot());

    QStringList progress;
    QStringList errors;
    backend::runImport(items, &fake, [&progress, &errors](int done, int total, const QString& error) {
        progress.append(QStringLiteral("%1/%2").arg(done).arg(total));
        errors.append(error);
    });

    QCOMPARE(fake.calls,
             QStringList({QStringLiteral("space|demo|/src/alpha"),
                          QStringLiteral("terminal|sp-demo|/src/alpha|claude --resume s1"),
                          QStringLiteral("terminal|sp-demo|/src/beta|claude"),
                          QStringLiteral("space|vazio|%1").arg(QDir::homePath())}));
    QCOMPARE(progress, QStringList({QStringLiteral("1/2"), QStringLiteral("2/2")}));
    QCOMPARE(errors, QStringList({QString(), QString()}));
}

void TstHerdrImport::runImportContinuesAfterSpaceError()
{
    FakeBackend fake;
    fake.failingSpaces = {QStringLiteral("demo")};
    const QList<backend::ImportItem> items = backend::planImport(herdrSample(), model::Snapshot());

    QStringList errors;
    backend::runImport(items, &fake, [&errors](int, int, const QString& error) { errors.append(error); });

    QCOMPARE(errors.size(), 2);
    QCOMPARE(errors.at(0), QStringLiteral("demo: falhou demo"));
    QVERIFY(errors.at(1).isEmpty());
    QCOMPARE(fake.calls.size(), 2);
    QCOMPARE(fake.calls.at(1), QStringLiteral("space|vazio|%1").arg(QDir::homePath()));
}

void TstHerdrImport::runImportCollectsTerminalErrors()
{
    FakeBackend fake;
    fake.failingKinds = {QStringLiteral("claude --resume s1")};
    const QList<backend::ImportItem> items = backend::planImport(herdrSample(), model::Snapshot());

    QStringList errors;
    backend::runImport(items, &fake, [&errors](int, int, const QString& error) { errors.append(error); });

    QCOMPARE(fake.calls.size(), 4);
    QCOMPARE(errors.size(), 2);
    QCOMPARE(errors.at(0), QStringLiteral("falhou claude --resume s1"));
    QVERIFY(errors.at(1).isEmpty());
}

void TstHerdrImport::importsIntoBelkaServer()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString socketPath = dir.path() + QStringLiteral("/run/belka.sock");
    const QString dataDir = dir.path() + QStringLiteral("/data");
    const QString workDir = dir.path() + QStringLiteral("/work");
    const QString binDir = dir.path() + QStringLiteral("/bin");
    QDir().mkpath(workDir);
    QDir().mkpath(binDir);

    const QString claude = binDir + QStringLiteral("/claude");
    QFile script(claude);
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\nexec cat\n");
    script.close();
    QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    qputenv("PATH", (binDir + QStringLiteral(":") + QString::fromLocal8Bit(qgetenv("PATH"))).toLocal8Bit());

    qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
    qputenv("BELKA_DATA_DIR", dataDir.toLocal8Bit());
    qputenv("SHELL", "/bin/sh");
    server::ServerState state(dataDir, socketPath);
    server::ControlServer server(&state);
    QString error;
    QVERIFY(state.isReady());
    QVERIFY(server.start(socketPath, &error));

    backend::BelkaBackend belka;
    belka.start();
    QTRY_VERIFY(belka.isConnected());

    backend::ImportItem item;
    item.name = QStringLiteral("integra");
    item.folder = workDir;
    item.agents = {backend::ImportAgent {QStringLiteral("alpha"), workDir, QString()}};

    int finished = -1;
    QString lastError = QStringLiteral("nao chamado");
    backend::runImport({item}, &belka, [&finished, &lastError](int done, int, const QString& message) {
        finished = done;
        lastError = message;
    });

    QTRY_COMPARE(finished, 1);
    QVERIFY2(lastError.isEmpty(), qPrintable(lastError));
    QTRY_COMPARE(belka.snapshot().workspaces.size(), 1);
    QCOMPARE(belka.snapshot().workspaces.first().label, QStringLiteral("integra"));
    QTRY_COMPARE(belka.snapshot().agents.size(), 1);
    QCOMPARE(belka.snapshot().agents.first().title, QStringLiteral("alpha"));
}

QTEST_GUILESS_MAIN(TstHerdrImport)
#include "tst_herdrimport.moc"
