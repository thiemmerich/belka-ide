#include "server/store.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

using belka::protocol::Space;
using belka::protocol::Terminal;
using belka::server::Store;
using belka::server::StoredTerminal;

class TstStore : public QObject {
    Q_OBJECT

private slots:
    void savesAndLoadsSpacesAndTerminals();
    void nextIdNeverRepeatsAfterReopen();
    void keepsWorktreePatternsAcrossReopen();
    void keepsNotesAndWriteGeneralPermissionAcrossReopen();
    void keepsActivitiesAcrossReopen();
    void migratesVersionOneNotesToQueuePositionZero();
    void keepsManagerFlagAcrossReopen();
    void migratesTerminalsWithoutManagerColumn();
    void migratesNotesWithoutDoneAtAsActive();
    void keepsDoneNotesAcrossReopen();
    void keepsPullRequestsSplitByStateAndReopened();
void keepsLockedNoteAcrossReopen();
void migratesNotesWithoutLockedAsUnlocked();
    void keepsOneRowPerReferenceInSpace();
    void deletesPullRequestsOfSpaceAndClearsTerminal();
    void keepsPullRequestHeadOid();
    void migratesPullRequestsWithoutHeadOid();
};

void TstStore::savesAndLoadsSpacesAndTerminals()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        Store store(dir.path());
        QVERIFY(store.isOpen());

        Space space;
        space.id = QStringLiteral("s1");
        space.name = QStringLiteral("demo");
        space.cwd = QStringLiteral("/tmp/demo");
        QVERIFY(store.saveSpace(space));

        StoredTerminal stored;
        stored.terminal.id = QStringLiteral("t1");
        stored.terminal.spaceId = QStringLiteral("s1");
        stored.terminal.name = QStringLiteral("claude");
        stored.terminal.cwd = QStringLiteral("/tmp/demo");
        stored.terminal.agent = QStringLiteral("claude");
        stored.terminal.agentSession = QStringLiteral("uuid-1");
        stored.terminal.order = 2;
        stored.command = {QStringLiteral("claude"), QStringLiteral("--verbose")};
        QVERIFY(store.saveTerminal(stored));
    }

    Store reopened(dir.path());
    QVERIFY(reopened.isOpen());

    const QList<Space> spaces = reopened.loadSpaces();
    QCOMPARE(spaces.size(), 1);
    QCOMPARE(spaces.first().name, QStringLiteral("demo"));

    const QList<StoredTerminal> terminals = reopened.loadTerminals();
    QCOMPARE(terminals.size(), 1);
    const Terminal& terminal = terminals.first().terminal;
    QCOMPARE(terminal.agentSession, QStringLiteral("uuid-1"));
    QCOMPARE(terminal.order, 2);
    QVERIFY(!terminal.alive);
    QCOMPARE(terminals.first().command, (QStringList {QStringLiteral("claude"), QStringLiteral("--verbose")}));

    QVERIFY(reopened.deleteSpace(QStringLiteral("s1")));
    QVERIFY(reopened.loadSpaces().isEmpty());
    QVERIFY(reopened.loadTerminals().isEmpty());
}

void TstStore::nextIdNeverRepeatsAfterReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        Store store(dir.path());
        QVERIFY(store.isOpen());
        QCOMPARE(store.nextId(QStringLiteral("s")), QStringLiteral("s1"));
        QCOMPARE(store.nextId(QStringLiteral("s")), QStringLiteral("s2"));
        QCOMPARE(store.nextId(QStringLiteral("t")), QStringLiteral("t1"));
    }
    Store reopened(dir.path());
    QVERIFY(reopened.isOpen());
    QCOMPARE(reopened.nextId(QStringLiteral("s")), QStringLiteral("s3"));
    QCOMPARE(reopened.nextId(QStringLiteral("t")), QStringLiteral("t2"));
}

