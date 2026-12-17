#include "app/agentinstructions.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace belka::app::agentinstructions;

class TestAgentInstructions : public QObject {
    Q_OBJECT

private slots:
    void installIntoMissingFileCreatesBlock();
    void installTwiceDoesNotDuplicate();
    void installReplacesOnlyTheBlock();
    void removeKeepsTheRestOfTheFile();
    void removeFromBlockOnlyFileLeavesEmpty();
    void blockStateFollowsContent();
    void installAppendsWithBlankLineBeforeBlock();
    void writeFileCreatesFolder();
    void expandHomeReplacesTilde();
};

void TestAgentInstructions::installIntoMissingFileCreatesBlock()
{
    const QString result = installBlock(QString());
    QVERIFY(result.startsWith(QStringLiteral("<!-- belka:begin -->\n")));
    QVERIFY(result.endsWith(QStringLiteral("<!-- belka:end -->\n")));
    QCOMPARE(blockState(result), BlockState::Installed);
}

void TestAgentInstructions::installTwiceDoesNotDuplicate()
{
    const QString once = installBlock(QStringLiteral("# Regras\n"));
    const QString twice = installBlock(once);
    QCOMPARE(twice, once);
    QCOMPARE(twice.count(QStringLiteral("<!-- belka:begin -->")), 1);
}

void TestAgentInstructions::installReplacesOnlyTheBlock()
{
    const QString before = QStringLiteral("# Antes\n\n");
    const QString after = QStringLiteral("\n# Depois\n");
    const QString outdated = before + QStringLiteral("<!-- belka:begin -->\ntexto antigo\n<!-- belka:end -->") + after;
    QCOMPARE(blockState(outdated), BlockState::Outdated);

    const QString fixed = installBlock(outdated);
    QVERIFY(fixed.startsWith(before));
    QVERIFY(fixed.endsWith(after));
    QCOMPARE(blockState(fixed), BlockState::Installed);
    QCOMPARE(removeBlock(fixed), QStringLiteral("# Antes\n# Depois\n"));
}

void TestAgentInstructions::removeKeepsTheRestOfTheFile()
{
    const QString original = QStringLiteral("# Regras da casa\n\nNão mexa no resto.\n");
    const QString installed = installBlock(original);
    QCOMPARE(removeBlock(installed), original);
    QCOMPARE(blockState(removeBlock(installed)), BlockState::NotInstalled);
}

void TestAgentInstructions::removeFromBlockOnlyFileLeavesEmpty()
{
    QCOMPARE(removeBlock(installBlock(QString())), QString());
}

void TestAgentInstructions::blockStateFollowsContent()
{
    QCOMPARE(blockState(QStringLiteral("# Sem bloco\n")), BlockState::NotInstalled);
    QCOMPARE(blockState(installBlock(QString())), BlockState::Installed);
    QCOMPARE(blockState(QStringLiteral("<!-- belka:begin -->\nvelho\n<!-- belka:end -->\n")), BlockState::Outdated);
}

void TestAgentInstructions::installAppendsWithBlankLineBeforeBlock()
{
    const QString result = installBlock(QStringLiteral("linha"));
    QVERIFY(result.startsWith(QStringLiteral("linha\n\n<!-- belka:begin -->")));
}

void TestAgentInstructions::writeFileCreatesFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("pasta nova/AGENTS.md"));
    QString error;
    QVERIFY2(writeFile(path, installBlock(QString()), &error), qPrintable(error));
    QCOMPARE(blockState(readFile(path)), BlockState::Installed);
    QCOMPARE(readFile(dir.filePath(QStringLiteral("inexistente.md"))), QString());
}

void TestAgentInstructions::expandHomeReplacesTilde()
{
    QCOMPARE(expandHome(QStringLiteral("~/.codex/AGENTS.md")), QDir::homePath() + QStringLiteral("/.codex/AGENTS.md"));
    const QString absolute = QDir::tempPath() + QStringLiteral("/x.md");
    QCOMPARE(expandHome(absolute), absolute);
}

QTEST_APPLESS_MAIN(TestAgentInstructions)

#include "tst_agentinstructions.moc"
