#include "app/issuesview.h"
#include "backend/agentbackend.h"
#include "model/modeltypes.h"
#include "protocol/protocol.h"

#include <QFile>
#include <QFileDevice>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using belka::app::IssuesView;
using belka::protocol::Note;

namespace {

const QString kIssueUrl = QStringLiteral("https://github.com/acme/demo-app/issues/7");

QString writeFile(const QString& path, const QByteArray& body)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return {};
    file.write(body);
    file.close();
    return path;
}

QString writeScript(const QString& dir, const QString& name, const QString& body)
{
    const QString path = dir + QLatin1Char('/') + name;
    if (writeFile(path, "#!/bin/sh\n" + body.toUtf8()).isEmpty())
        return {};
    QFile(path).setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return path;
}

// Fake gh: lists two issues, shows issue 7 and answers auth status with success.
void installFakeGh(const QString& dir)
{
    writeFile(dir + QStringLiteral("/list.json"),
              R"([{"number":7,"title":"Login falha","author":{"login":"octo"},
                   "labels":[{"name":"bug"}],"createdAt":"2026-12-20T10:00:00Z",
                   "updatedAt":"2026-12-20T10:00:00Z","url":"https://github.com/acme/demo-app/issues/7",
                   "comments":[]},
                  {"number":9,"title":"Tema claro","author":{"login":"octo"},"labels":[],
                   "createdAt":"2026-12-21T10:00:00Z","updatedAt":"2026-12-21T10:00:00Z",
                   "url":"https://github.com/acme/demo-app/issues/9",
                   "comments":[{"author":{"login":"hubot"},"body":"Vou olhar","createdAt":"2026-12-21T11:00:00Z"}]}])");
    writeFile(dir + QStringLiteral("/view.json"),
              R"({"number":7,"title":"Login falha","body":"Passos **para** reproduzir",
                  "author":{"login":"octo"},"labels":[],"createdAt":"2026-12-20T10:00:00Z",
                  "url":"https://github.com/acme/demo-app/issues/7","comments":[]})");
    writeScript(dir, QStringLiteral("gh"),
                QStringLiteral("if [ \"$1\" = \"issue\" ] && [ \"$2\" = \"list\" ]; then\n  cat '%1'\n  exit 0\nfi\n"
                               "if [ \"$1\" = \"issue\" ] && [ \"$2\" = \"view\" ]; then\n  cat '%2'\n  exit 0\nfi\n"
                               "if [ \"$1\" = \"auth\" ]; then\n  exit 0\nfi\nexit 1\n")
                    .arg(dir + QStringLiteral("/list.json"), dir + QStringLiteral("/view.json")));
}

// Fake gh that answers from the files of the folder it runs in; a "slow-<verb>" file delays that reply.
void installFolderGh(const QString& dir)
{
    writeScript(dir, QStringLiteral("gh"),
                QStringLiteral("if [ -f \"slow-$2\" ]; then\n  touch started\n  sleep 1\n  cat \"$2.json\"\n"
                               "  touch finished\nelse\n  cat \"$2.json\"\nfi\n"));
}

void writeRepo(const QString& folder, const QByteArray& title)
{
    const QByteArray issue = "{\"number\":1,\"title\":\"" + title
        + "\",\"author\":{\"login\":\"octo\"},\"labels\":[],\"createdAt\":\"2026-12-20T10:00:00Z\",\"comments\":[]}";
    QDir().mkpath(folder);
    writeFile(folder + QStringLiteral("/list.json"), "[" + issue + "]");
    writeFile(folder + QStringLiteral("/view.json"), issue);
}

class FakeNotesBackend : public belka::backend::AgentBackend {
public:
    explicit FakeNotesBackend(QObject* parent = nullptr) : AgentBackend(parent) {}

    QString name() const override { return QStringLiteral("fake"); }
    void start() override {}
    bool isConnected() const override { return true; }
    const belka::model::Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }
    void createSpace(const QString&, const QString&, belka::backend::Done) override {}
    void renameSpace(const QString&, const QString&, belka::backend::Done) override {}
    void createTerminal(const QString&, const QString&, const QString&, const QString&,
                        belka::backend::Done) override {}
    void renameTerminal(const QString&, const QString&, belka::backend::Done) override {}
    void prompt(const QString&, const QString&, belka::backend::Done) override {}

    bool supportsNotes() const override { return true; }

    void listNotes(const QString& boardId, belka::backend::NotesDone done) override
    {
        QList<Note> result;
        for (const Note& note : std::as_const(notes)) {
            if (note.boardId == boardId)
                result.append(note);
        }
        done(true, result, {});
    }

    void createNote(const Note& note, belka::backend::NoteDone done) override
    {
        Note created = note;
        created.id = QStringLiteral("n%1").arg(notes.size() + 1);
        notes.append(created);
        done(true, created, {});
    }

    QList<Note> notes;

private:
    belka::model::Snapshot m_snapshot;
};