void TstStore::keepsWorktreePatternsAcrossReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        Store store(dir.path());
        QVERIFY(store.isOpen());
        Space space;
        space.id = QStringLiteral("s1");
        space.name = QStringLiteral("demo");
        space.cwd = QStringLiteral("/tmp/demo");
        space.worktreePatterns = {QStringLiteral(".worktrees/*/*"), QStringLiteral("../demo-wt/*")};
        QVERIFY(store.saveSpace(space));
    }
    Store reopened(dir.path());
    QVERIFY(reopened.isOpen());
    const QList<Space> spaces = reopened.loadSpaces();
    QCOMPARE(spaces.size(), 1);
    QCOMPARE(spaces.first().worktreePatterns,
             (QStringList {QStringLiteral(".worktrees/*/*"), QStringLiteral("../demo-wt/*")}));
}

void TstStore::keepsNotesAndWriteGeneralPermissionAcrossReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        Store store(dir.path());
        QVERIFY(store.isOpen());
        StoredTerminal stored;
        stored.terminal.id = QStringLiteral("t1");
        stored.terminal.spaceId = QStringLiteral("s1");
        stored.terminal.name = QStringLiteral("manager");
        stored.terminal.cwd = QStringLiteral("/tmp/demo");
        stored.terminal.canWriteGeneral = true;
        QVERIFY(store.saveTerminal(stored));

        belka::protocol::Note note;
        note.id = QStringLiteral("n1");
        note.boardId = QStringLiteral("general");
        note.title = QStringLiteral("ideia");
        note.tags = {QStringLiteral("feature")};
        note.links = {QStringLiteral("docs/plano-v3.md")};
        note.author = QStringLiteral("user");
        note.x = 30;
        note.y = 60;
        note.createdAt = QStringLiteral("2026-12-16T10:00:00.000Z");
        note.updatedAt = note.createdAt;
        QVERIFY(store.saveNote(note));
    }
    Store reopened(dir.path());
    QVERIFY(reopened.isOpen());
    QVERIFY(reopened.loadTerminals().first().terminal.canWriteGeneral);

    const QList<belka::protocol::Note> notes = reopened.loadNotes(QStringLiteral("general"));
    QCOMPARE(notes.size(), 1);
    QCOMPARE(notes.first().title, QStringLiteral("ideia"));
    QCOMPARE(notes.first().tags, (QStringList {QStringLiteral("feature")}));
    QCOMPARE(notes.first().links, (QStringList {QStringLiteral("docs/plano-v3.md")}));
    QCOMPARE(notes.first().x, 30);
    QVERIFY(reopened.loadNotes(QStringLiteral("s1")).isEmpty());

    QVERIFY(reopened.deleteNote(QStringLiteral("n1")));
    QVERIFY(!reopened.loadNote(QStringLiteral("n1")).has_value());
}

void TstStore::keepsLockedNoteAcrossReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        Store store(dir.path());
        QVERIFY(store.isOpen());
        belka::protocol::Note note;
        note.id = QStringLiteral("n1");
        note.boardId = QStringLiteral("s1");
        note.title = QStringLiteral("segredo");
        note.author = QStringLiteral("user");
        note.createdAt = QStringLiteral("2026-12-22T10:00:00.000Z");
        note.updatedAt = note.createdAt;
        note.locked = true;
        QVERIFY(store.saveNote(note));
        note.id = QStringLiteral("n2");
        note.title = QStringLiteral("aberto");
        note.locked = false;
        QVERIFY(store.saveNote(note));
    }
    Store reopened(dir.path());
    QVERIFY(reopened.loadNote(QStringLiteral("n1"))->locked);
    QVERIFY(!reopened.loadNote(QStringLiteral("n2"))->locked);
}

