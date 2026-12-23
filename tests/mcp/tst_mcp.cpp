#include "protocol/protocol.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace belka;

namespace {

const QString kToken = QStringLiteral("tok");
const QString kNoteBody = QStringLiteral("## Ação\n\n- primeiro **item**\n- `código`\n\n    recuo à toa  \n");

QJsonObject lockedObject(const QString& id, const QString& boardId, int queuePosition)
{
    return {{QStringLiteral("id"), id},
            {QStringLiteral("boardId"), boardId},
            {QStringLiteral("x"), 0},
            {QStringLiteral("y"), 0},
            {QStringLiteral("queuePosition"), queuePosition},
            {QStringLiteral("locked"), true}};
}

QJsonObject noteObject(const QString& id, const QString& boardId, const QString& title, const QStringList& tags,
                       const QString& author = QStringLiteral("user"), const QString& assignee = {})
{
    protocol::Note note;
    note.id = id;
    note.boardId = boardId;
    note.title = title;
    note.tags = tags;
    note.author = author;
    note.assignee = assignee;
    note.createdAt = QStringLiteral("2026-12-16T10:00:00Z");
    note.updatedAt = note.createdAt;
    return protocol::toJson(note);
}

QJsonObject agentTerminalObject(const QString& id, const QString& name, const QString& spaceId, protocol::Status status,
                                const QString& agent, bool alive, bool manager = false, const QString& blockedReason = {})
{
    protocol::Terminal terminal;
    terminal.id = id;
    terminal.spaceId = spaceId;
    terminal.name = name;
    terminal.status = status;
    terminal.agent = agent;
    terminal.alive = alive;
    terminal.manager = manager;
    terminal.blockedReason = blockedReason;
    return protocol::toJson(terminal);
}

QJsonObject activityObject(const QString& id, const QString& text, bool current)
{
    protocol::Activity activity;
    activity.id = id;
    activity.terminalId = QStringLiteral("t3");
    activity.spaceId = QStringLiteral("s1");
    activity.text = text;
    activity.author = QStringLiteral("t3");
    activity.current = current;
    activity.createdAt = QDateTime::currentDateTimeUtc().addSecs(-300).toString(Qt::ISODateWithMs);
    activity.updatedAt = activity.createdAt;
    return protocol::toJson(activity);
}

QJsonObject worktreeObject(const QString& terminalId, const QString& path, const QString& base)
{
    protocol::AgentWorktree worktree;
    worktree.terminalId = terminalId;
    worktree.spaceId = QStringLiteral("s1");
    worktree.path = path;
    worktree.base = base;
    worktree.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    return protocol::toJson(worktree);
}

const QByteArray kLogScript = QByteArrayLiteral(
    "job=\"$4\"\n"
    "i=1\n"
    "while [ $i -le 120 ]; do\n"
    "  printf 'build\\tRun tests\\t2026-12-20T10:00:00.0000000Z log %s %d\\n' \"$job\" \"$i\"\n"
    "  i=$((i + 1))\n"
    "done\n");

QJsonObject errorReply(qint64 id, const QString& code, const QString& message)
{
    return {{QStringLiteral("id"), id},
            {QStringLiteral("error"), QJsonObject {{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}}};
}

QJsonObject resultReply(qint64 id, const QJsonObject& result)
{
    return {{QStringLiteral("id"), id}, {QStringLiteral("result"), result}};
}

protocol::PullRequest pullRequest(const QString& id, const QString& terminalId, const QString& repo, int number, const QString& title)
{
    protocol::PullRequest pr;
    pr.id = id;
    pr.spaceId = QStringLiteral("s1");
    pr.terminalId = terminalId;
    pr.repo = repo;
    pr.number = number;
    pr.url = QStringLiteral("https://github.com/%1/pull/%2").arg(repo).arg(number);
    pr.title = title;
    pr.headRef = QStringLiteral("feat/x");
    pr.baseRef = QStringLiteral("dev");
    pr.updatedAt = QStringLiteral("2026-12-19T10:00:00Z");
    pr.syncedAt = QDateTime::currentDateTimeUtc().addSecs(-30).toString(Qt::ISODate);
    return pr;
}

QJsonArray withSyncedAt(const QJsonArray& prs, const QString& syncedAt)
{
    QJsonArray updated;
    for (const QJsonValue& value : prs) {
        QJsonObject pr = value.toObject();
        pr.insert(QStringLiteral("syncedAt"), syncedAt);
        updated.append(pr);
    }
    return updated;
}

protocol::PullRequest failingWithActions()
{
    protocol::PullRequest pr = pullRequest(QStringLiteral("p4"), QStringLiteral("t3"), QStringLiteral("acme/demo-app"), 13,
                                           QStringLiteral("Fix cache"));
    pr.checks = QStringLiteral("failing");
    pr.checkList = {protocol::PullRequestCheck {QStringLiteral("tests"), QStringLiteral("failure"),
                                                QStringLiteral("https://github.com/acme/demo-app/actions/runs/77/job/555"), {}}};
    return pr;
}

class FakeServer : public QObject {
    Q_OBJECT
public:
    explicit FakeServer(const QString& path)
        : m_server(this)
    {
        QLocalServer::removeServer(path);
        m_server.listen(path);
        connect(&m_server, &QLocalServer::newConnection, this, &FakeServer::accept);

        protocol::PullRequest failing = pullRequest(QStringLiteral("p1"), QStringLiteral("t3"), QStringLiteral("acme/demo-app"), 12,
                                                    QStringLiteral("Add cache layer"));
        failing.checks = QStringLiteral("failing");
        failing.checkList = {protocol::PullRequestCheck {QStringLiteral("tests"), QStringLiteral("failure"), {}, {}},
                             protocol::PullRequestCheck {QStringLiteral("lint"), QStringLiteral("passing"), {}, {}}};
        failing.review = QStringLiteral("changes_requested");
        failing.mergeable = QStringLiteral("yes");
        failing.newComments = 2;
        protocol::PullRequestComment inlineComment;
        inlineComment.author = QStringLiteral("revisor");
        inlineComment.path = QStringLiteral("src/cache.cpp");
        inlineComment.line = 42;
        inlineComment.body = QStringLiteral("Use a named constant here.");
        protocol::PullRequestComment generalComment;
        generalComment.author = QStringLiteral("octo");
        generalComment.body = QString(250, QLatin1Char('a'));
        failing.comments = {inlineComment, generalComment};

        protocol::PullRequest ready = pullRequest(QStringLiteral("p2"), {}, QStringLiteral("octo/tools"), 3, QStringLiteral("Fix typo"));
        ready.checks = QStringLiteral("passing");
        ready.review = QStringLiteral("approved");
        ready.mergeable = QStringLiteral("yes");

        prs = QJsonArray {protocol::toJson(failing), protocol::toJson(ready)};
    }

    QList<QJsonObject> requests;
    QJsonArray prs;
    bool refreshAnswers = true;

private:
    bool refreshPending = false;

    QLocalServer m_server;
    QLocalSocket* m_socket = nullptr;
    QByteArray m_buffer;

    void accept()
    {
        m_socket = m_server.nextPendingConnection();
        connect(m_socket, &QLocalSocket::readyRead, this, &FakeServer::readRequests);
    }

    void readRequests()
    {
        m_buffer.append(m_socket->readAll());
        while (m_buffer.contains('\n')) {
            const qsizetype newline = m_buffer.indexOf('\n');
            const QJsonObject request = QJsonDocument::fromJson(m_buffer.left(newline)).object();
            m_buffer.remove(0, newline + 1);
            requests.append(request);
            m_socket->write(protocol::encodeLine(answer(request)));
        }
    }

    QJsonObject answer(const QJsonObject& request)
    {
        const qint64 id = request.value(QStringLiteral("id")).toInteger();
        const QString method = request.value(QStringLiteral("method")).toString();
        const QJsonObject params = request.value(QStringLiteral("params")).toObject();

        if (method == QLatin1String("session.identify")) {
            if (params.value(QStringLiteral("token")).toString() != kToken) {
                return errorReply(id, QStringLiteral("forbidden"), QStringLiteral("token inválido"));
            }
            return resultReply(id, {{QStringLiteral("terminalId"), QStringLiteral("t3")},
                                    {QStringLiteral("spaceId"), QStringLiteral("s1")}});
        }
        if (method == QLatin1String("note.list")) {
            const QString boardId = params.value(QStringLiteral("boardId")).toString();
            QJsonObject second = noteObject(QStringLiteral("q2"), boardId, QStringLiteral("Depois"), {QStringLiteral("feature")});
            second.insert(QStringLiteral("queuePosition"), 2);
            QJsonObject first = noteObject(QStringLiteral("q1"), boardId, QStringLiteral("Próximo"), {});
            first.insert(QStringLiteral("queuePosition"), 1);
            QJsonObject withText = noteObject(QStringLiteral("n1"), boardId, QStringLiteral("Primeiro"), {QStringLiteral("bug")});
            withText.insert(QStringLiteral("body"), kNoteBody);
            withText.insert(QStringLiteral("links"), QJsonArray {QStringLiteral("docs/plano.md"),
                                                                 QStringLiteral("https://github.com/acme/demo-app/pull/1")});
            QJsonObject blank = noteObject(QStringLiteral("n2"), boardId, QStringLiteral("Segundo"), {},
                                           QStringLiteral("t7"), QStringLiteral("t3"));
            blank.insert(QStringLiteral("body"), QStringLiteral("  \n\t "));
            return resultReply(id, {{QStringLiteral("notes"),
                                     QJsonArray {withText, blank,
                                                 noteObject(QStringLiteral("n3"), boardId, QStringLiteral("Orfão"), {},
                                                            QStringLiteral("user"), QStringLiteral("t9")),
                                                 lockedObject(QStringLiteral("n4"), boardId, 0),
                                                 second, first, lockedObject(QStringLiteral("q4"), boardId, 3)}}});
        }
        if (method == QLatin1String("state.snapshot")) {
            return resultReply(id, {{QStringLiteral("spaces"), QJsonArray()},
                                    {QStringLiteral("terminals"), QJsonArray {
                                        agentTerminalObject(QStringLiteral("t3"), QStringLiteral("agent-belka-worker1"), QStringLiteral("s1"),
                                                            protocol::Status::Idle, QStringLiteral("claude"), true),
                                        agentTerminalObject(QStringLiteral("t7"), QStringLiteral("agent-belka-worker2"), QStringLiteral("s1"),
                                                            protocol::Status::Working, {}, true),
                                        agentTerminalObject(QStringLiteral("t12"), QStringLiteral("agent-belka-bloqueado"), QStringLiteral("s1"),
                                                            protocol::Status::Blocked, QStringLiteral("claude"), false),
                                        agentTerminalObject(QStringLiteral("t30"), QStringLiteral("agent-belka-manager"), QStringLiteral("s1"),
                                                            protocol::Status::Idle, QStringLiteral("claude"), true, true),
                                        agentTerminalObject(QStringLiteral("t40"), QStringLiteral("agent-belka-confianca"), QStringLiteral("s1"),
                                                            protocol::Status::Blocked, QStringLiteral("claude"), true, false, QStringLiteral("trust")),
                                        agentTerminalObject(QStringLiteral("t8"), QStringLiteral("agent-outro"), QStringLiteral("s2"),
                                                            protocol::Status::Idle, QStringLiteral("claude"), true)}}});
        }
        if (method == QLatin1String("terminal.read")) {
            return resultReply(id, {{QStringLiteral("text"), QStringLiteral("linha A\nlinha B")}});
        }
        if (method == QLatin1String("agent.prompt")) {
            if (params.value(QStringLiteral("terminalId")).toString() == QLatin1String("t12")) {
                return errorReply(id, QStringLiteral("agent_blocked"), QStringLiteral("agente aguardando confirmação"));
            }
            return resultReply(id, {});
        }
        if (method == QLatin1String("note.create")) {
            const QString boardId = params.value(QStringLiteral("boardId")).toString();
            QStringList tags;
            for (const QJsonValue& tag : params.value(QStringLiteral("tags")).toArray()) {
                tags.append(tag.toString());
            }
            return resultReply(id, noteObject(QStringLiteral("n5"), boardId, params.value(QStringLiteral("title")).toString(), tags,
                                              QStringLiteral("t3")));
        }
        if (method == QLatin1String("note.update")) {
            const QString noteId = params.value(QStringLiteral("noteId")).toString();
            if (noteId == QLatin1String("n404")) {
                return errorReply(id, QStringLiteral("not_found"), QStringLiteral("post-it não encontrado"));
            }
            QJsonObject note = noteObject(noteId, QStringLiteral("s1"), QStringLiteral("Primeiro"), {});
            if (params.contains(QStringLiteral("assignee"))) {
                note.insert(QStringLiteral("assignee"), params.value(QStringLiteral("assignee")));
            }
            return resultReply(id, note);
        }
        if (method == QLatin1String("note.done")) {
            if (params.value(QStringLiteral("noteId")).toString() == QLatin1String("n9")) {
                return errorReply(id, QStringLiteral("forbidden"), QStringLiteral("fora do seu quadro"));
            }
            return resultReply(id, {{QStringLiteral("undoToken"), QStringLiteral("u1")}});
        }
        if (method == QLatin1String("activity.list")) {
            return resultReply(id, {{QStringLiteral("activities"),
                                     QJsonArray {activityObject(QStringLiteral("a1"), QStringLiteral("Revisar diff"), false),
                                                 activityObject(QStringLiteral("a2"), QStringLiteral("Testar MCP"), true)}}});
        }
        if (method == QLatin1String("activity.create")) {
            return resultReply(id, activityObject(QStringLiteral("a5"), params.value(QStringLiteral("text")).toString(),
                                                  params.value(QStringLiteral("current")).toBool()));
        }
        if (method == QLatin1String("activity.start")) {
            const QString activityId = params.value(QStringLiteral("activityId")).toString();
            if (activityId == QLatin1String("a9")) {
                return errorReply(id, QStringLiteral("forbidden"), QStringLiteral("atividade de outro terminal"));
            }
            return resultReply(id, activityObject(activityId, QStringLiteral("Testar MCP"), true));
        }
        if (method == QLatin1String("activity.done")) {
            if (params.value(QStringLiteral("activityId")).toString() == QLatin1String("a9")) {
                return errorReply(id, QStringLiteral("forbidden"), QStringLiteral("atividade de outro terminal"));
            }
            return resultReply(id, {{QStringLiteral("undoToken"), QStringLiteral("u2")}});
        }
        if (method == QLatin1String("worktree.list")) {
            return resultReply(id, {{QStringLiteral("worktrees"),
                                     QJsonArray {worktreeObject(QStringLiteral("t3"), QStringLiteral("/wt/a"), QString()),
                                                 worktreeObject(QStringLiteral("t7"), QStringLiteral("/wt/b"), QStringLiteral("main"))}}});
        }
        if (method == QLatin1String("worktree.set")) {
            if (params.value(QStringLiteral("path")).toString() == QDir::rootPath() + QStringLiteral("nao-git")) {
                return errorReply(id, QStringLiteral("bad_request"), QStringLiteral("não é um repositório git"));
            }
            return resultReply(id, {{QStringLiteral("worktrees"),
                                     QJsonArray {worktreeObject(QStringLiteral("t3"), params.value(QStringLiteral("path")).toString(),
                                                                params.value(QStringLiteral("base")).toString())}}});
        }
        if (method == QLatin1String("worktree.clear")) {
            return resultReply(id, {{QStringLiteral("worktrees"), QJsonArray()}});
        }
        if (method == QLatin1String("terminal.create")) {
            protocol::Terminal created;
            created.id = QStringLiteral("t20");
            created.spaceId = params.value(QStringLiteral("spaceId")).toString();
            created.name = params.value(QStringLiteral("name")).toString();
            return resultReply(id, protocol::toJson(created));
        }
        if (method == QLatin1String("agent.start") || method == QLatin1String("agent.stop")
            || method == QLatin1String("agent.clear")) {
            const QString terminalId = params.value(QStringLiteral("terminalId")).toString();
            if (terminalId == QLatin1String("t3")) {
                return errorReply(id, QStringLiteral("forbidden"), QStringLiteral("só o manager do space pode fazer isso"));
            }
            if (method != QLatin1String("agent.start") && terminalId == QLatin1String("t7")) {
                return errorReply(id, QStringLiteral("agent_busy"), QStringLiteral("o agente está trabalhando"));
            }
            if (method != QLatin1String("agent.start") && terminalId == QLatin1String("t12")) {
                return errorReply(id, QStringLiteral("agent_blocked"), QStringLiteral("agente aguardando confirmação"));
            }
            return resultReply(id, {});
        }
        if (method == QLatin1String("pr.list")) {
            if (refreshPending) {
                refreshPending = false;
                prs = withSyncedAt(prs, QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
            }
            const bool ownSpace = params.value(QStringLiteral("spaceId")).toString() == QLatin1String("s1");
            return resultReply(id, {{QStringLiteral("prs"), ownSpace ? prs : QJsonArray()}});
        }
        if (method == QLatin1String("pr.refresh")) {
            refreshPending = refreshAnswers;
            return resultReply(id, {});
        }
        if (method == QLatin1String("pr.add")) {
            const QString url = params.value(QStringLiteral("url")).toString();
            if (url == QLatin1String("not-a-pr")) {
                return errorReply(id, QStringLiteral("invalid_pr_ref"), QStringLiteral("referência inválida"));
            }
            if (url.contains(QLatin1String("pull/12"))) {
                return errorReply(id, QStringLiteral("already_tracked"), QStringLiteral("PR já acompanhado"));
            }
            const protocol::PullRequest added = pullRequest(QStringLiteral("p3"), QStringLiteral("t3"), QStringLiteral("acme/new-thing"), 5,
                                                            QStringLiteral("Add retry"));
            prs.append(protocol::toJson(added));
            return resultReply(id, protocol::toJson(added));
        }
        if (method == QLatin1String("pr.remove")) {
            const QString prId = params.value(QStringLiteral("prId")).toString();
            QJsonArray kept;
            for (const QJsonValue& value : prs) {
                if (value.toObject().value(QStringLiteral("id")).toString() != prId) {
                    kept.append(value);
                }
            }
            prs = kept;
            return resultReply(id, {});
        }
        return errorReply(id, QStringLiteral("bad_request"), QStringLiteral("método desconhecido"));
    }
};

QJsonObject request(qint64 id, const QString& method, const QJsonObject& params = {})
{
    return {{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
            {QStringLiteral("id"), id},
            {QStringLiteral("method"), method},
            {QStringLiteral("params"), params}};
}

QJsonObject toolCall(qint64 id, const QString& name, const QJsonObject& arguments)
{
    return request(id, QStringLiteral("tools/call"), {{QStringLiteral("name"), name}, {QStringLiteral("arguments"), arguments}});
}

struct Run {
    QList<QJsonObject> replies;
    bool stdoutIsJsonOnly = true;
    QByteArray stderrText;
    bool finished = false;

    QJsonObject replyFor(qint64 id) const
    {
        for (const QJsonObject& reply : replies) {
            if (reply.value(QStringLiteral("id")).toInteger(-1) == id) {
                return reply;
            }
        }
        return {};
    }
};

class TstMcp : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        QVERIFY(m_dir.isValid());
        m_socketPath = m_dir.filePath(QStringLiteral("belka.sock"));
        m_fake = std::make_unique<FakeServer>(m_socketPath);
    }

    void cleanup()
    {
        m_fake.reset();
        qputenv("BELKA_GH_PROGRAM", QByteArray());
    }

    void initializeNegotiatesVersionAndListsAllTools()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            request(1, QStringLiteral("initialize"), {{QStringLiteral("protocolVersion"), QStringLiteral("2025-03-26")}}),
            request(2, QStringLiteral("initialize"), {{QStringLiteral("protocolVersion"), QStringLiteral("1999-01-01")}}),
            request(3, QStringLiteral("tools/list")),
        }, kToken);
        QVERIFY(run.finished);
        QVERIFY(run.stdoutIsJsonOnly);

