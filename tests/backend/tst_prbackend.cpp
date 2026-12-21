#include "backend/belkabackend.h"
#include "protocol/protocol.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace belka;

namespace {

protocol::PullRequest samplePr(const QString& id)
{
    protocol::PullRequest pr;
    pr.id = id;
    pr.spaceId = QStringLiteral("s1");
    pr.terminalId = QStringLiteral("t3");
    pr.repo = QStringLiteral("acme/demo-app");
    pr.number = 12;
    pr.url = QStringLiteral("https://github.com/acme/demo-app/pull/12");
    pr.title = QStringLiteral("Add retry to the importer");
    pr.headRef = QStringLiteral("feat/retry");
    pr.headOid = QStringLiteral("9a8b7c6d");
    pr.baseRef = QStringLiteral("main");
    pr.state = QStringLiteral("open");
    pr.draft = true;
    pr.mergeable = QStringLiteral("conflict");
    pr.checks = QStringLiteral("failing");
    pr.checkList = {{QStringLiteral("unit-tests"), QStringLiteral("failing"), QStringLiteral("https://ci.example/1"),
                     QStringLiteral("FAILED tests/importer_test.go:42")}};
    pr.review = QStringLiteral("changes_requested");
    pr.reviews = {{QStringLiteral("octo-reviewer"), QStringLiteral("CHANGES_REQUESTED"), QStringLiteral("2026-12-18T10:00:00Z")}};
    pr.newComments = 2;
    pr.comments = {{QStringLiteral("octo-reviewer"), QStringLiteral("src/importer.go"), 77, QStringLiteral("Use backoff here."),
                    QStringLiteral("@@ -70,3 +70,4 @@"), QStringLiteral("https://github.com/acme/demo-app/pull/12#c1"),
                    QStringLiteral("2026-12-18T10:05:00Z")}};
    pr.updatedAt = QStringLiteral("2026-12-18T10:05:00Z");
    pr.syncedAt = QStringLiteral("2026-12-18T10:06:00Z");
    pr.closedAt = QStringLiteral("2026-12-18T11:00:00Z");
    return pr;
}

QJsonObject errorReply(qint64 id, const QString& code, const QString& message)
{
    return {{QStringLiteral("id"), id},
            {QStringLiteral("error"), QJsonObject {{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}}};
}

class FakePrServer {
public:
    explicit FakePrServer(const QString& path)
    {
        QLocalServer::removeServer(path);
        m_server.listen(path);
        QObject::connect(&m_server, &QLocalServer::newConnection, &m_server, [this] {
            m_socket = m_server.nextPendingConnection();
            if (!m_socket) {
                return;
            }
            m_socket->setParent(&m_server);
            QObject::connect(m_socket, &QLocalSocket::readyRead, m_socket, [this] { answer(); });
        });
    }

    QList<QJsonObject> requests;

    bool hasClient() const
    {
        return m_socket != nullptr;
    }

    void emitEvent(const QString& name, const QJsonObject& data)
    {
        m_socket->write(protocol::encodeLine({{QStringLiteral("event"), name}, {QStringLiteral("data"), data}}));
        m_socket->flush();
    }

    QJsonObject lastRequest(const QString& method) const
    {
        for (auto it = requests.crbegin(); it != requests.crend(); ++it) {
            if (it->value(QStringLiteral("method")).toString() == method) {
                return *it;
            }
        }
        return {};
    }

private:
    QLocalServer m_server;
    QLocalSocket* m_socket = nullptr;
    QByteArray m_buffer;

    void answer()
    {
        m_buffer.append(m_socket->readAll());
        for (qsizetype newline = m_buffer.indexOf('\n'); newline >= 0; newline = m_buffer.indexOf('\n')) {
            const QJsonObject request = QJsonDocument::fromJson(m_buffer.left(newline)).object();
            m_buffer.remove(0, newline + 1);
            requests.append(request);
            m_socket->write(protocol::encodeLine(reply(request)));
        }
    }

    static QJsonObject reply(const QJsonObject& request)
    {
        const qint64 id = request.value(QStringLiteral("id")).toInteger();
        const QString method = request.value(QStringLiteral("method")).toString();
        const QJsonObject params = request.value(QStringLiteral("params")).toObject();
        const QString prId = params.value(QStringLiteral("prId")).toString();

        if (method == QLatin1String("server.info")) {
            return {{QStringLiteral("id"), id},
                    {QStringLiteral("result"), QJsonObject {{QStringLiteral("startedAt"),
                                                             QDateTime::currentDateTimeUtc().addSecs(3600).toString(Qt::ISODateWithMs)},
                                                            {QStringLiteral("executable"), QString()}}}};
        }
        if (method == QLatin1String("state.snapshot")) {
            return {{QStringLiteral("id"), id},
                    {QStringLiteral("result"), QJsonObject {{QStringLiteral("spaces"), QJsonArray()},
                                                            {QStringLiteral("terminals"), QJsonArray()}}}};
        }
        if (method == QLatin1String("pr.list")) {
            return {{QStringLiteral("id"), id},
                    {QStringLiteral("result"), QJsonObject {{QStringLiteral("prs"),
                                                             QJsonArray {protocol::toJson(samplePr(QStringLiteral("p1")))}}}}};
        }
        if (method == QLatin1String("pr.add")) {
            if (params.value(QStringLiteral("url")).toString() == QLatin1String("https://github.com/acme/demo-app/pull/99")) {
                return errorReply(id, QStringLiteral("already_tracked"), QStringLiteral("PR already tracked in this space"));
            }
            return {{QStringLiteral("id"), id}, {QStringLiteral("result"), protocol::toJson(samplePr(QStringLiteral("p2")))}};
        }
        if (method == QLatin1String("pr.discover")) {
            protocol::PullRequestCandidate candidate;
            candidate.terminalId = QStringLiteral("t1");
            candidate.agentName = QStringLiteral("worker1");
            candidate.repo = QStringLiteral("octo/tools");
            candidate.number = 7;
            candidate.url = QStringLiteral("https://github.com/octo/tools/pull/7");
            candidate.title = QStringLiteral("Fix report");
            candidate.headRef = QStringLiteral("feat/report");
            return {{QStringLiteral("id"), id},
                    {QStringLiteral("result"), QJsonObject {{QStringLiteral("candidates"),
                                                             QJsonArray {protocol::toJson(candidate)}}}}};
        }
        if (method == QLatin1String("pr.seen") || method == QLatin1String("pr.reopen")) {
            return {{QStringLiteral("id"), id}, {QStringLiteral("result"), protocol::toJson(samplePr(prId))}};
        }
        return {{QStringLiteral("id"), id}, {QStringLiteral("result"), QJsonObject()}};
    }
};

struct Fixture {
    Fixture()
        : socketPath(dir.filePath(QStringLiteral("fake-pr.sock")))
        , server(socketPath)
    {
        qputenv("BELKA_SOCKET_PATH", socketPath.toLocal8Bit());
        agentBackend.start();
    }

    QTemporaryDir dir;
    QString socketPath;
    FakePrServer server;
    backend::BelkaBackend agentBackend;
};

}

class TstPrBackend : public QObject {
    Q_OBJECT

private slots:
    void supportsPullRequests();
    void listSendsSpaceAndClosedAndParses();
    void addSendsSpaceAndUrl();
    void addAlreadyTrackedBecomesError();
    void removeSendsPrId();
    void seenAndReopenReturnPullRequest();
    void refreshSendsSpace();
    void changedRemovedAndSyncErrorEventsBecomeSignals();
    void jsonRoundTripKeepsEveryField();
    void jsonWithoutIdOrSpaceIsRejected();
    void discoverReturnsCandidatesAndAddSendsOptionalTerminal();
    void candidateJsonRoundTripAndRejectsWithoutRepo();
};

void TstPrBackend::supportsPullRequests()
{
    Fixture fixture;
    QVERIFY(fixture.agentBackend.supportsPullRequests());
}

void TstPrBackend::listSendsSpaceAndClosedAndParses()
{
    Fixture fixture;
    QList<protocol::PullRequest> listed;
    bool ok = false;
    fixture.agentBackend.listPullRequests(QStringLiteral("s1"), false,
                                          [&](bool success, const QList<protocol::PullRequest>& prs, const QString&) {
                                              ok = success;
                                              listed = prs;
                                          });
    QVERIFY(QTest::qWaitFor([&ok] { return ok; }, 5000));
    const QJsonObject params = fixture.server.lastRequest(QStringLiteral("pr.list")).value(QStringLiteral("params")).toObject();
    QCOMPARE(params.value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
    QVERIFY(!params.value(QStringLiteral("closed")).toBool());
    QCOMPARE(listed.size(), 1);
    QCOMPARE(listed.first().id, QStringLiteral("p1"));
    QCOMPARE(listed.first().repo, QStringLiteral("acme/demo-app"));
    QCOMPARE(listed.first().checkList.first().name, QStringLiteral("unit-tests"));
}

void TstPrBackend::addSendsSpaceAndUrl()
{
    Fixture fixture;
    protocol::PullRequest added;
    bool ok = false;
    fixture.agentBackend.addPullRequest(QStringLiteral("s1"), QStringLiteral("https://github.com/acme/demo-app/pull/12"),
                                        [&](bool success, const protocol::PullRequest& pr, const QString&) {
                                            ok = success;
                                            added = pr;
                                        });
    QVERIFY(QTest::qWaitFor([&ok] { return ok; }, 5000));
    const QJsonObject params = fixture.server.lastRequest(QStringLiteral("pr.add")).value(QStringLiteral("params")).toObject();
    QCOMPARE(params.value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
    QCOMPARE(params.value(QStringLiteral("url")).toString(), QStringLiteral("https://github.com/acme/demo-app/pull/12"));
    QCOMPARE(added.id, QStringLiteral("p2"));
}

void TstPrBackend::addAlreadyTrackedBecomesError()
{
    Fixture fixture;
    bool called = false;
    bool ok = true;
    QString error;
    fixture.agentBackend.addPullRequest(QStringLiteral("s1"), QStringLiteral("https://github.com/acme/demo-app/pull/99"),
                                        [&](bool success, const protocol::PullRequest&, const QString& message) {
                                            called = true;
                                            ok = success;
                                            error = message;
                                        });
    QVERIFY(QTest::qWaitFor([&called] { return called; }, 5000));
    QVERIFY(!ok);
    QCOMPARE(error, QStringLiteral("PR already tracked in this space"));
}

void TstPrBackend::removeSendsPrId()
{
    Fixture fixture;
    QString removedId;
    bool ok = false;
    fixture.agentBackend.removePullRequest(QStringLiteral("p1"), [&](bool success, const QString& id, const QString&) {
        ok = success;
        removedId = id;
    });
    QVERIFY(QTest::qWaitFor([&ok] { return ok; }, 5000));
    QCOMPARE(fixture.server.lastRequest(QStringLiteral("pr.remove")).value(QStringLiteral("params")).toObject()
                 .value(QStringLiteral("prId")).toString(), QStringLiteral("p1"));
    QCOMPARE(removedId, QStringLiteral("p1"));
}

void TstPrBackend::seenAndReopenReturnPullRequest()
{
    Fixture fixture;
    protocol::PullRequest seen;
    protocol::PullRequest reopened;
    bool seenOk = false;
    bool reopenOk = false;
    fixture.agentBackend.markPullRequestSeen(QStringLiteral("p1"), [&](bool success, const protocol::PullRequest& pr, const QString&) {
        seenOk = success;
        seen = pr;
    });
    QVERIFY(QTest::qWaitFor([&seenOk] { return seenOk; }, 5000));
    fixture.agentBackend.reopenPullRequest(QStringLiteral("p7"), [&](bool success, const protocol::PullRequest& pr, const QString&) {
        reopenOk = success;
        reopened = pr;
    });
    QVERIFY(QTest::qWaitFor([&reopenOk] { return reopenOk; }, 5000));
    QCOMPARE(fixture.server.lastRequest(QStringLiteral("pr.seen")).value(QStringLiteral("params")).toObject()
                 .value(QStringLiteral("prId")).toString(), QStringLiteral("p1"));
    QCOMPARE(fixture.server.lastRequest(QStringLiteral("pr.reopen")).value(QStringLiteral("params")).toObject()
                 .value(QStringLiteral("prId")).toString(), QStringLiteral("p7"));
    QCOMPARE(seen.id, QStringLiteral("p1"));
    QCOMPARE(reopened.id, QStringLiteral("p7"));
}

void TstPrBackend::refreshSendsSpace()
{
    Fixture fixture;
    bool ok = false;
    fixture.agentBackend.refreshPullRequests(QStringLiteral("s1"), [&](bool success, const QString&, const QString&) { ok = success; });
    QVERIFY(QTest::qWaitFor([&ok] { return ok; }, 5000));
    QCOMPARE(fixture.server.lastRequest(QStringLiteral("pr.refresh")).value(QStringLiteral("params")).toObject()
                 .value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
}

void TstPrBackend::changedRemovedAndSyncErrorEventsBecomeSignals()
{
    Fixture fixture;
    QVERIFY(QTest::qWaitFor([&fixture] { return fixture.server.hasClient() && fixture.agentBackend.isConnected(); }, 5000));
    QList<protocol::PullRequest> changes;
    QStringList removed;
    QStringList syncErrors;
    QObject::connect(&fixture.agentBackend, &backend::AgentBackend::pullRequestChanged, &fixture.agentBackend,
                     [&changes](const protocol::PullRequest& pr) { changes.append(pr); });
    QObject::connect(&fixture.agentBackend, &backend::AgentBackend::pullRequestRemoved, &fixture.agentBackend,
                     [&removed](const QString& prId, const QString& spaceId) { removed.append(prId + QLatin1Char('|') + spaceId); });
    QObject::connect(&fixture.agentBackend, &backend::AgentBackend::pullRequestSyncError, &fixture.agentBackend,
                     [&syncErrors](const QString& spaceId, const QString& code, const QString& message) {
                         syncErrors.append(spaceId + QLatin1Char('|') + code + QLatin1Char('|') + message);
                     });

    fixture.server.emitEvent(QStringLiteral("pr.changed"),
                             {{QStringLiteral("pr"), protocol::toJson(samplePr(QStringLiteral("p9")))}});
    QTRY_COMPARE(changes.size(), 1);
    QCOMPARE(changes.first().id, QStringLiteral("p9"));
    QCOMPARE(changes.first().checkList.first().detail, QStringLiteral("FAILED tests/importer_test.go:42"));

    fixture.server.emitEvent(QStringLiteral("pr.removed"),
                             {{QStringLiteral("prId"), QStringLiteral("p9")}, {QStringLiteral("spaceId"), QStringLiteral("s1")}});
    QTRY_COMPARE(removed.size(), 1);
    QCOMPARE(removed.first(), QStringLiteral("p9|s1"));

    fixture.server.emitEvent(QStringLiteral("pr.syncError"),
                             {{QStringLiteral("spaceId"), QStringLiteral("s1")},
                              {QStringLiteral("code"), QStringLiteral("gh_unavailable")},
                              {QStringLiteral("message"), QStringLiteral("gh auth login")}});
    QTRY_COMPARE(syncErrors.size(), 1);
    QCOMPARE(syncErrors.first(), QStringLiteral("s1|gh_unavailable|gh auth login"));
}

void TstPrBackend::jsonRoundTripKeepsEveryField()
{
    const protocol::PullRequest original = samplePr(QStringLiteral("p1"));
    const auto parsed = protocol::pullRequestFromJson(protocol::toJson(original));
    QVERIFY(parsed.has_value());
    const protocol::PullRequest& pr = *parsed;
    QCOMPARE(pr.id, original.id);
    QCOMPARE(pr.spaceId, original.spaceId);
    QCOMPARE(pr.terminalId, original.terminalId);
    QCOMPARE(pr.repo, original.repo);
    QCOMPARE(pr.number, original.number);
    QCOMPARE(pr.url, original.url);
    QCOMPARE(pr.title, original.title);
    QCOMPARE(pr.headRef, original.headRef);
    QCOMPARE(pr.headOid, original.headOid);
    QCOMPARE(pr.baseRef, original.baseRef);
    QCOMPARE(pr.state, original.state);
    QCOMPARE(pr.draft, original.draft);
    QCOMPARE(pr.mergeable, original.mergeable);
    QCOMPARE(pr.checks, original.checks);
    QCOMPARE(pr.review, original.review);
    QCOMPARE(pr.newComments, original.newComments);
    QCOMPARE(pr.updatedAt, original.updatedAt);
    QCOMPARE(pr.syncedAt, original.syncedAt);
    QCOMPARE(pr.closedAt, original.closedAt);

    QCOMPARE(pr.checkList.size(), 1);
    QCOMPARE(pr.checkList.first().name, original.checkList.first().name);
    QCOMPARE(pr.checkList.first().state, original.checkList.first().state);
    QCOMPARE(pr.checkList.first().url, original.checkList.first().url);
    QCOMPARE(pr.checkList.first().detail, original.checkList.first().detail);

    QCOMPARE(pr.reviews.size(), 1);
    QCOMPARE(pr.reviews.first().author, original.reviews.first().author);
    QCOMPARE(pr.reviews.first().state, original.reviews.first().state);
    QCOMPARE(pr.reviews.first().submittedAt, original.reviews.first().submittedAt);

    QCOMPARE(pr.comments.size(), 1);
    QCOMPARE(pr.comments.first().author, original.comments.first().author);
    QCOMPARE(pr.comments.first().path, original.comments.first().path);
    QCOMPARE(pr.comments.first().line, original.comments.first().line);
    QCOMPARE(pr.comments.first().body, original.comments.first().body);
    QCOMPARE(pr.comments.first().diffHunk, original.comments.first().diffHunk);
    QCOMPARE(pr.comments.first().url, original.comments.first().url);
    QCOMPARE(pr.comments.first().createdAt, original.comments.first().createdAt);
}

void TstPrBackend::jsonWithoutIdOrSpaceIsRejected()
{
    QJsonObject noId = protocol::toJson(samplePr(QStringLiteral("p1")));
    noId.remove(QStringLiteral("id"));
    QVERIFY(!protocol::pullRequestFromJson(noId).has_value());

    QJsonObject noSpace = protocol::toJson(samplePr(QStringLiteral("p1")));
    noSpace.remove(QStringLiteral("spaceId"));
    QVERIFY(!protocol::pullRequestFromJson(noSpace).has_value());
}

void TstPrBackend::discoverReturnsCandidatesAndAddSendsOptionalTerminal()
{
    Fixture fixture;
    bool discovered = false;
    bool ok = false;
    QList<protocol::PullRequestCandidate> candidates;
    fixture.agentBackend.discoverPullRequests(QStringLiteral("s1"),
                                              [&](bool success, const QList<protocol::PullRequestCandidate>& found, const QString&) {
                                                  discovered = true;
                                                  ok = success;
                                                  candidates = found;
                                              });
    QVERIFY(QTest::qWaitFor([&discovered] { return discovered; }, 5000));
    QVERIFY(ok);
    QCOMPARE(fixture.server.lastRequest(QStringLiteral("pr.discover")).value(QStringLiteral("params")).toObject()
                 .value(QStringLiteral("spaceId")).toString(),
             QStringLiteral("s1"));
    QCOMPARE(candidates.size(), 1);
    QCOMPARE(candidates.first().terminalId, QStringLiteral("t1"));
    QCOMPARE(candidates.first().repo, QStringLiteral("octo/tools"));
    QCOMPARE(candidates.first().number, 7);
    QCOMPARE(candidates.first().headRef, QStringLiteral("feat/report"));

    bool added = false;
    fixture.agentBackend.addPullRequest(QStringLiteral("s1"), QStringLiteral("https://github.com/octo/tools/pull/7"),
                                        [&](bool, const protocol::PullRequest&, const QString&) { added = true; },
                                        QStringLiteral("t1"));
    QVERIFY(QTest::qWaitFor([&added] { return added; }, 5000));
    const QJsonObject params = fixture.server.lastRequest(QStringLiteral("pr.add")).value(QStringLiteral("params")).toObject();
    QCOMPARE(params.value(QStringLiteral("terminalId")).toString(), QStringLiteral("t1"));
}

void TstPrBackend::candidateJsonRoundTripAndRejectsWithoutRepo()
{
    protocol::PullRequestCandidate original;
    original.terminalId = QStringLiteral("t1");
    original.agentName = QStringLiteral("worker1");
    original.repo = QStringLiteral("acme/demo-app");
    original.number = 3;
    original.url = QStringLiteral("https://github.com/acme/demo-app/pull/3");
    original.title = QStringLiteral("Add demo");
    original.headRef = QStringLiteral("feat/demo");
    const auto parsed = protocol::pullRequestCandidateFromJson(protocol::toJson(original));
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->terminalId, original.terminalId);
    QCOMPARE(parsed->agentName, original.agentName);
    QCOMPARE(parsed->repo, original.repo);
    QCOMPARE(parsed->number, original.number);
    QCOMPARE(parsed->url, original.url);
    QCOMPARE(parsed->title, original.title);
    QCOMPARE(parsed->headRef, original.headRef);

    QJsonObject noRepo = protocol::toJson(original);
    noRepo.remove(QStringLiteral("repo"));
    QVERIFY(!protocol::pullRequestCandidateFromJson(noRepo).has_value());
}

QTEST_GUILESS_MAIN(TstPrBackend)
#include "tst_prbackend.moc"