void TstStore::migratesNotesWithoutLockedAsUnlocked()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString connection = QStringLiteral("schema-v3-without-locked");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(dir.path() + QStringLiteral("/belka.db"));
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO meta (key, value) VALUES ('schema_version', '3')")));
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE notes (id TEXT PRIMARY KEY, board_id TEXT NOT NULL, "
                                          "title TEXT NOT NULL, body TEXT NOT NULL, color TEXT NOT NULL, "
                                          "tags_json TEXT NOT NULL, author TEXT NOT NULL, assignee TEXT NOT NULL, "
                                          "links_json TEXT NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL, "
                                          "created_at TEXT NOT NULL, updated_at TEXT NOT NULL, "
                                          "queue_position INTEGER NOT NULL DEFAULT 0, done_at TEXT, done_by TEXT)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO notes VALUES ('n1', 's1', 'antiga', '', 'yellow', '[]', 'user', "
                                          "'', '[]', 10, 20, '2026-12-01T10:00:00.000Z', '2026-12-01T10:00:00.000Z', 0, "
                                          "NULL, NULL)")));
    }
    QSqlDatabase::removeDatabase(connection);

    Store store(dir.path());
    QVERIFY(store.isOpen());
    const std::optional<belka::protocol::Note> note = store.loadNote(QStringLiteral("n1"));
    QVERIFY(note.has_value());
    QCOMPARE(note->title, QStringLiteral("antiga"));
    QVERIFY(!note->locked);
}

void TstStore::keepsActivitiesAcrossReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        Store store(dir.path());
        QVERIFY(store.isOpen());
        belka::protocol::Activity first;
        first.id = QStringLiteral("a1");
        first.terminalId = QStringLiteral("t1");
        first.spaceId = QStringLiteral("s1");
        first.text = QStringLiteral("primeira");
        first.author = QStringLiteral("t1");
        first.current = true;
        first.createdAt = QStringLiteral("2026-12-16T10:00:00.000Z");
        first.updatedAt = first.createdAt;
        QVERIFY(store.saveActivity(first));

        belka::protocol::Activity second = first;
        second.id = QStringLiteral("a10");
        second.text = QStringLiteral("segunda");
        second.current = false;
        QVERIFY(store.saveActivity(second));

        second.id = QStringLiteral("a2");
        second.text = QStringLiteral("terceira");
        QVERIFY(store.saveActivity(second));
    }
    Store reopened(dir.path());
    QVERIFY(reopened.isOpen());

    const QList<belka::protocol::Activity> activities = reopened.loadActivities(QStringLiteral("s1"));
    QCOMPARE(activities.size(), 3);
    QCOMPARE(activities.at(0).id, QStringLiteral("a1"));
    QVERIFY(activities.at(0).current);
    QCOMPARE(activities.at(1).id, QStringLiteral("a2"));
    QCOMPARE(activities.at(2).id, QStringLiteral("a10"));
    QVERIFY(reopened.loadActivities(QStringLiteral("s2")).isEmpty());

    QVERIFY(reopened.deleteActivitiesOfTerminal(QStringLiteral("t1")));
    QVERIFY(reopened.loadActivities(QStringLiteral("s1")).isEmpty());
    QVERIFY(!reopened.loadActivity(QStringLiteral("a1")).has_value());
}

QTEST_GUILESS_MAIN(TstStore)

void TstStore::migratesVersionOneNotesToQueuePositionZero()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString connection = QStringLiteral("legacy-schema");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(dir.path() + QStringLiteral("/belka.db"));
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO meta (key, value) VALUES ('schema_version', '1')")));
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE notes (id TEXT PRIMARY KEY, board_id TEXT NOT NULL, "
                                          "title TEXT NOT NULL, body TEXT NOT NULL, color TEXT NOT NULL, "
                                          "tags_json TEXT NOT NULL, author TEXT NOT NULL, assignee TEXT NOT NULL, "
                                          "links_json TEXT NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL, "
                                          "created_at TEXT NOT NULL, updated_at TEXT NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO notes VALUES ('n1', 's1', 'antigo', '', 'yellow', '[]', 'user', "
                                          "'', '[]', 10, 20, '2026-12-01T10:00:00.000Z', '2026-12-01T10:00:00.000Z')")));
    }
    QSqlDatabase::removeDatabase(connection);

    Store store(dir.path());
    QVERIFY(store.isOpen());
    const std::optional<belka::protocol::Note> note = store.loadNote(QStringLiteral("n1"));
    QVERIFY(note.has_value());
    QCOMPARE(note->title, QStringLiteral("antigo"));
    QCOMPARE(note->queuePosition, 0);
}

void TstStore::keepsManagerFlagAcrossReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        Store store(dir.path());
        QVERIFY(store.isOpen());
        StoredTerminal stored;
        stored.terminal.id = QStringLiteral("t1");
        stored.terminal.spaceId = QStringLiteral("s1");
        stored.terminal.name = QStringLiteral("manager");
        stored.terminal.cwd = QStringLiteral("/tmp/demo");
        stored.terminal.manager = true;
        QVERIFY(store.saveTerminal(stored));
    }
    Store reopened(dir.path());
    QVERIFY(reopened.isOpen());
    QVERIFY(reopened.loadTerminals().first().terminal.manager);
}

void TstStore::migratesTerminalsWithoutManagerColumn()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString connection = QStringLiteral("legacy-terminals");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(dir.path() + QStringLiteral("/belka.db"));
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO meta (key, value) VALUES ('schema_version', '1')")));
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE terminals (id TEXT PRIMARY KEY, space_id TEXT NOT NULL, "
                                          "name TEXT NOT NULL, cwd TEXT NOT NULL, command_json TEXT NOT NULL, "
                                          "agent TEXT, agent_session TEXT, ord INTEGER NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO terminals VALUES ('t1', 's1', 'antigo', '/tmp/demo', "
                                          "'[\"claude\"]', NULL, NULL, 0)")));
    }
    QSqlDatabase::removeDatabase(connection);

    Store store(dir.path());
    QVERIFY(store.isOpen());
    const QList<StoredTerminal> terminals = store.loadTerminals();
    QCOMPARE(terminals.size(), 1);
    QCOMPARE(terminals.first().terminal.name, QStringLiteral("antigo"));
    QVERIFY(!terminals.first().terminal.manager);
    QVERIFY(!terminals.first().terminal.canWriteGeneral);
}

void TstStore::migratesNotesWithoutDoneAtAsActive()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString connection = QStringLiteral("schema-v3-without-done-at");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(dir.path() + QStringLiteral("/belka.db"));
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO meta (key, value) VALUES ('schema_version', '3')")));
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE notes (id TEXT PRIMARY KEY, board_id TEXT NOT NULL, "
                                          "title TEXT NOT NULL, body TEXT NOT NULL, color TEXT NOT NULL, "
                                          "tags_json TEXT NOT NULL, author TEXT NOT NULL, assignee TEXT NOT NULL, "
                                          "links_json TEXT NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL, "
                                          "created_at TEXT NOT NULL, updated_at TEXT NOT NULL, "
                                          "queue_position INTEGER NOT NULL DEFAULT 0)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO notes VALUES ('n1', 's1', 'continua', '', 'yellow', '[]', 'user', "
                                          "'', '[]', 10, 20, '2026-12-01T10:00:00.000Z', '2026-12-01T10:00:00.000Z', 0)")));
    }
    QSqlDatabase::removeDatabase(connection);

    Store store(dir.path());
    QVERIFY(store.isOpen());
    const std::optional<belka::protocol::Note> note = store.loadNote(QStringLiteral("n1"));
    QVERIFY(note.has_value());
    QCOMPARE(note->title, QStringLiteral("continua"));
    QVERIFY(note->doneAt.isEmpty());
    QCOMPARE(store.loadNotes(QStringLiteral("s1")).size(), 1);
    QCOMPARE(store.loadDoneNotes(QStringLiteral("s1")).size(), 0);
}

void TstStore::keepsDoneNotesAcrossReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        Store store(dir.path());
        QVERIFY(store.isOpen());
        belka::protocol::Note note;
        note.id = QStringLiteral("n1");
        note.boardId = QStringLiteral("s1");
        note.title = QStringLiteral("concluído");
        note.createdAt = QStringLiteral("2026-12-16T10:00:00.000Z");
        note.updatedAt = note.createdAt;
        QVERIFY(store.saveNote(note));
        QVERIFY(store.markNoteDone(QStringLiteral("n1"), QStringLiteral("2026-12-16T11:00:00.000Z"), QStringLiteral("t3")));
        QCOMPARE(store.loadNotes(QStringLiteral("s1")).size(), 0);
    }
    Store store(dir.path());
    QCOMPARE(store.loadNotes(QStringLiteral("s1")).size(), 0);
    const QList<belka::protocol::Note> done = store.loadDoneNotes(QStringLiteral("s1"));
    QCOMPARE(done.size(), 1);
    QCOMPARE(done.first().doneAt, QStringLiteral("2026-12-16T11:00:00.000Z"));
    QCOMPARE(done.first().doneBy, QStringLiteral("t3"));

    belka::protocol::Note reopened = done.first();
    reopened.doneAt.clear();
    QVERIFY(store.saveNote(reopened));
    QCOMPARE(store.loadNotes(QStringLiteral("s1")).size(), 1);
    QCOMPARE(store.loadDoneNotes(QStringLiteral("s1")).size(), 0);
}

void TstStore::keepsPullRequestsSplitByStateAndReopened()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Store store(dir.path());
    QVERIFY(store.isOpen());

    belka::server::StoredPullRequest open;
    open.pullRequest.id = QStringLiteral("p1");
    open.pullRequest.spaceId = QStringLiteral("s1");
    open.pullRequest.terminalId = QStringLiteral("t1");
    open.pullRequest.repo = QStringLiteral("acme/demo-app");
    open.pullRequest.number = 12;
    open.pullRequest.url = QStringLiteral("https://github.com/acme/demo-app/pull/12");
    open.pullRequest.title = QStringLiteral("Add export");
    open.pullRequest.headRef = QStringLiteral("feat/export");
    open.pullRequest.baseRef = QStringLiteral("dev");
    open.pullRequest.state = QStringLiteral("open");
    open.pullRequest.mergeable = QStringLiteral("yes");
    open.pullRequest.checks = QStringLiteral("failing");
    open.pullRequest.review = QStringLiteral("pending");
    open.pullRequest.newComments = 1;
    open.pullRequest.updatedAt = QStringLiteral("2026-12-19T10:00:00Z");
    open.pullRequest.syncedAt = QStringLiteral("2026-12-19T10:01:00.000Z");
    open.pullRequest.checkList.append({QStringLiteral("build"), QStringLiteral("failure"), QStringLiteral("https://ci/1"), {}});
    open.pullRequest.comments.append({QStringLiteral("octo"), QStringLiteral("src/a.cpp"), 3, QStringLiteral("nit"), {}, {},
                                      QStringLiteral("2026-12-19T11:00:00Z")});
    open.lastSeenAt = QStringLiteral("2026-12-19T09:00:00.000Z");
    QVERIFY(store.savePullRequest(open));

    belka::server::StoredPullRequest merged = open;
    merged.pullRequest.id = QStringLiteral("p2");
    merged.pullRequest.number = 7;
    merged.pullRequest.state = QStringLiteral("merged");
    merged.pullRequest.closedAt = QStringLiteral("2026-12-18T12:00:00Z");
    merged.pullRequest.checkList.clear();
    merged.pullRequest.comments.clear();
    QVERIFY(store.savePullRequest(merged));

    const QList<belka::server::StoredPullRequest> openList = store.loadPullRequests(QStringLiteral("s1"), false);
    QCOMPARE(openList.size(), 1);
    QCOMPARE(openList.first().pullRequest.id, QStringLiteral("p1"));
    QCOMPARE(openList.first().pullRequest.checkList.size(), 1);
    QCOMPARE(openList.first().pullRequest.comments.first().line, 3);
    QCOMPARE(openList.first().lastSeenAt, QStringLiteral("2026-12-19T09:00:00.000Z"));
    QCOMPARE(openList.first().pullRequest.newComments, 1);

    const QList<belka::server::StoredPullRequest> closedList = store.loadPullRequests(QStringLiteral("s1"), true);
    QCOMPARE(closedList.size(), 1);
    QCOMPARE(closedList.first().pullRequest.id, QStringLiteral("p2"));

    belka::server::StoredPullRequest reopened = merged;
    reopened.reopened = true;
    QVERIFY(store.savePullRequest(reopened));
    QCOMPARE(store.loadPullRequests(QStringLiteral("s1"), false).size(), 2);
    QCOMPARE(store.loadPullRequests(QStringLiteral("s1"), true).size(), 0);
    QVERIFY(store.loadPullRequest(QStringLiteral("p2"))->reopened);
}

