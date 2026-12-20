#include "review/prprompt.h"
#include "review/sendprdialog.h"

#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTest>

using namespace belka;

namespace {

protocol::PullRequest failingPullRequest()
{
    protocol::PullRequest pr;
    pr.id = QStringLiteral("p1");
    pr.spaceId = QStringLiteral("s1");
    pr.repo = QStringLiteral("octo/tools");
    pr.number = 4;
    pr.title = QStringLiteral("Fix the parser");
    pr.url = QStringLiteral("https://github.com/octo/tools/pull/4");
    pr.checkList = {{QStringLiteral("build"), QStringLiteral("failing"), QStringLiteral("https://ci.example/9"),
                     QStringLiteral("error: unknown symbol")}};
    return pr;
}

}

class TstSendPrDialog : public QObject {
    Q_OBJECT

private slots:
    void showsGeneratedPrompt();
    void sendIsDisabledWhenNothingToSend();
    void clearingThePreviewDisablesSend();
};

void TstSendPrDialog::showsGeneratedPrompt()
{
    const protocol::PullRequest pr = failingPullRequest();
    review::SendPrDialog dialog(pr, QStringLiteral("claude"));

    QCOMPARE(dialog.prompt(), review::pullRequestPrompt(pr));
    QVERIFY(dialog.findChild<QPlainTextEdit*>()->toPlainText().contains(QStringLiteral("error: unknown symbol")));
    QVERIFY(dialog.findChild<QPushButton*>(QStringLiteral("send"))->isEnabled());
}

void TstSendPrDialog::sendIsDisabledWhenNothingToSend()
{
    protocol::PullRequest pr;
    pr.id = QStringLiteral("p2");
    pr.spaceId = QStringLiteral("s1");
    pr.repo = QStringLiteral("acme/demo-app");
    pr.number = 1;
    review::SendPrDialog dialog(pr, QStringLiteral("claude"));

    QVERIFY(dialog.prompt().isEmpty());
    QVERIFY(!dialog.findChild<QPushButton*>(QStringLiteral("send"))->isEnabled());
    QLabel* hint = nullptr;
    for (QLabel* label : dialog.findChildren<QLabel*>()) {
        if (label->text().startsWith(QStringLiteral("Nothing to send"))) {
            hint = label;
        }
    }
    QVERIFY(hint);
    QVERIFY(!hint->isHidden());
}

void TstSendPrDialog::clearingThePreviewDisablesSend()
{
    review::SendPrDialog dialog(failingPullRequest(), QStringLiteral("claude"));
    QPushButton* send = dialog.findChild<QPushButton*>(QStringLiteral("send"));
    QPlainTextEdit* preview = dialog.findChild<QPlainTextEdit*>();

    preview->setPlainText(QStringLiteral("   "));
    QVERIFY(!send->isEnabled());

    preview->setPlainText(QStringLiteral("Please fix the build."));
    QVERIFY(send->isEnabled());
    QCOMPARE(dialog.prompt(), QStringLiteral("Please fix the build."));
}

QTEST_MAIN(TstSendPrDialog)
#include "tst_sendprdialog.moc"
