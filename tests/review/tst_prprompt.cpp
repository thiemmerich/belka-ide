#include "review/prprompt.h"

#include <QTest>

using namespace belka;

namespace {

protocol::PullRequest pullRequest()
{
    protocol::PullRequest pr;
    pr.id = QStringLiteral("p1");
    pr.spaceId = QStringLiteral("s1");
    pr.repo = QStringLiteral("acme/demo-app");
    pr.number = 12;
    pr.title = QStringLiteral("Add retry to the importer");
    pr.url = QStringLiteral("https://github.com/acme/demo-app/pull/12");
    pr.checks = QStringLiteral("passing");
    pr.review = QStringLiteral("none");
    return pr;
}

}

class TstPrPrompt : public QObject {
    Q_OBJECT

private slots:
    void fullPromptHasEverySection();
    void passingChecksAndApprovalAreNotRequested();
    void nothingToAskReturnsEmpty();
    void changesRequestedWithoutAuthorsUsesPlainLine();
};

void TstPrPrompt::fullPromptHasEverySection()
{
    protocol::PullRequest pr = pullRequest();
    pr.checks = QStringLiteral("failing");
    pr.checkList = {{QStringLiteral("unit-tests"), QStringLiteral("failing"), QStringLiteral("https://ci.example/1"),
                     QStringLiteral("FAILED tests/importer_test.go:42")},
                    {QStringLiteral("lint"), QStringLiteral("passing"), QStringLiteral("https://ci.example/2"), QString()}};
    pr.review = QStringLiteral("changes_requested");
    pr.reviews = {{QStringLiteral("octo-reviewer"), QStringLiteral("CHANGES_REQUESTED"), QStringLiteral("2026-12-18T10:00:00Z")},
                  {QStringLiteral("octo-tester"), QStringLiteral("COMMENTED"), QStringLiteral("2026-12-18T09:00:00Z")}};
    pr.comments = {{QStringLiteral("octo-reviewer"), QStringLiteral("src/importer.go"), 77, QStringLiteral("Use backoff here."),
                    QString(), QString(), QString()},
                   {QStringLiteral("octo-bot"), QString(), 0, QStringLiteral("General note about the PR."), QString(), QString(),
                    QString()}};

    const QString expected = QStringLiteral(
        "Your pull request acme/demo-app#12 (Add retry to the importer) needs attention. "
        "https://github.com/acme/demo-app/pull/12\n"
        "\n"
        "Failing checks:\n"
        "- unit-tests: https://ci.example/1\n"
        "  FAILED tests/importer_test.go:42\n"
        "\n"
        "Review: changes requested by octo-reviewer.\n"
        "\n"
        "New review comments:\n"
        "- src/importer.go:77 (octo-reviewer): Use backoff here.\n"
        "- (octo-bot): General note about the PR.\n"
        "\n"
        "Fix what is needed, push to the same branch, and reply on the PR if a comment needs an answer.");
    QCOMPARE(review::pullRequestPrompt(pr), expected);
}

void TstPrPrompt::passingChecksAndApprovalAreNotRequested()
{
    protocol::PullRequest pr = pullRequest();
    pr.checkList = {{QStringLiteral("unit-tests"), QStringLiteral("passing"), QStringLiteral("https://ci.example/1"), QString()}};
    pr.review = QStringLiteral("approved");
    pr.reviews = {{QStringLiteral("octo-reviewer"), QStringLiteral("APPROVED"), QStringLiteral("2026-12-18T10:00:00Z")}};
    QVERIFY(review::pullRequestPrompt(pr).isEmpty());
}

void TstPrPrompt::nothingToAskReturnsEmpty()
{
    QVERIFY(review::pullRequestPrompt(pullRequest()).isEmpty());
}

void TstPrPrompt::changesRequestedWithoutAuthorsUsesPlainLine()
{
    protocol::PullRequest pr = pullRequest();
    pr.review = QStringLiteral("changes_requested");
    const QString prompt = review::pullRequestPrompt(pr);
    QVERIFY(prompt.contains(QStringLiteral("\n\nReview: changes requested.\n\n")));
    QVERIFY(!prompt.contains(QStringLiteral("Failing checks:")));
    QVERIFY(!prompt.contains(QStringLiteral("New review comments:")));
}

QTEST_APPLESS_MAIN(TstPrPrompt)
#include "tst_prprompt.moc"