        const QJsonObject first = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QCOMPARE(first.value(QStringLiteral("protocolVersion")).toString(), QStringLiteral("2025-03-26"));
        QVERIFY(first.value(QStringLiteral("capabilities")).toObject().contains(QStringLiteral("tools")));
        QCOMPARE(first.value(QStringLiteral("serverInfo")).toObject().value(QStringLiteral("name")).toString(), QStringLiteral("belka"));
        const QString instructions = first.value(QStringLiteral("instructions")).toString();
        QVERIFY(instructions.contains(QStringLiteral("done_note")));
        QVERIFY(instructions.contains(QStringLiteral("read_note")));
        QVERIFY(instructions.contains(QStringLiteral("GitHub issue")));
        QVERIFY(instructions.contains(QStringLiteral("start_activity")));
        QVERIFY(instructions.contains(QStringLiteral("done_activity")));
        QVERIFY(instructions.contains(QStringLiteral("set_worktree")));
        QVERIFY(instructions.contains(QStringLiteral("clear_worktree")));
        QVERIFY(instructions.size() < 3100);
        for (const char* keyword : {"SendMessage", "FIM", "/clear", "list_agents", "read_agent", "prompt_agent", "open_agent",
                                    "stop_agent", "clear_agent", "dialog", "add_pr", "list_prs", "pr_failure"}) {
            QVERIFY2(instructions.contains(QString::fromUtf8(keyword)), keyword);
        }