belka::model::Snapshot spaceSnapshot(const QString& cwd)
{
    belka::model::Snapshot snapshot;
    belka::model::Workspace workspace;
    workspace.id = QStringLiteral("ws1");
    workspace.label = QStringLiteral("demo");
    workspace.cwd = cwd;
    snapshot.workspaces.append(workspace);
    return snapshot;
}

QList<QLabel*> visibleLabels(IssuesView& view, const char* objectName)
{
    QList<QLabel*> result;
    for (QLabel* label : view.findChildren<QLabel*>(QString::fromLatin1(objectName))) {
        if (!label->isHidden())
            result.append(label);
    }
    return result;
}

QPushButton* buttonWithText(IssuesView& view, const QString& text)
{
    for (QPushButton* button : view.findChildren<QPushButton*>()) {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

}

class TstIssuesView : public QObject {
    Q_OBJECT

private slots:
    void listsOpenIssues();
    void showsFirstIssueDetail();
    void createsPostItFromIssue();
    void reloadsWhenTheFolderChanges_data();
    void reloadsWhenTheFolderChanges();
    void showsThirdPartyTextAsPlainText();
    void keepsTheIssueOnRefresh_data();
    void keepsTheIssueOnRefresh();
    void reportsMissingGh();

private:
    QString m_originalPath;
};

void TstIssuesView::listsOpenIssues()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    installFakeGh(dir.path());
    qputenv("PATH", (dir.path() + QLatin1Char(':') + qgetenv("PATH")).toUtf8());

    FakeNotesBackend backend;
    IssuesView view;
    view.setBackend(&backend);
    view.setSnapshot(spaceSnapshot(dir.path()));
    view.selectSpace(QStringLiteral("ws1"));
    view.setActive(true);

    QTRY_COMPARE_WITH_TIMEOUT(visibleLabels(view, "prTitle").size(), 2, 5000);
    const QList<QLabel*> titles = visibleLabels(view, "prTitle");
    QCOMPARE(titles.at(0)->text(), QStringLiteral("Login falha"));
    QCOMPARE(titles.at(1)->text(), QStringLiteral("Tema claro"));
}

void TstIssuesView::showsFirstIssueDetail()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    installFakeGh(dir.path());
    qputenv("PATH", (dir.path() + QLatin1Char(':') + qgetenv("PATH")).toUtf8());

    FakeNotesBackend backend;
    IssuesView view;
    view.setBackend(&backend);
    view.setSnapshot(spaceSnapshot(dir.path()));
    view.selectSpace(QStringLiteral("ws1"));
    view.setActive(true);

    QTRY_COMPARE_WITH_TIMEOUT(visibleLabels(view, "prDetailTitle").size(), 1, 5000);
    QCOMPARE(visibleLabels(view, "prDetailTitle").first()->text(), QStringLiteral("Login falha"));
    QVERIFY(buttonWithText(view, QStringLiteral("Create post-it")) != nullptr);
}

void TstIssuesView::createsPostItFromIssue()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    installFakeGh(dir.path());
    qputenv("PATH", (dir.path() + QLatin1Char(':') + qgetenv("PATH")).toUtf8());

    FakeNotesBackend backend;
    IssuesView view;
    view.setBackend(&backend);
    view.setSnapshot(spaceSnapshot(dir.path()));
    view.selectSpace(QStringLiteral("ws1"));
    QSignalSpy status(&view, &IssuesView::statusMessage);
    view.setActive(true);

    QTRY_COMPARE_WITH_TIMEOUT(visibleLabels(view, "prDetailTitle").size(), 1, 5000);
    QPushButton* button = buttonWithText(view, QStringLiteral("Create post-it"));
    QVERIFY(button != nullptr);
    QVERIFY(button->isEnabled());
    button->click();

    QCOMPARE(backend.notes.size(), 1);
    const Note& note = backend.notes.first();
    QCOMPARE(note.boardId, QStringLiteral("ws1"));
    QCOMPARE(note.title, QStringLiteral("#7 Login falha"));
    QCOMPARE(note.links, QStringList{kIssueUrl});
    QCOMPARE(note.tags, QStringList{QStringLiteral("issue")});
    QVERIFY(note.body.contains(QStringLiteral("Passos")));
    QCOMPARE(status.count(), 1);
    QCOMPARE(status.first().first().toString(), QStringLiteral("Post-it created"));
    QCOMPARE(buttonWithText(view, QStringLiteral("Post-it already created"))->isEnabled(), false);
}

void TstIssuesView::reloadsWhenTheFolderChanges_data()
{
    QTest::addColumn<QString>("slow");
    QTest::newRow("loaded") << QString();
    QTest::newRow("late list") << QStringLiteral("list");
    QTest::newRow("late detail") << QStringLiteral("view");
}

