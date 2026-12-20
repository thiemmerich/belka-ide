#include "git/documentbuilder.h"
#include "git/repository.h"

#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QIODevice>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using belka::git::ChangeKind;
using belka::git::FileChange;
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

class TstRepository : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QString m_path;

private slots:
    void initTestCase();
    void openDirectory();
    void openMissingPathFails();
    void gitDirectoryIsDotGit();
    void repeatedOpensReuseLibgit2();
    void currentBranchIsFeature();
    void mergeBaseIsFullSha();
    void unknownBaseHasNoMergeBase();
    void changesListsAllKinds();
    void fileDiffOfModifiedFile();
    void fileDiffOfDeletedFile();
    void changesOfUnknownBaseFail();
    void symlinkToDirectoryDiff();
};

void TstRepository::initTestCase()
{
    QVERIFY(m_dir.isValid());
    m_path = m_dir.path();

    runGit(m_path, {"init", "-b", "main"});
    writeFile(m_path + "/a.txt", "1\n2\n3\n");
    writeFile(m_path + "/gone.txt", "x\n");
    commit(m_path, "initial");

    runGit(m_path, {"checkout", "-b", "feature"});
    writeFile(m_path + "/a.txt", "1\nTWO\n3\n");
    commit(m_path, "change a");

    writeFile(m_path + "/b.txt", "new\n");
    commit(m_path, "add b");

    QVERIFY(QFile::remove(m_path + "/gone.txt"));
    commit(m_path, "remove gone");

    writeFile(m_path + "/c.txt", "dirty\n");
    QFile a(m_path + "/a.txt");
    QVERIFY(a.open(QIODevice::Append));
    QCOMPARE(a.write("4\n"), qint64(2));
}

void TstRepository::openDirectory()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QCOMPARE(QFileInfo(repo->workdir()).canonicalFilePath(), QFileInfo(m_path).canonicalFilePath());
}

void TstRepository::openMissingPathFails()
{
    QString error;
    const auto repo = Repository::open(QStringLiteral("/caminho/que/nao/existe"), &error);
    QVERIFY(!repo.has_value());
    QVERIFY(!error.isEmpty());
}

void TstRepository::currentBranchIsFeature()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QCOMPARE(repo->currentBranch(), QStringLiteral("feature"));
}

void TstRepository::mergeBaseIsFullSha()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    const auto base = repo->mergeBase(QStringLiteral("main"));
    QVERIFY(base.has_value());
    QCOMPARE(base->size(), qsizetype(40));
}

void TstRepository::unknownBaseHasNoMergeBase()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QVERIFY(!repo->mergeBase(QStringLiteral("nao-existe")).has_value());
}

void TstRepository::changesListsAllKinds()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    const QList<FileChange> changes = repo->changes(QStringLiteral("main"), &error);
    QVERIFY(error.isEmpty());
    QCOMPARE(changes.size(), qsizetype(4));

    QCOMPARE(changes[0].path, QStringLiteral("a.txt"));
    QCOMPARE(changes[0].kind, ChangeKind::Modified);
    QCOMPARE(changes[0].additions, 2);
    QCOMPARE(changes[0].deletions, 1);

    QCOMPARE(changes[1].path, QStringLiteral("b.txt"));
    QCOMPARE(changes[1].kind, ChangeKind::Added);
    QCOMPARE(changes[1].additions, 1);
    QCOMPARE(changes[1].deletions, 0);

    QCOMPARE(changes[2].path, QStringLiteral("c.txt"));
    QCOMPARE(changes[2].kind, ChangeKind::Untracked);
    QCOMPARE(changes[2].additions, 1);
    QCOMPARE(changes[2].deletions, 0);

    QCOMPARE(changes[3].path, QStringLiteral("gone.txt"));
    QCOMPARE(changes[3].kind, ChangeKind::Deleted);
    QCOMPARE(changes[3].additions, 0);
    QCOMPARE(changes[3].deletions, 1);
}

void TstRepository::fileDiffOfModifiedFile()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    const auto diff = repo->fileDiff(QStringLiteral("main"), QStringLiteral("a.txt"), &error);
    QVERIFY2(diff.has_value(), qPrintable(error));
    QCOMPARE(diff->oldText, QStringLiteral("1\n2\n3\n"));
    QCOMPARE(diff->newText, QStringLiteral("1\nTWO\n3\n4\n"));
    QVERIFY(!diff->hunks.isEmpty());

    bool foundTwo = false;
    for (const auto& hunk : diff->hunks)
        for (const auto& line : hunk.lines)
            if (line.kind == belka::git::LineKind::Added && line.text == QStringLiteral("TWO"))
                foundTwo = true;
    QVERIFY(foundTwo);
}

void TstRepository::fileDiffOfDeletedFile()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    const auto diff = repo->fileDiff(QStringLiteral("main"), QStringLiteral("gone.txt"));
    QVERIFY(diff.has_value());
    QVERIFY(diff->newText.isEmpty());
    QCOMPARE(diff->change.kind, ChangeKind::Deleted);
}

void TstRepository::changesOfUnknownBaseFail()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QString error;
    QVERIFY(repo->changes(QStringLiteral("nao-existe"), &error).isEmpty());
    QVERIFY(!error.isEmpty());
}

void TstRepository::symlinkToDirectoryDiff()
{
#ifdef _WIN32
    QSKIP("symlink text is not read on Windows");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.path();
    runGit(path, {"init", "-b", "main"});
    writeFile(path + "/keep.txt", "k\n");
    commit(path, "initial");
    QVERIFY(QDir(path).mkpath("a"));
    QVERIFY(QDir(path).mkpath("b"));
    if (!QFile::link(QStringLiteral("../b"), path + "/a/link"))
        QSKIP("symbolic links cannot be created here");

    const auto repo = Repository::open(path);
    QVERIFY(repo.has_value());
    QString error;
    const auto diff = repo->fileDiff(QStringLiteral("HEAD"), QStringLiteral("a/link"), &error);
    QVERIFY2(diff.has_value(), qPrintable(error));
    QCOMPARE(diff->newText, QStringLiteral("../b"));

    const auto document = belka::git::toDocument(*diff);
    QCOMPARE(document.rightLines.size(), 1);
    for (const auto& chunk : document.chunks)
        QVERIFY(chunk.rightStart + chunk.rightCount <= document.rightLines.size());
}

void TstRepository::gitDirectoryIsDotGit()
{
    const auto repo = Repository::open(m_path);
    QVERIFY(repo.has_value());
    QCOMPARE(QFileInfo(repo->gitDirectory()).canonicalFilePath(), QFileInfo(m_path + "/.git").canonicalFilePath());
}

void TstRepository::repeatedOpensReuseLibgit2()
{
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 20; ++i) {
        QVERIFY(Repository::open(m_path).has_value());
    }
    QVERIFY2(timer.elapsed() < 300, qPrintable(QStringLiteral("20 opens took %1 ms").arg(timer.elapsed())));
}

QTEST_GUILESS_MAIN(TstRepository)
#include "tst_repository.moc"