        const QJsonObject second = run.replyFor(2).value(QStringLiteral("result")).toObject();
        QCOMPARE(second.value(QStringLiteral("protocolVersion")).toString(), QStringLiteral("2025-06-18"));

        QStringList names;
        const QJsonArray tools = run.replyFor(3).value(QStringLiteral("result")).toObject().value(QStringLiteral("tools")).toArray();
        for (const QJsonValue& value : tools) {
            QVERIFY(value.toObject().contains(QStringLiteral("inputSchema")));
            names.append(value.toObject().value(QStringLiteral("name")).toString());
        }
        QCOMPARE(names, (QStringList {QStringLiteral("list_notes"), QStringLiteral("add_note"), QStringLiteral("update_note"),
                                      QStringLiteral("read_note"), QStringLiteral("done_note"), QStringLiteral("assign_to_me"),
                                      QStringLiteral("list_activities"), QStringLiteral("add_activity"),
                                      QStringLiteral("start_activity"), QStringLiteral("done_activity"),
                                      QStringLiteral("set_worktree"), QStringLiteral("clear_worktree"),
                                      QStringLiteral("list_worktrees"), QStringLiteral("list_agents"),
                                      QStringLiteral("read_agent"), QStringLiteral("prompt_agent"),
                                      QStringLiteral("open_agent"), QStringLiteral("start_agent"),
                                      QStringLiteral("stop_agent"), QStringLiteral("clear_agent"),
                                      QStringLiteral("list_prs"), QStringLiteral("add_pr"), QStringLiteral("remove_pr"),
                                      QStringLiteral("pr_failure")}));
    }

    void listPrsShowsCiFailureNewCommentsAndReadyToMerge()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_prs"), {}),
        }, kToken);
        QCOMPARE(findRequest(QStringLiteral("pr.list")).value(QStringLiteral("params")).toObject()
                     .value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QStringList lines = resultText(result).split(QLatin1Char('\n'));
        QVERIFY(!lines.isEmpty());
        QVERIFY(lines.first().startsWith(QStringLiteral("Updated ")));
        lines.removeFirst();
        QCOMPARE(lines, (QStringList {
            QStringLiteral("[p1] acme/demo-app#12 · Add cache layer · CI: failing (tests) · review: changes_requested · 2 new comments · by t3"),
            QStringLiteral("    revisor on src/cache.cpp:42: Use a named constant here."),
            QStringLiteral("    octo: ") + QString(200, QLatin1Char('a')) + QStringLiteral("…"),
            QStringLiteral("[p2] octo/tools#3 · Fix typo · CI: passing · review: approved · ready to merge · by you"),
        }));
    }

    void listPrsAgeInSeconds()
    {
        m_fake->prs = withSyncedAt(m_fake->prs, QDateTime::currentDateTimeUtc().addSecs(-30).toString(Qt::ISODate));
        const Run run = runMcp(BELKA_MCP_PATH, {}, {toolCall(1, QStringLiteral("list_prs"), {})}, kToken);
        const QString first = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject()).split(QLatin1Char('\n')).first();
        const QRegularExpression pattern(QStringLiteral(
            "^Updated (\\d+) s ago\\. Belka checks every 1 to 5 minutes; pass refresh: true to check now\\.$"));
        const QRegularExpressionMatch match = pattern.match(first);
        QVERIFY2(match.hasMatch(), qPrintable(first));
        QVERIFY(match.captured(1).toInt() >= 30 && match.captured(1).toInt() < 40);
        QVERIFY(findRequest(QStringLiteral("pr.refresh")).isEmpty());
    }

    void listPrsAgeInMinutes()
    {
        m_fake->prs = withSyncedAt(m_fake->prs, QDateTime::currentDateTimeUtc().addSecs(-300).toString(Qt::ISODate));
        const Run run = runMcp(BELKA_MCP_PATH, {}, {toolCall(1, QStringLiteral("list_prs"), {})}, kToken);
        const QString first = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject()).split(QLatin1Char('\n')).first();
        const QRegularExpression pattern(QStringLiteral(
            "^Updated (\\d+) min ago\\. Belka checks every 1 to 5 minutes; pass refresh: true to check now\\.$"));
        const QRegularExpressionMatch match = pattern.match(first);
        QVERIFY2(match.hasMatch(), qPrintable(first));
        QCOMPARE(match.captured(1).toInt(), 5);
    }

    void listPrsWithoutSyncedAtSaysNotCheckedYet()
    {
        m_fake->prs = withSyncedAt(m_fake->prs, QString());
        const Run run = runMcp(BELKA_MCP_PATH, {}, {toolCall(1, QStringLiteral("list_prs"), {})}, kToken);
        const QStringList lines = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject()).split(QLatin1Char('\n'));
        QCOMPARE(lines.first(), QStringLiteral("Not checked yet; pass refresh: true to check now."));
        QVERIFY(lines.at(1).startsWith(QStringLiteral("[p1] ")));
    }

    void listPrsRefreshWaitsUntilSyncAdvances()
    {
        m_fake->prs = withSyncedAt(m_fake->prs, QDateTime::currentDateTimeUtc().addSecs(-300).toString(Qt::ISODate));
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_prs"), {{QStringLiteral("refresh"), true}}),
        }, kToken, {}, {{QStringLiteral("BELKA_MCP_REFRESH_POLL_MS"), QStringLiteral("50")},
                        {QStringLiteral("BELKA_MCP_REFRESH_TIMEOUT_MS"), QStringLiteral("5000")}});
        QCOMPARE(findRequest(QStringLiteral("pr.refresh")).value(QStringLiteral("params")).toObject()
                     .value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
        const QStringList lines = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject()).split(QLatin1Char('\n'));
        QVERIFY2(lines.first().startsWith(QStringLiteral("Updated 0 s ago.")) || lines.first().startsWith(QStringLiteral("Updated 1 s ago.")),
                 qPrintable(lines.first()));
        QVERIFY(lines.at(1).startsWith(QStringLiteral("[p1] ")));
    }

    void listPrsRefreshWithoutNewSyncSaysRefreshRequested()
    {
        m_fake->refreshAnswers = false;
        m_fake->prs = withSyncedAt(m_fake->prs, QDateTime::currentDateTimeUtc().addSecs(-300).toString(Qt::ISODate));
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_prs"), {{QStringLiteral("refresh"), true}}),
        }, kToken, {}, {{QStringLiteral("BELKA_MCP_REFRESH_POLL_MS"), QStringLiteral("50")},
                        {QStringLiteral("BELKA_MCP_REFRESH_TIMEOUT_MS"), QStringLiteral("300")}});
        QVERIFY(!findRequest(QStringLiteral("pr.refresh")).isEmpty());
        const QStringList lines = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject()).split(QLatin1Char('\n'));
        QCOMPARE(lines.first(), QStringLiteral("Refresh requested; GitHub has not answered yet. Call list_prs again in a moment."));
        QVERIFY(lines.at(1).startsWith(QStringLiteral("[p1] ")));
    }

    void listPrsEmptyTellsHowToRegister()
    {
        m_fake->prs = QJsonArray();
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_prs"), {}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("No open pull requests in this space. Register one with add_pr after you open it."));
    }

    void addPrSendsOwnSpaceAndUrlAndShowsLine()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("add_pr"), {{QStringLiteral("url"), QStringLiteral("https://github.com/acme/new-thing/pull/5")}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("pr.add")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
        QCOMPARE(params.value(QStringLiteral("url")).toString(), QStringLiteral("https://github.com/acme/new-thing/pull/5"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("PR registered: [p3] acme/new-thing#5 · Add retry · CI: none · review: none · by t3"));
    }

    void addPrShowsReadableErrors()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("add_pr"), {{QStringLiteral("url"), QStringLiteral("not-a-pr")}}),
            toolCall(2, QStringLiteral("add_pr"), {{QStringLiteral("url"), QStringLiteral("https://github.com/acme/demo-app/pull/12")}}),
        }, kToken);
        const QJsonObject invalid = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(invalid.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(invalid), QStringLiteral("Not a pull request reference. Use a GitHub URL or owner/repo#number."));
        const QJsonObject tracked = run.replyFor(2).value(QStringLiteral("result")).toObject();
        QVERIFY(tracked.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(tracked), QStringLiteral("This pull request is already tracked in your space."));
    }

    void removePrSendsIdAndConfirms()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("remove_pr"), {{QStringLiteral("id"), QStringLiteral("p1")}}),
        }, kToken);
        QCOMPARE(findRequest(QStringLiteral("pr.remove")).value(QStringLiteral("params")).toObject()
                     .value(QStringLiteral("prId")).toString(), QStringLiteral("p1"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("PR removed."));
    }

    void prFailureShowsEndOfFailedJobLogWithoutColumns()
    {
        if (!posixShell()) {
            QSKIP("the fake gh is a shell script");
        }
        m_fake->prs = QJsonArray {protocol::toJson(failingWithActions())};
        installFakeGh(kLogScript);
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("pr_failure"), {{QStringLiteral("id"), QStringLiteral("p4")}, {QStringLiteral("lines"), 20}}),
            toolCall(2, QStringLiteral("pr_failure"), {{QStringLiteral("id"), QStringLiteral("p4")}}),
        }, kToken);

        QStringList expected {QStringLiteral("== tests (job 555) ==")};
        for (int i = 101; i <= 120; ++i) {
            expected.append(QStringLiteral("log 555 %1").arg(i));
        }
        const QJsonObject first = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!first.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(first).split(QLatin1Char('\n')), expected);

        const QStringList defaultLines = resultText(run.replyFor(2).value(QStringLiteral("result")).toObject()).split(QLatin1Char('\n'));
        QCOMPARE(static_cast<int>(defaultLines.size()), 81);
        QCOMPARE(defaultLines.at(1), QStringLiteral("log 555 41"));
        QCOMPARE(defaultLines.last(), QStringLiteral("log 555 120"));

        const QString call = QStringLiteral("run view --job 555 --log-failed -R acme/demo-app");
        QCOMPARE(readCalls(), (QStringList {call, call}));
    }

    void prFailureKeepsOtherLogsWhenOneJobIsEmptyOrFails()
    {
        if (!posixShell()) {
            QSKIP("the fake gh is a shell script");
        }
        protocol::PullRequest pr = failingWithActions();
        pr.checkList.clear();
        for (int job = 101; job <= 106; ++job) {
            pr.checkList.append(protocol::PullRequestCheck {QStringLiteral("job%1").arg(job), QStringLiteral("failure"),
                QStringLiteral("https://github.com/acme/demo-app/actions/runs/77/job/%1").arg(job), {}});
        }
        m_fake->prs = QJsonArray {protocol::toJson(pr)};
        installFakeGh(QByteArrayLiteral(
            "case \"$4\" in\n"
            "  101) exit 0 ;;\n"
            "  102) echo 'HTTP 410' >&2; exit 1 ;;\n"
            "esac\n"
            "printf 'build\\tRun tests\\t2026-12-20T10:00:00.0000000Z boom %s\\n' \"$4\"\n"));
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("pr_failure"), {{QStringLiteral("id"), QStringLiteral("p4")}}),
        }, kToken);

        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        const QString text = resultText(result);
        for (int job = 103; job <= 105; ++job) {
            QVERIFY2(text.contains(QStringLiteral("== job%1 (job %1) ==\nboom %1").arg(job)), qPrintable(text));
        }
        QVERIFY(text.contains(QStringLiteral("job102 (job 102): gh failed with exit code 1: HTTP 410")));
        QVERIFY(text.contains(QStringLiteral("job101 (job 101): no failed step in the log")));
        QVERIFY(text.contains(QStringLiteral("Not fetched")));
        QVERIFY(text.contains(QStringLiteral("job106 (job 106)")));
        QCOMPARE(static_cast<int>(readCalls().filter(QStringLiteral("--job 10")).size()), 5);
    }

    void prFailureWithoutFailingChecksSaysSo()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("pr_failure"), {{QStringLiteral("id"), QStringLiteral("p2")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("No failing checks in octo/tools#3."));
    }

    void prFailureNamesFailingCheckWithoutActionsLog()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("pr_failure"), {{QStringLiteral("id"), QStringLiteral("p1")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("tests: log not available from GitHub Actions"));
    }

    void prFailureUnknownIdIsError()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("pr_failure"), {{QStringLiteral("id"), QStringLiteral("p9")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("PR not found: p9"));
    }

    void prFailureGhExitCodeIsShortError()
    {
        if (!posixShell()) {
            QSKIP("the fake gh is a shell script");
        }
        m_fake->prs = QJsonArray {protocol::toJson(failingWithActions())};
        installFakeGh(QByteArrayLiteral("echo 'error: run not found' >&2\necho 'HTTP 404' >&2\nexit 1\n"));
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("pr_failure"), {{QStringLiteral("id"), QStringLiteral("p4")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("gh failed with exit code 1: HTTP 404"));
    }

    void prFailureMissingGhIsShortError()
    {
        qputenv("BELKA_GH_PROGRAM", m_dir.filePath(QStringLiteral("no-such-gh")).toUtf8());
        m_fake->prs = QJsonArray {protocol::toJson(failingWithActions())};
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("pr_failure"), {{QStringLiteral("id"), QStringLiteral("p4")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QVERIFY(resultText(result).startsWith(QStringLiteral("could not run gh: ")));
        QVERIFY(resultText(result).size() < 200);
    }

    void listAgentsShowsOnlyOwnSpaceAndMarksSelf()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_agents"), {}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result).split(QLatin1Char('\n')), (QStringList {
            QStringLiteral("[t3] agent-belka-worker1 (you) · ocioso · claude · alive"),
            QStringLiteral("[t7] agent-belka-worker2 · trabalhando · — · alive"),
            QStringLiteral("[t12] agent-belka-bloqueado · bloqueado · claude · stopped"),
            QStringLiteral("[t30] agent-belka-manager (manager) · ocioso · claude · alive"),
            QStringLiteral("[t40] agent-belka-confianca · bloqueado (confiar na pasta) · claude · alive"),
        }));
    }

    void startAgentReportsFolderTrust()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("start_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-confianca")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        const QString text = resultText(result);
        QVERIFY(text.contains(QStringLiteral("asking whether to trust the folder")));
        QVERIFY(text.contains(QStringLiteral("Trust button")));
    }

    void readAgentReadsScreenAndClampsLines()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("read_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker2")},
                                                      {QStringLiteral("lines"), 500}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("terminal.read")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("terminalId")).toString(), QStringLiteral("t7"));
        QCOMPARE(params.value(QStringLiteral("lines")).toInt(), 200);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("linha A\nlinha B"));
    }

    void promptAgentWritesTextToAgent()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("prompt_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker2")},
                                                        {QStringLiteral("text"), QStringLiteral("Continue")}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("agent.prompt")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("terminalId")).toString(), QStringLiteral("t7"));
        QCOMPARE(params.value(QStringLiteral("text")).toString(), QStringLiteral("Continue"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Text sent to agent-belka-worker2."));
    }

    void promptAgentBlockedExplainsPermissionDialog()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("prompt_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-bloqueado")},
                                                        {QStringLiteral("text"), QStringLiteral("1")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QVERIFY(resultText(result).contains(QStringLiteral("permission dialog")));
    }

    void openAgentCreatesTerminalInOwnSpace()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("open_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker3")}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("terminal.create")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
        QCOMPARE(params.value(QStringLiteral("name")).toString(), QStringLiteral("agent-belka-worker3"));
        QVERIFY(!params.contains(QStringLiteral("command")));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Agent opened: agent-belka-worker3."));
    }

    void openAgentResolvesRelativeCwdAgainstAgentFolder()
    {
        const QString folder = QDir(m_dir.path()).canonicalPath();
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("open_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker3")},
                                                       {QStringLiteral("cwd"), QStringLiteral("wt/relativa")}}),
        }, kToken, m_dir.path());
        const QJsonObject params = findRequest(QStringLiteral("terminal.create")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("cwd")).toString(), folder + QStringLiteral("/wt/relativa"));
    }

    void agentToolsAcceptTerminalId()
    {
        runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("read_agent"), {{QStringLiteral("name"), QStringLiteral("t7")}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("terminal.read")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("terminalId")).toString(), QStringLiteral("t7"));
    }

    void openAgentRefusesDuplicateNameWithoutCreating()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("open_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker2")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("A terminal named agent-belka-worker2 already exists in this space."));
        QVERIFY(findRequest(QStringLiteral("terminal.create")).isEmpty());
    }

    void managerToolsSendTheirMethodsAndShowServerRefusals()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("start_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker2")}}),
            toolCall(2, QStringLiteral("stop_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker2")}}),
            toolCall(3, QStringLiteral("clear_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-bloqueado")}}),
            toolCall(4, QStringLiteral("start_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker1")}}),
        }, kToken);
        const QJsonObject started = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!started.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(started), QStringLiteral("Agent started: agent-belka-worker2."));
        const QJsonObject params = findRequest(QStringLiteral("agent.start")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("terminalId")).toString(), QStringLiteral("t7"));

        QCOMPARE(resultText(run.replyFor(2).value(QStringLiteral("result")).toObject()),
                 QStringLiteral("The agent is working: wait for it to finish."));
        QVERIFY(resultText(run.replyFor(3).value(QStringLiteral("result")).toObject()).contains(QStringLiteral("permission dialog")));
        QCOMPARE(resultText(run.replyFor(4).value(QStringLiteral("result")).toObject()),
                 QStringLiteral("só o manager do space pode fazer isso"));
    }

    void startAgentForwardsCommandToServer()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("start_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker2")},
                                                       {QStringLiteral("command"), QStringLiteral("claude --model haiku")}}),
            toolCall(2, QStringLiteral("start_agent"), {{QStringLiteral("name"), QStringLiteral("agent-belka-worker1")}}),
        }, kToken);
        QCOMPARE(resultText(run.replyFor(1).value(QStringLiteral("result")).toObject()),
                 QStringLiteral("Agent started: agent-belka-worker2."));
        const QJsonObject withCommand = findRequest(QStringLiteral("agent.start")).value(QStringLiteral("params")).toObject();
        QCOMPARE(withCommand.value(QStringLiteral("command")).toString(), QStringLiteral("claude --model haiku"));
        QCOMPARE(resultText(run.replyFor(2).value(QStringLiteral("result")).toObject()),
                 QStringLiteral("só o manager do space pode fazer isso"));
    }

    void agentOfAnotherSpaceIsNotFoundAndNotContacted()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("read_agent"), {{QStringLiteral("name"), QStringLiteral("agent-outro")}}),
            toolCall(2, QStringLiteral("prompt_agent"), {{QStringLiteral("name"), QStringLiteral("agent-outro")},
                                                        {QStringLiteral("text"), QStringLiteral("oi")}}),
        }, kToken);
        for (qint64 id : {1, 2}) {
            const QJsonObject result = run.replyFor(id).value(QStringLiteral("result")).toObject();
            QVERIFY(result.value(QStringLiteral("isError")).toBool());
            QCOMPARE(resultText(result), QStringLiteral("Agent not found in this space: agent-outro"));
        }
        QVERIFY(findRequest(QStringLiteral("terminal.read")).isEmpty());
        QVERIFY(findRequest(QStringLiteral("agent.prompt")).isEmpty());
    }

    void listActivitiesFormatsOneLinePerActivity()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_activities"), {}),
        }, kToken);
        QCOMPARE(findRequest(QStringLiteral("activity.list")).value(QStringLiteral("params")).toObject()
                     .value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result).split(QLatin1Char('\n')), (QStringList {
            QStringLiteral("[a1] Revisar diff · 5 min ago"),
            QStringLiteral("[a2] Testar MCP · current · 5 min ago"),
        }));
    }

    void addActivityUsesOwnTerminalAndCurrentFlag()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("add_activity"), {{QStringLiteral("text"), QStringLiteral("Escrever testes")},
                                                        {QStringLiteral("current"), true}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("activity.create")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("terminalId")).toString(), QStringLiteral("t3"));
        QCOMPARE(params.value(QStringLiteral("text")).toString(), QStringLiteral("Escrever testes"));
        QVERIFY(params.value(QStringLiteral("current")).toBool());
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Activity created: [a5] Escrever testes · current · 5 min ago"));
    }

    void addActivityRequiresText()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("add_activity"), {{QStringLiteral("text"), QStringLiteral("  ")}}),
        }, kToken);
        QVERIFY(findRequest(QStringLiteral("activity.create")).isEmpty());
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("text is required"));
    }

    void startActivitySendsStartAndShowsCurrent()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("start_activity"), {{QStringLiteral("id"), QStringLiteral("a1")}}),
        }, kToken);
        QCOMPARE(findRequest(QStringLiteral("activity.start")).value(QStringLiteral("params")).toObject()
                     .value(QStringLiteral("activityId")).toString(), QStringLiteral("a1"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Activity in progress: [a1] Testar MCP · current · 5 min ago"));
    }

    void doneActivitySendsDone()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("done_activity"), {{QStringLiteral("id"), QStringLiteral("a1")}}),
        }, kToken);
        QCOMPARE(findRequest(QStringLiteral("activity.done")).value(QStringLiteral("params")).toObject()
                     .value(QStringLiteral("activityId")).toString(), QStringLiteral("a1"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Activity a1 done and removed from the list."));
    }

    void activityOfAnotherTerminalIsForbiddenInReadableWords()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("start_activity"), {{QStringLiteral("id"), QStringLiteral("a9")}}),
            toolCall(2, QStringLiteral("done_activity"), {{QStringLiteral("id"), QStringLiteral("a9")}}),
        }, kToken);
        for (qint64 id : {1, 2}) {
            const QJsonObject result = run.replyFor(id).value(QStringLiteral("result")).toObject();
            QVERIFY(result.value(QStringLiteral("isError")).toBool());
            QVERIFY(resultText(result).startsWith(QStringLiteral("This activity is not in your list")));
        }
    }

    void addNoteCreatesInSpaceBoard()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("add_note"), {{QStringLiteral("title"), QStringLiteral("Revisar X")},
                                                    {QStringLiteral("tags"), QJsonArray {QStringLiteral("bug")}}}),
        }, kToken);
        const QJsonObject create = findRequest(QStringLiteral("note.create"));
        QCOMPARE(create.value(QStringLiteral("params")).toObject().value(QStringLiteral("boardId")).toString(), QStringLiteral("s1"));
        QCOMPARE(create.value(QStringLiteral("params")).toObject().value(QStringLiteral("title")).toString(), QStringLiteral("Revisar X"));

        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Note created: [n5] Revisar X · bug · assignee: nobody · author: agent-belka-worker1 (you)"));
    }

    void addNoteToGeneralBoard()
    {
        runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("add_note"), {{QStringLiteral("title"), QStringLiteral("Ideia")},
                                                    {QStringLiteral("board"), QStringLiteral("general")}}),
        }, kToken);
        const QJsonObject create = findRequest(QStringLiteral("note.create"));
        QCOMPARE(create.value(QStringLiteral("params")).toObject().value(QStringLiteral("boardId")).toString(), QStringLiteral("general"));
    }

    void listNotesFiltersByTag()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_notes"), {{QStringLiteral("tag"), QStringLiteral("bug")}}),
        }, kToken);
        const QString text = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject());
        QCOMPARE(text, QStringLiteral("[n1] Primeiro · bug · assignee: nobody · author: user · has text"));
    }

    void readNoteReturnsLineLinksAndBodyUntouched()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("read_note"), {{QStringLiteral("id"), QStringLiteral("n1")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result),
                 QStringLiteral("[n1] Primeiro · bug · assignee: nobody · author: user · has text\n"
                                "Links:\n- docs/plano.md\n- https://github.com/acme/demo-app/pull/1\n\n")
                     + kNoteBody);
    }

    void readNoteWithoutBodySaysSo()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("read_note"), {{QStringLiteral("id"), QStringLiteral("n2")}}),
        }, kToken);
        QCOMPARE(resultText(run.replyFor(1).value(QStringLiteral("result")).toObject()),
                 QStringLiteral("[n2] Segundo · no tags · assignee: agent-belka-worker1 (you) · author: agent-belka-worker2\n\nNo body."));
    }

    void readNoteReadsGeneralBoard()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("read_note"), {{QStringLiteral("id"), QStringLiteral("n1")},
                                                     {QStringLiteral("board"), QStringLiteral("general")}}),
        }, kToken);
        QVERIFY(!run.replyFor(1).value(QStringLiteral("result")).toObject().value(QStringLiteral("isError")).toBool());
        QCOMPARE(findRequest(QStringLiteral("note.list")).value(QStringLiteral("params")).toObject()
                     .value(QStringLiteral("boardId")).toString(), QStringLiteral("general"));
    }

    void readNoteRejectsMissingAndUnknownId()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("read_note"), {}),
            toolCall(2, QStringLiteral("read_note"), {{QStringLiteral("id"), QStringLiteral("n99")}}),
        }, kToken);
        const QJsonObject missing = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(missing.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(missing), QStringLiteral("id is required"));
        const QJsonObject unknown = run.replyFor(2).value(QStringLiteral("result")).toObject();
        QVERIFY(unknown.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(unknown), QStringLiteral("Note n99 is not on this board. It may have been marked done, "
                                                     "or be on the other board (`board`: space or general)."));
    }

    void readNoteRefusesLockedNote()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("read_note"), {{QStringLiteral("id"), QStringLiteral("q4")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("[q4] locked by the person · queue: 3"));
    }

    void listNotesShowsTerminalNamesAndYou()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_notes"), {}),
        }, kToken);
        const QStringList lines = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject()).split(QLatin1Char('\n'));
        QCOMPARE(lines, (QStringList {
            QStringLiteral("[q1] Próximo · queue: 1 · no tags · assignee: nobody · author: user"),
            QStringLiteral("[q2] Depois · queue: 2 · feature · assignee: nobody · author: user"),
            QStringLiteral("[q4] locked by the person · queue: 3"),
            QStringLiteral("[n1] Primeiro · bug · assignee: nobody · author: user · has text"),
            QStringLiteral("[n2] Segundo · no tags · assignee: agent-belka-worker1 (you) · author: agent-belka-worker2"),
            QStringLiteral("[n3] Orfão · no tags · assignee: t9 · author: user"),
            QStringLiteral("[n4] locked by the person"),
        }));
    }

    void listNotesWithTagHidesLockedNotes()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_notes"), {{QStringLiteral("tag"), QStringLiteral("feature")}}),
        }, kToken);
        const QString text = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject());
        QCOMPARE(text, QStringLiteral("[q2] Depois · queue: 2 · feature · assignee: nobody · author: user"));
    }

    void instructionsExplainLockedNotes()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            request(1, QStringLiteral("initialize"), {{QStringLiteral("protocolVersion"), QStringLiteral("2025-06-18")}}),
            request(2, QStringLiteral("tools/list")),
        }, kToken);
        const QString instructions = run.replyFor(1).value(QStringLiteral("result")).toObject()
                                         .value(QStringLiteral("instructions")).toString();
        QVERIFY(instructions.contains(QStringLiteral("locked by the person")));
        QVERIFY(instructions.contains(QStringLiteral("cannot read or change")));
        QVERIFY(instructions.contains(QStringLiteral("stop and tell the person")));
        const QJsonArray tools = run.replyFor(2).value(QStringLiteral("result")).toObject()
                                     .value(QStringLiteral("tools")).toArray();
        for (const QJsonValue& value : tools) {
            if (value.toObject().value(QStringLiteral("name")).toString() == QLatin1String("list_notes")) {
                QVERIFY(value.toObject().value(QStringLiteral("description")).toString().contains(QStringLiteral("locked by the person")));
            }
        }
    }

    void listNotesOutsideQueueHasNoFila()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_notes"), {{QStringLiteral("tag"), QStringLiteral("bug")}}),
        }, kToken);
        const QString text = resultText(run.replyFor(1).value(QStringLiteral("result")).toObject());
        QVERIFY(!text.contains(QStringLiteral("queue")));
    }

    void instructionsExplainQueueIsSetByPerson()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            request(1, QStringLiteral("initialize"), {{QStringLiteral("protocolVersion"), QStringLiteral("2025-06-18")}}),
        }, kToken);
        const QString instructions = run.replyFor(1).value(QStringLiteral("result")).toObject()
                                         .value(QStringLiteral("instructions")).toString();
        QVERIFY(instructions.contains(QStringLiteral("queue: N")));
        QVERIFY(instructions.contains(QStringLiteral("queue: 1")));
        QVERIFY(instructions.contains(QStringLiteral("only the person changes the queue")));
    }

    void doneNoteSendsNoteDone()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("done_note"), {{QStringLiteral("id"), QStringLiteral("n1")}}),
        }, kToken);
        QCOMPARE(findRequest(QStringLiteral("note.done")).value(QStringLiteral("params")).toObject().value(QStringLiteral("noteId")).toString(),
                 QStringLiteral("n1"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QVERIFY(resultText(result).contains(QStringLiteral("removed from the board")));
    }

    void serverErrorBecomesToolError()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("done_note"), {{QStringLiteral("id"), QStringLiteral("n9")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("fora do seu quadro"));
    }

    void assignToMeUsesTerminalIdentity()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("assign_to_me"), {{QStringLiteral("id"), QStringLiteral("n2")}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("note.update")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("noteId")).toString(), QStringLiteral("n2"));
        QCOMPARE(params.value(QStringLiteral("assignee")).toString(), QStringLiteral("t3"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Note n2 is yours now (agent-belka-worker1)."));
    }

    void withoutTokenToolCallsFailWithoutIdentifying()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            request(1, QStringLiteral("initialize")),
            toolCall(2, QStringLiteral("list_notes"), {}),
        }, QString());
        QVERIFY(m_fake->requests.isEmpty());
        QVERIFY(run.replyFor(1).contains(QStringLiteral("result")));
        const QJsonObject result = run.replyFor(2).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("The Belka MCP only works inside a Belka terminal."));
    }

    void refusedTokenFailsToolCalls()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_notes"), {}),
        }, QStringLiteral("errado"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("The Belka MCP only works inside a Belka terminal."));
    }

    void missingTokenWarnsInEnglish()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {}, {});
        QCOMPARE(QString::fromUtf8(run.stderrText).trimmed(),
                 QStringLiteral("BELKA_TERMINAL_TOKEN missing: the Belka MCP only works inside a Belka terminal."));
    }

    void unknownMethodReturnsMethodNotFound()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            request(7, QStringLiteral("resources/list")),
        }, kToken);
        QCOMPARE(run.replyFor(7).value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(), -32601);
    }

    void unknownBoardIsRejected()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_notes"), {{QStringLiteral("board"), QStringLiteral("outro")}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QVERIFY(findRequest(QStringLiteral("note.list")).isEmpty());
    }

    void belkaIdeMcpDispatchesToBelkaMcp()
    {
        const Run run = runMcp(BELKA_IDE_PATH, {QStringLiteral("mcp")}, {
            request(1, QStringLiteral("initialize")),
        }, QString());
        QVERIFY(run.finished);
        QVERIFY(run.stdoutIsJsonOnly);
        QCOMPARE(run.replyFor(1).value(QStringLiteral("result")).toObject()
                     .value(QStringLiteral("serverInfo")).toObject().value(QStringLiteral("name")).toString(),
                 QStringLiteral("belka"));
    }

    void setWorktreeSendsOwnTerminalAndBase()
    {
        const QString nova = QDir::rootPath() + QStringLiteral("wt/nova");
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("set_worktree"), {{QStringLiteral("path"), nova},
                                                        {QStringLiteral("base"), QStringLiteral("main")}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("worktree.set")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("terminalId")).toString(), QStringLiteral("t3"));
        QCOMPARE(params.value(QStringLiteral("path")).toString(), nova);
        QCOMPARE(params.value(QStringLiteral("base")).toString(), QStringLiteral("main"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Worktree set: %1 · base: main").arg(nova));
    }

    void setWorktreeResolvesRelativePathAgainstAgentFolder()
    {
        const QString folder = QDir(m_dir.path()).canonicalPath();
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("set_worktree"), {{QStringLiteral("path"), QStringLiteral("wt/relativa")}}),
        }, kToken, m_dir.path());
        const QJsonObject params = findRequest(QStringLiteral("worktree.set")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("path")).toString(), folder + QStringLiteral("/wt/relativa"));
        QCOMPARE(params.value(QStringLiteral("base")).toString(), QString());
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QCOMPARE(resultText(result), QStringLiteral("Worktree set: %1/wt/relativa · base: automatic").arg(folder));
    }

    void setWorktreeNotGitBecomesReadableError()
    {
        const QString naoGit = QDir::rootPath() + QStringLiteral("nao-git");
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("set_worktree"), {{QStringLiteral("path"), naoGit}}),
        }, kToken);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("This folder is not a git repository: %1").arg(naoGit));
    }

    void setWorktreeRequiresPath()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("set_worktree"), {{QStringLiteral("path"), QStringLiteral("  ")}}),
        }, kToken);
        QVERIFY(findRequest(QStringLiteral("worktree.set")).isEmpty());
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("path is required"));
    }

    void clearWorktreeSendsOwnTerminalAndPath()
    {
        const QString wtA = QDir::rootPath() + QStringLiteral("wt/a");
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("clear_worktree"), {{QStringLiteral("path"), wtA}}),
        }, kToken);
        const QJsonObject params = findRequest(QStringLiteral("worktree.clear")).value(QStringLiteral("params")).toObject();
        QCOMPARE(params.value(QStringLiteral("terminalId")).toString(), QStringLiteral("t3"));
        QCOMPARE(params.value(QStringLiteral("path")).toString(), wtA);
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("Worktree removed from review: %1.").arg(wtA));
    }

    void listWorktreesShowsOnlyOwnTerminal()
    {
        const Run run = runMcp(BELKA_MCP_PATH, {}, {
            toolCall(1, QStringLiteral("list_worktrees"), {}),
        }, kToken);
        QCOMPARE(findRequest(QStringLiteral("worktree.list")).value(QStringLiteral("params")).toObject()
                     .value(QStringLiteral("spaceId")).toString(), QStringLiteral("s1"));
        const QJsonObject result = run.replyFor(1).value(QStringLiteral("result")).toObject();
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(resultText(result), QStringLiteral("/wt/a · base: automatic"));
    }