void TstIssuesView::reloadsWhenTheFolderChanges()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QFETCH(QString, slow);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    installFolderGh(dir.path());
    qputenv("PATH", (dir.path() + QLatin1Char(':') + qgetenv("PATH")).toUtf8());
    const QString before = dir.path() + QStringLiteral("/before");
    const QString after = dir.path() + QStringLiteral("/after");
    writeRepo(before, "Old repository");
    writeRepo(after, "New repository");
    if (!slow.isEmpty())
        writeFile(before + QStringLiteral("/slow-") + slow, "x");

    FakeNotesBackend backend;
    IssuesView view;
    view.setBackend(&backend);
    view.setSnapshot(spaceSnapshot(before));
    view.selectSpace(QStringLiteral("ws1"));
    view.setActive(true);
    if (slow.isEmpty())
        QTRY_COMPARE_WITH_TIMEOUT(visibleLabels(view, "prDetailTitle").size(), 1, 5000);
    else
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(before + QStringLiteral("/started")), 5000);

    view.setSnapshot(spaceSnapshot(after));
    const auto showsNewRepository = [&view] {
        const QList<QLabel*> titles = visibleLabels(view, "prTitle");
        const QList<QLabel*> details = visibleLabels(view, "prDetailTitle");
        return titles.size() == 1 && details.size() == 1 && titles.first()->text() == QStringLiteral("New repository")
            && details.first()->text() == QStringLiteral("New repository");
    };
    QTRY_VERIFY_WITH_TIMEOUT(showsNewRepository(), 5000);
    if (!slow.isEmpty()) {
        QVERIFY(!QFile::exists(before + QStringLiteral("/finished")));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(before + QStringLiteral("/finished")), 5000);
        QTest::qWait(300);
        QVERIFY(showsNewRepository());
    }
}

void TstIssuesView::showsThirdPartyTextAsPlainText()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    installFolderGh(dir.path());
    qputenv("PATH", (dir.path() + QLatin1Char(':') + qgetenv("PATH")).toUtf8());
    const QString repo = dir.path() + QStringLiteral("/repo");
    writeRepo(repo, "<img src='x.png'><b>name</b>");

    FakeNotesBackend backend;
    IssuesView view;
    view.setBackend(&backend);
    view.setSnapshot(spaceSnapshot(repo));
    view.selectSpace(QStringLiteral("ws1"));
    view.setActive(true);

    QTRY_COMPARE_WITH_TIMEOUT(visibleLabels(view, "prDetailTitle").size(), 1, 5000);
    for (const char* name : {"prTitle", "prMeta", "prDetailTitle"}) {
        for (QLabel* label : visibleLabels(view, name)) {
            if (label->text().contains(QLatin1Char('<')) || label->text().contains(QStringLiteral("octo")))
                QCOMPARE(label->textFormat(), Qt::PlainText);
        }
    }
}

void TstIssuesView::keepsTheIssueOnRefresh_data()
{
    QTest::addColumn<bool>("fails");
    QTest::newRow("same content") << false;
    QTest::newRow("gh fails") << true;
}

void TstIssuesView::keepsTheIssueOnRefresh()
{
#ifdef Q_OS_WIN
    QSKIP("fake gh is a shell script");
#endif
    QFETCH(bool, fails);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeScript(dir.path(), QStringLiteral("gh"),
                QStringLiteral("echo \"$2\" >> calls\n[ -f fail ] && exit 1\ncat \"$2.json\"\n"));
    qputenv("PATH", (dir.path() + QLatin1Char(':') + qgetenv("PATH")).toUtf8());
    const QString repo = dir.path() + QStringLiteral("/repo");
    writeRepo(repo, "Long issue");
    const auto calls = [&repo] {
        QFile file(repo + QStringLiteral("/calls"));
        return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
    };

    FakeNotesBackend backend;
    IssuesView view;
    view.setBackend(&backend);
    view.setSnapshot(spaceSnapshot(repo));
    view.selectSpace(QStringLiteral("ws1"));
    view.setActive(true);
    QTRY_COMPARE_WITH_TIMEOUT(visibleLabels(view, "prDetailTitle").size(), 1, 5000);
    const QPointer<QLabel> title = visibleLabels(view, "prDetailTitle").first();

    if (fails)
        writeFile(repo + QStringLiteral("/fail"), "x");
    view.setActive(true);
    QTRY_COMPARE_WITH_TIMEOUT(calls(), 4, 5000);
    if (fails)
        QTRY_COMPARE_WITH_TIMEOUT(visibleLabels(view, "prsNotice").size(), 1, 5000);
    else
        QTest::qWait(300);
    QVERIFY(title && !title->isHidden());
    QCOMPARE(visibleLabels(view, "prTitle").size(), 1);
}

void TstIssuesView::reportsMissingGh()
{
    QTemporaryDir empty;
    QVERIFY(empty.isValid());
    qputenv("PATH", empty.path().toUtf8());

    FakeNotesBackend backend;
    IssuesView view;
    view.setBackend(&backend);
    view.setSnapshot(spaceSnapshot(empty.path()));
    view.selectSpace(QStringLiteral("ws1"));
    view.setActive(true);

    QTRY_COMPARE_WITH_TIMEOUT(visibleLabels(view, "prsNotice").size(), 1, 5000);
    QVERIFY(visibleLabels(view, "prsNotice").first()->text().contains(QStringLiteral("gh")));
    QCOMPARE(visibleLabels(view, "prTitle").size(), 0);
}

QTEST_MAIN(TstIssuesView)
#include "tst_issuesview.moc"
