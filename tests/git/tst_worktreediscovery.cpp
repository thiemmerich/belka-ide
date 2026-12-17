#include "git/worktreediscovery.h"

#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#ifdef Q_OS_WIN
#include <sys/utime.h>
#else
#include <sys/time.h>
#endif

using belka::git::DiscoveredWorktree;
using belka::git::discoverWorktrees;

namespace {

void runCommand(const QString& program, const QString& dir, const QStringList& args)
{
    QProcess process;
    process.setWorkingDirectory(dir);
    process.start(program, args);
    QVERIFY(process.waitForStarted());
    QVERIFY(process.waitForFinished());
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0,
             process.readAllStandardError().constData());
}

void runGit(const QString& dir, const QStringList& args)
{
    runCommand(QStringLiteral("git"), dir,
               QStringList {QStringLiteral("-c"), QStringLiteral("user.name=Test"), QStringLiteral("-c"),
                            QStringLiteral("user.email=test@example.com"), QStringLiteral("-c"),
                            QStringLiteral("commit.gpgsign=false")}
                   + args);
}

void makeRepository(const QString& path)
{
    QDir().mkpath(path);
    runGit(path, {QStringLiteral("init"), QStringLiteral("-q")});
    QFile file(path + QStringLiteral("/README.md"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("demo\n");
    file.close();
    runGit(path, {QStringLiteral("add"), QStringLiteral("-A")});
    runGit(path, {QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("-m"), QStringLiteral("init")});
}

void makeDirectoryLink(const QString& target, const QString& link)
{
#ifdef Q_OS_WIN
    // QFile::link cria um atalho .lnk no Windows, não um link de pasta.
    runCommand(QStringLiteral("cmd"), QDir::currentPath(),
               {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"),
                QDir::toNativeSeparators(link), QDir::toNativeSeparators(target)});
#else
    QVERIFY(QFile::link(target, link));
#endif
}

void addWorktree(const QString& repo, const QString& path, const QString& branch)
{
    QDir().mkpath(QFileInfo(path).dir().absolutePath());
    runGit(repo, {QStringLiteral("worktree"), QStringLiteral("add"), QStringLiteral("-q"), QStringLiteral("-b"),
                  branch, path});
}

void setOldGitTimes(const QString& worktree, const QString& date)
{
    QProcess git;
    git.setWorkingDirectory(worktree);
    git.start(QStringLiteral("git"), {QStringLiteral("rev-parse"), QStringLiteral("--git-path"),
                                      QStringLiteral("HEAD"), QStringLiteral("--git-path"),
                                      QStringLiteral("index")});
    QVERIFY(git.waitForFinished());
    const QStringList files = QString::fromUtf8(git.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QCOMPARE(files.size(), 2);
    const auto seconds = static_cast<time_t>(QDate::fromString(date, Qt::ISODate).startOfDay().toSecsSinceEpoch());
    for (const QString& file : files) {
        const QByteArray path = QDir(worktree).absoluteFilePath(file).toLocal8Bit();
#ifdef Q_OS_WIN
        __utimbuf64 times {seconds, seconds};
        QVERIFY2(_utime64(path.constData(), &times) == 0, path.constData());
#else
        const timeval times[2] {{seconds, 0}, {seconds, 0}};
        QVERIFY2(::utimes(path.constData(), times) == 0, path.constData());
#endif
    }
}

QStringList names(const QList<DiscoveredWorktree>& worktrees)
{
    QStringList result;
    for (const DiscoveredWorktree& worktree : worktrees)
        result.append(worktree.repoName);
    return result;
}

bool pathsEndWith(const QList<DiscoveredWorktree>& worktrees, const QString& suffix)
{
    for (const DiscoveredWorktree& worktree : worktrees) {
        if (worktree.path.endsWith(suffix))
            return true;
    }
    return false;
}

QString branchOf(const QList<DiscoveredWorktree>& worktrees, const QString& repoName)
{
    for (const DiscoveredWorktree& worktree : worktrees) {
        if (worktree.repoName == repoName)
            return worktree.branch;
    }
    return {};
}

}

class TstWorktreeDiscovery : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QString m_space;

private slots:
    void initTestCase();
    void findsOnlyLinkedWorktreesByDefault();
    void findsSiblingWorktreeFolderByDefault();
    void customPatternsReplaceDefaults();
    void mainCheckoutsOnlyWhenRequested();
    void sortsByLastChangeNewestFirst();
    void ignoresFoldersThatAreNotRepositories();
    void spaceFolderIsNeverIncluded();
};

void TstWorktreeDiscovery::initTestCase()
{
    QVERIFY(m_dir.isValid());
    m_space = m_dir.path() + QStringLiteral("/harness");
    QDir().mkpath(m_space);
}

void TstWorktreeDiscovery::findsOnlyLinkedWorktreesByDefault()
{
    const QString space = m_space + QStringLiteral("/default");
    const QString repoA = space + QStringLiteral("/RepoA");
    const QString repoB = space + QStringLiteral("/RepoB");
    makeRepository(repoA);
    makeRepository(repoB);
    addWorktree(repoA, space + QStringLiteral("/.worktrees/t1/RepoA"), QStringLiteral("feat-a"));
    addWorktree(repoB, space + QStringLiteral("/.worktrees/t2/RepoB"), QStringLiteral("feat-b"));
    addWorktree(repoA, m_dir.path() + QStringLiteral("/tmp/RepoA-release"), QStringLiteral("release"));

    const QList<DiscoveredWorktree> found = discoverWorktrees(space, {});
    QCOMPARE(found.size(), 2);
    QVERIFY(pathsEndWith(found, QStringLiteral("/.worktrees/t1/RepoA")));
    QVERIFY(pathsEndWith(found, QStringLiteral("/.worktrees/t2/RepoB")));
    QCOMPARE(branchOf(found, QStringLiteral("RepoA")), QStringLiteral("feat-a"));
    QCOMPARE(branchOf(found, QStringLiteral("RepoB")), QStringLiteral("feat-b"));
}

void TstWorktreeDiscovery::findsSiblingWorktreeFolderByDefault()
{
    const QString space = m_dir.path() + QStringLiteral("/sibling/proj");
    const QString base = space + QStringLiteral("/Base");
    makeRepository(base);
    addWorktree(base, m_dir.path() + QStringLiteral("/sibling/proj-wt/Base"), QStringLiteral("feat-s"));

    const QList<DiscoveredWorktree> found = discoverWorktrees(space, {});
    QCOMPARE(found.size(), 1);
    QVERIFY(found.first().path.endsWith(QStringLiteral("/sibling/proj-wt/Base")));
}

void TstWorktreeDiscovery::customPatternsReplaceDefaults()
{
    const QString space = m_space + QStringLiteral("/custom");
    const QString base = space + QStringLiteral("/Base");
    makeRepository(base);
    addWorktree(base, space + QStringLiteral("/.worktrees/t1/RepoA"), QStringLiteral("feat-a"));
    addWorktree(base, space + QStringLiteral("/outra/X"), QStringLiteral("feat-x"));
    addWorktree(base, space + QStringLiteral("/outra/Y"), QStringLiteral("feat-y"));

    const QList<DiscoveredWorktree> found = discoverWorktrees(space, {QStringLiteral("outra/*")});
    QCOMPARE(names(found).size(), 2);
    QVERIFY(names(found).contains(QStringLiteral("X")));
    QVERIFY(names(found).contains(QStringLiteral("Y")));
    QVERIFY(!names(found).contains(QStringLiteral("RepoA")));
}

void TstWorktreeDiscovery::mainCheckoutsOnlyWhenRequested()
{
    const QString space = m_space + QStringLiteral("/main");
    makeRepository(space + QStringLiteral("/RepoA"));
    makeRepository(space + QStringLiteral("/.worktrees/t3/Deep"));
    makeRepository(m_dir.path() + QStringLiteral("/ext/RepoB"));
    makeDirectoryLink(m_dir.path() + QStringLiteral("/ext/RepoB"), space + QStringLiteral("/RepoB"));

    QVERIFY(discoverWorktrees(space, {QStringLiteral("*")}).isEmpty());
    const QList<DiscoveredWorktree> found = discoverWorktrees(space, {QStringLiteral("*")}, true);
    QCOMPARE(found.size(), 2);
    QVERIFY(names(found).contains(QStringLiteral("RepoA")));
    QVERIFY(names(found).contains(QStringLiteral("RepoB")));
}

void TstWorktreeDiscovery::sortsByLastChangeNewestFirst()
{
    const QString space = m_space + QStringLiteral("/order");
    const QString base = space + QStringLiteral("/Base");
    const QString repoA = space + QStringLiteral("/.worktrees/t1/RepoA");
    const QString repoB = space + QStringLiteral("/.worktrees/t2/RepoB");
    makeRepository(base);
    addWorktree(base, repoA, QStringLiteral("feat-a"));
    addWorktree(base, repoB, QStringLiteral("feat-b"));
    setOldGitTimes(repoA, QStringLiteral("2020-01-01"));
    setOldGitTimes(repoB, QStringLiteral("2021-01-01"));

    QFile dirty(repoB + QStringLiteral("/notes.txt"));
    QVERIFY(dirty.open(QIODevice::WriteOnly));
    dirty.write("alteracao\n");
    dirty.close();

    const QList<DiscoveredWorktree> found = discoverWorktrees(space, {});
    QCOMPARE(found.size(), 2);
    QCOMPARE(found.first().repoName, QStringLiteral("RepoB"));
    QCOMPARE(found.last().repoName, QStringLiteral("RepoA"));
    QVERIFY(found.first().lastChange > found.last().lastChange);
}

void TstWorktreeDiscovery::ignoresFoldersThatAreNotRepositories()
{
    const QString space = m_space + QStringLiteral("/plain");
    QDir().mkpath(space + QStringLiteral("/.worktrees/t1/NotRepo"));
    makeRepository(space + QStringLiteral("/.worktrees/t3/Main"));

    QVERIFY(discoverWorktrees(space, {}).isEmpty());
    QVERIFY(discoverWorktrees(space, {QStringLiteral(".worktrees/*/*")}).isEmpty());
    const QList<DiscoveredWorktree> found = discoverWorktrees(space, {QStringLiteral(".worktrees/*/*")}, true);
    QCOMPARE(names(found), (QStringList {QStringLiteral("Main")}));
}

void TstWorktreeDiscovery::spaceFolderIsNeverIncluded()
{
    const QString space = m_space + QStringLiteral("/root");
    makeRepository(space);

    QVERIFY(discoverWorktrees(space, {QStringLiteral(".")}, true).isEmpty());
    QVERIFY(discoverWorktrees(space, {QStringLiteral("*")}, true).isEmpty());
}

QTEST_GUILESS_MAIN(TstWorktreeDiscovery)
#include "tst_worktreediscovery.moc"