void TstStore::keepsOneRowPerReferenceInSpace()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Store store(dir.path());
    QVERIFY(store.isOpen());

    belka::server::StoredPullRequest first;
    first.pullRequest.id = QStringLiteral("p1");
    first.pullRequest.spaceId = QStringLiteral("s1");
    first.pullRequest.repo = QStringLiteral("acme/demo-app");
    first.pullRequest.number = 12;
    first.pullRequest.state = QStringLiteral("open");
    QVERIFY(store.savePullRequest(first));

    belka::server::StoredPullRequest other = first;
    other.pullRequest.id = QStringLiteral("p2");
    other.pullRequest.spaceId = QStringLiteral("s2");
    QVERIFY(store.savePullRequest(other));

    QCOMPARE(store.loadPullRequests(QStringLiteral("s1"), false).size(), 1);
    QCOMPARE(store.loadPullRequests(QStringLiteral("s2"), false).size(), 1);
    QCOMPARE(store.findPullRequest(QStringLiteral("s1"), QStringLiteral("acme/demo-app"), 12)->pullRequest.id,
             QStringLiteral("p1"));

    belka::server::StoredPullRequest duplicate = first;
    duplicate.pullRequest.id = QStringLiteral("p3");
    QVERIFY(store.savePullRequest(duplicate));
    QCOMPARE(store.loadPullRequests(QStringLiteral("s1"), false).size(), 1);
    QCOMPARE(store.findPullRequest(QStringLiteral("s1"), QStringLiteral("acme/demo-app"), 12)->pullRequest.id,
             QStringLiteral("p3"));
    QVERIFY(!store.findPullRequest(QStringLiteral("s1"), QStringLiteral("acme/demo-app"), 99).has_value());
}

void TstStore::deletesPullRequestsOfSpaceAndClearsTerminal()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Store store(dir.path());
    QVERIFY(store.isOpen());

    belka::server::StoredPullRequest mine;
    mine.pullRequest.id = QStringLiteral("p1");
    mine.pullRequest.spaceId = QStringLiteral("s1");
    mine.pullRequest.terminalId = QStringLiteral("t1");
    mine.pullRequest.repo = QStringLiteral("acme/demo-app");
    mine.pullRequest.number = 12;
    mine.pullRequest.state = QStringLiteral("open");
    QVERIFY(store.savePullRequest(mine));

    belka::server::StoredPullRequest theirs = mine;
    theirs.pullRequest.id = QStringLiteral("p2");
    theirs.pullRequest.spaceId = QStringLiteral("s2");
    theirs.pullRequest.terminalId = QStringLiteral("t2");
    QVERIFY(store.savePullRequest(theirs));

    QVERIFY(store.clearPullRequestsTerminal(QStringLiteral("t1")));
    QCOMPARE(store.loadPullRequest(QStringLiteral("p1"))->pullRequest.terminalId, QString());
    QCOMPARE(store.loadPullRequest(QStringLiteral("p1"))->pullRequest.spaceId, QStringLiteral("s1"));

    QVERIFY(store.deletePullRequestsOfSpace(QStringLiteral("s1")));
    QVERIFY(!store.loadPullRequest(QStringLiteral("p1")).has_value());
    QVERIFY(store.loadPullRequest(QStringLiteral("p2")).has_value());
}