private:
    QTemporaryDir m_dir;
    QString m_socketPath;
    std::unique_ptr<FakeServer> m_fake;

    QJsonObject findRequest(const QString& method) const
    {
        for (const QJsonObject& request : m_fake->requests) {
            if (request.value(QStringLiteral("method")).toString() == method) {
                return request;
            }
        }
        return {};
    }

    static QString resultText(const QJsonObject& result)
    {
        return result.value(QStringLiteral("content")).toArray().at(0).toObject().value(QStringLiteral("text")).toString();
    }

    static bool posixShell()
    {
#ifdef Q_OS_WIN
        return false;
#else
        return true;
#endif
    }

    void installFakeGh(const QByteArray& body)
    {
        const QString script = m_dir.filePath(QStringLiteral("fake-gh"));
        QFile file(script);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray calls = m_dir.filePath(QStringLiteral("gh-calls.txt")).toUtf8();
        file.write("#!/bin/sh\necho \"$*\" >> '" + calls + "'\n" + body);
        file.close();
        QVERIFY(QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("BELKA_GH_PROGRAM", script.toUtf8());
    }

    QStringList readCalls() const
    {
        QFile file(m_dir.filePath(QStringLiteral("gh-calls.txt")));
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        return QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    }

    Run runMcp(const QString& program, const QStringList& arguments, const QList<QJsonObject>& messages,
               const QString& token, const QString& workingDir = {}, const QHash<QString, QString>& extraEnv = {})
    {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("BELKA_SOCKET_PATH"), m_socketPath);
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        for (auto it = extraEnv.cbegin(); it != extraEnv.cend(); ++it) {
            env.insert(it.key(), it.value());
        }
        if (token.isEmpty()) {
            env.remove(QStringLiteral("BELKA_TERMINAL_TOKEN"));
        } else {
            env.insert(QStringLiteral("BELKA_TERMINAL_TOKEN"), token);
        }

        QProcess process;
        process.setProcessEnvironment(env);
        if (!workingDir.isEmpty()) {
            process.setWorkingDirectory(workingDir);
        }
        process.start(program, arguments);
        if (!process.waitForStarted()) {
            return {};
        }
        for (const QJsonObject& message : messages) {
            process.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
        }
        process.closeWriteChannel();

        QSignalSpy finished(&process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished));
        Run run;
        run.finished = finished.wait(10000);
        run.stderrText = process.readAllStandardError();
        for (const QByteArray& line : process.readAllStandardOutput().split('\n')) {
            if (line.trimmed().isEmpty()) {
                continue;
            }
            QJsonParseError error;
            const QJsonDocument document = QJsonDocument::fromJson(line, &error);
            if (error.error != QJsonParseError::NoError || !document.isObject()) {
                run.stdoutIsJsonOnly = false;
                continue;
            }
            run.replies.append(document.object());
        }
        return run;
    }
};

}

QTEST_GUILESS_MAIN(TstMcp)
#include "tst_mcp.moc"
