#include "git/gittypes.h"
#include "git/repository.h"

#include <QFile>
#include <QIODevice>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using belka::git::ChangeKind;
using belka::git::FileChange;
using belka::git::LineKind;
using belka::git::Repository;

namespace {

void runGit(const QString& dir, const QStringList& args)
{
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start(QStringLiteral("git"),
              QStringList{"-c", "user.name=Test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false"} + args);
    QVERIFY(git.waitForStarted());
    QVERIFY(git.waitForFinished());
    QVERIFY2(git.exitStatus() == QProcess::NormalExit && git.exitCode() == 0, git.readAllStandardError().constData());
}

void writeFile(const QString& path, const QByteArray& content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(content), qint64(content.size()));
}

void commit(const QString& dir, const QString& message)
{
    runGit(dir, {"add", "-A"});
    runGit(dir, {"commit", "-m", message});
}

}

class TstRepositoryBetween : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QString m_path;

private slots:
    void initTestCase();
    void changesBetweenListCommittedChangesOnly();
    void changesBetweenUnknownRefFails();
    void fileDiffBetweenModifiedFile();
    void fileDiffBetweenAddedFileHasNoOldText();
    void fileDiffBetweenDeletedFileHasNoNewText();
    void fileDiffBetweenRenamedFileReadsOldBlob();
    void fileDiffBetweenUnchangedFileFails();
    void commitsBetweenNewestFirst();
    void commitsBetweenUnknownRefFails();
    void aheadBehindCountsAndUnknownRefs();
};

void TstRepositoryBetween::initTestCase()
{
    QVERIFY(m_dir.isValid());
    m_path = m_dir.path();

    runGit(m_path, {"init", "-b", "main"});
    writeFile(m_path + "/a.txt", "1\n2\n3\n");
    writeFile(m_path + "/gone.txt", "x\n");
    writeFile(m_path + "/moved.txt", "m1\nm2\nm3\nm4\nm5\n");
    commit(m_path, "initial");

    runGit(m_path, {"checkout", "-b", "feature"});
    writeFile(m_path + "/a.txt", "1\nTWO\n3\n");
    commit(m_path, "change a");

    writeFile(m_path + "/b.txt", "new\n");
    commit(m_path, "add b");

    QVERIFY(QFile::remove(m_path + "/gone.txt"));
    commit(m_path, "remove gone");

    QVERIFY(QFile::rename(m_path + "/moved.txt", m_path + "/renamed.txt"));
    commit(m_path, "rename moved");

    writeFile(m_path + "/dirty.txt", "dirty\n");
    QFile a(m_path + "/a.txt");
    QVERIFY(a.open(QIODevice::Append));
    QCOMPARE(a.write("4\n"), qint64(2));
}

void TstRepositoryBetween::changesBetweenListCommittedChangesOnly()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    const QList<FileChange> changes = repo->changesBetween(QStringLiteral("main"), QStringLiteral("feature"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(changes.size(), qsizetype(4));

    QCOMPARE(changes[0].path, QStringLiteral("a.txt"));
    QCOMPARE(changes[0].kind, ChangeKind::Modified);
    QCOMPARE(changes[0].additions, 1);
    QCOMPARE(changes[0].deletions, 1);

    QCOMPARE(changes[1].path, QStringLiteral("b.txt"));
    QCOMPARE(changes[1].kind, ChangeKind::Added);

    QCOMPARE(changes[2].path, QStringLiteral("gone.txt"));
    QCOMPARE(changes[2].kind, ChangeKind::Deleted);

    QCOMPARE(changes[3].path, QStringLiteral("renamed.txt"));
    QCOMPARE(changes[3].kind, ChangeKind::Renamed);
    QCOMPARE(changes[3].oldPath, QStringLiteral("moved.txt"));
}

void TstRepositoryBetween::changesBetweenUnknownRefFails()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    QVERIFY(repo->changesBetween(QStringLiteral("nao-existe"), QStringLiteral("feature"), &error).isEmpty());
    QVERIFY(!error.isEmpty());
}

void TstRepositoryBetween::fileDiffBetweenModifiedFile()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    const auto diff = repo->fileDiffBetween(QStringLiteral("main"), QStringLiteral("feature"), QStringLiteral("a.txt"), &error);
    QVERIFY2(diff.has_value(), qPrintable(error));
    QCOMPARE(diff->oldText, QStringLiteral("1\n2\n3\n"));
    QCOMPARE(diff->newText, QStringLiteral("1\nTWO\n3\n"));
    QCOMPARE(diff->change.kind, ChangeKind::Modified);
    QVERIFY(!diff->hunks.isEmpty());

    bool foundTwo = false;
    for (const auto& hunk : diff->hunks)
        for (const auto& line : hunk.lines)
            if (line.kind == LineKind::Added && line.text == QStringLiteral("TWO"))
                foundTwo = true;
    QVERIFY(foundTwo);
}