void TstStore::keepsPullRequestHeadOid()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Store store(dir.path());
    QVERIFY(store.isOpen());

    belka::server::StoredPullRequest stored;
    stored.pullRequest.id = QStringLiteral("p1");
    stored.pullRequest.spaceId = QStringLiteral("s1");
    stored.pullRequest.repo = QStringLiteral("acme/demo-app");
    stored.pullRequest.number = 12;
    stored.pullRequest.headRef = QStringLiteral("feat/export");
    stored.pullRequest.headOid = QStringLiteral("0f1e2d3c");
    QVERIFY(store.savePullRequest(stored));

    const std::optional<belka::server::StoredPullRequest> loaded = store.loadPullRequest(QStringLiteral("p1"));
    QVERIFY(loaded.has_value());
    QCOMPARE(loaded->pullRequest.headOid, QStringLiteral("0f1e2d3c"));
}

void TstStore::migratesPullRequestsWithoutHeadOid()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString connection = QStringLiteral("schema-v3-without-head-oid");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(dir.path() + QStringLiteral("/belka.db"));
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO meta (key, value) VALUES ('schema_version', '3')")));
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE pull_requests (id TEXT PRIMARY KEY, space_id TEXT NOT NULL, "
                                          "terminal_id TEXT NOT NULL, repo TEXT NOT NULL, number INTEGER NOT NULL, url TEXT NOT NULL, "
                                          "title TEXT NOT NULL, head_ref TEXT NOT NULL, base_ref TEXT NOT NULL, state TEXT NOT NULL, "
                                          "draft INTEGER NOT NULL DEFAULT 0, mergeable TEXT NOT NULL, checks TEXT NOT NULL, "
                                          "review TEXT NOT NULL, new_comments INTEGER NOT NULL DEFAULT 0, last_seen_at TEXT NOT NULL, "
                                          "updated_at TEXT NOT NULL, synced_at TEXT NOT NULL, closed_at TEXT NOT NULL, "
                                          "reopened INTEGER NOT NULL DEFAULT 0, payload TEXT NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO pull_requests (id, space_id, terminal_id, repo, number, url, title, "
                                          "head_ref, base_ref, state, mergeable, checks, review, last_seen_at, updated_at, "
                                          "synced_at, closed_at, payload) VALUES ('p1', 's1', 't1', 'acme/demo-app', 12, "
                                          "'https://github.com/acme/demo-app/pull/12', 'Add export', 'feat/export', 'dev', "
                                          "'open', 'yes', 'none', 'none', '2026-12-19T00:00:00.000Z', "
                                          "'2026-12-19T00:00:00.000Z', '2026-12-19T00:00:00.000Z', '', '{}')")));
    }
    QSqlDatabase::removeDatabase(connection);

    Store store(dir.path());
    QVERIFY(store.isOpen());
    const std::optional<belka::server::StoredPullRequest> legacy = store.loadPullRequest(QStringLiteral("p1"));
    QVERIFY(legacy.has_value());
    QCOMPARE(legacy->pullRequest.headRef, QStringLiteral("feat/export"));
    QVERIFY(legacy->pullRequest.headOid.isEmpty());

    belka::server::StoredPullRequest updated = *legacy;
    updated.pullRequest.headOid = QStringLiteral("0f1e2d3c");
    QVERIFY(store.savePullRequest(updated));
    QCOMPARE(store.loadPullRequest(QStringLiteral("p1"))->pullRequest.headOid, QStringLiteral("0f1e2d3c"));
}

#include "tst_store.moc"