void TstRepositoryBetween::fileDiffBetweenAddedFileHasNoOldText()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    const auto diff = repo->fileDiffBetween(QStringLiteral("main"), QStringLiteral("feature"), QStringLiteral("b.txt"));
    QVERIFY(diff.has_value());
    QVERIFY(diff->oldText.isEmpty());
    QCOMPARE(diff->newText, QStringLiteral("new\n"));
    QCOMPARE(diff->change.kind, ChangeKind::Added);
}

void TstRepositoryBetween::fileDiffBetweenDeletedFileHasNoNewText()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    const auto diff = repo->fileDiffBetween(QStringLiteral("main"), QStringLiteral("feature"), QStringLiteral("gone.txt"));
    QVERIFY(diff.has_value());
    QCOMPARE(diff->oldText, QStringLiteral("x\n"));
    QVERIFY(diff->newText.isEmpty());
    QCOMPARE(diff->change.kind, ChangeKind::Deleted);
}

void TstRepositoryBetween::fileDiffBetweenRenamedFileReadsOldBlob()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    const auto diff = repo->fileDiffBetween(QStringLiteral("main"), QStringLiteral("feature"), QStringLiteral("renamed.txt"));
    QVERIFY(diff.has_value());
    QCOMPARE(diff->change.kind, ChangeKind::Renamed);
    QCOMPARE(diff->change.oldPath, QStringLiteral("moved.txt"));
    QCOMPARE(diff->oldText, QStringLiteral("m1\nm2\nm3\nm4\nm5\n"));
    QCOMPARE(diff->newText, diff->oldText);
}

void TstRepositoryBetween::fileDiffBetweenUnchangedFileFails()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    QVERIFY(!repo->fileDiffBetween(QStringLiteral("main"), QStringLiteral("feature"), QStringLiteral("nope.txt"), &error).has_value());
    QVERIFY(!error.isEmpty());
}

void TstRepositoryBetween::commitsBetweenNewestFirst()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    const QList<belka::git::CommitInfo> commits = repo->commitsBetween(QStringLiteral("main"), QStringLiteral("feature"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(commits.size(), qsizetype(4));

    QCOMPARE(commits[0].summary, QStringLiteral("rename moved"));
    QCOMPARE(commits[1].summary, QStringLiteral("remove gone"));
    QCOMPARE(commits[2].summary, QStringLiteral("add b"));
    QCOMPARE(commits[3].summary, QStringLiteral("change a"));

    QCOMPARE(commits[0].oid.size(), qsizetype(40));
    QCOMPARE(commits[0].shortOid, commits[0].oid.left(7));
    QCOMPARE(commits[0].author, QStringLiteral("Test"));
    QVERIFY(commits[0].time.isValid());
}

void TstRepositoryBetween::commitsBetweenUnknownRefFails()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    QVERIFY(repo->commitsBetween(QStringLiteral("feature"), QStringLiteral("nao-existe"), &error).isEmpty());
    QVERIFY(!error.isEmpty());
}

void TstRepositoryBetween::aheadBehindCountsAndUnknownRefs()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    const QList<belka::git::CommitInfo> commits = repo->commitsBetween(QStringLiteral("main"), QStringLiteral("feature"));
    QCOMPARE(commits.size(), qsizetype(4));
    const QString featureOid = commits.first().oid;
    const auto mainOid = repo->mergeBase(QStringLiteral("main"));
    QVERIFY(mainOid.has_value());

    const belka::git::AheadBehind ahead = repo->aheadBehind(QStringLiteral("feature"), *mainOid);
    QVERIFY(ahead.known);
    QCOMPARE(ahead.ahead, 4);
    QCOMPARE(ahead.behind, 0);

    const belka::git::AheadBehind behind = repo->aheadBehind(QStringLiteral("main"), featureOid);
    QVERIFY(behind.known);
    QCOMPARE(behind.ahead, 0);
    QCOMPARE(behind.behind, 4);

    const belka::git::AheadBehind unknownSha =
        repo->aheadBehind(QStringLiteral("feature"), QStringLiteral("0123456789abcdef0123456789abcdef01234567"));
    QVERIFY(!unknownSha.known);

    const belka::git::AheadBehind unknownRef = repo->aheadBehind(QStringLiteral("nao-existe"), featureOid);
    QVERIFY(!unknownRef.known);
}

QTEST_GUILESS_MAIN(TstRepositoryBetween)
#include "tst_repositorybetween.moc"
