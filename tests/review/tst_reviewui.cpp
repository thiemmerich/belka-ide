#include "review/commentpopover.h"
#include "review/reviewsession.h"
#include "review/sendreviewdialog.h"
#include "../app/comboprobe.h"
#include "theme/theme.h"

#include <QComboBox>
#include <QDir>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalSpy>
#include <QTest>

namespace belka::review {

namespace theme = belka::theme;

namespace {

void fillTwoComments(ReviewSession& session)
{
    session.add(QStringLiteral("p1"), QStringLiteral("src/a.cpp"), 3, QStringLiteral("int a = 1;"),
                QStringLiteral("Use constante."));
    session.add(QStringLiteral("p1"), QStringLiteral("src/b.cpp"), 0, QStringLiteral("#include <x>"),
                QStringLiteral("Remova include."));
}

QPushButton* findButton(QWidget* parent, const QString& text)
{
    for (QPushButton* button : parent->findChildren<QPushButton*>()) {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

}

class TstReviewUi : public QObject {
    Q_OBJECT

private slots:
    void popoverSubmitsComment();
    void popoverDisablesSubmitWhenEmpty();
    void dialogSendsToAgentWhenFree();
    void dialogForcesPullRequestWhenAgentBlocked();
    void dialogSavesScreenshots();
    void preselectsAgentInsideWorktree();
    void preselectsNearestAncestorAgent();
    void preselectsFirstAgentWhenUnrelated();
    void dialogHeaderNamesWorktreeWhenAgentIsOutside();
    void dialogOmitsHeaderWhenAgentIsInside();
    void dialogDisablesAgentWhenSpaceHasNoAgent();
    void agentComboIsDark();
};

void TstReviewUi::popoverSubmitsComment()
{
    CommentPopover popover;
    popover.open(QStringLiteral("src/a.cpp"), 3, QStringLiteral("int a = 1;"), QPoint(10, 10));

    QSignalSpy spy(&popover, &CommentPopover::submitted);
    popover.setText(QStringLiteral("ok"));
    QPushButton* submit = findButton(&popover, QStringLiteral("Add to review"));
    QVERIFY(submit);
    QVERIFY(submit->isEnabled());
    submit->click();

    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().at(0).toString(), QStringLiteral("src/a.cpp"));
    QCOMPARE(spy.first().at(1).toInt(), 3);
    QCOMPARE(spy.first().at(2).toString(), QStringLiteral("int a = 1;"));
    QCOMPARE(spy.first().at(3).toString(), QStringLiteral("ok"));
}

void TstReviewUi::popoverDisablesSubmitWhenEmpty()
{
    CommentPopover popover;
    popover.open(QStringLiteral("src/a.cpp"), 0, {}, QPoint(0, 0));

    QPushButton* submit = findButton(&popover, QStringLiteral("Add to review"));
    QVERIFY(submit);
    QVERIFY(!submit->isEnabled());

    popover.setText(QStringLiteral("   "));
    QVERIFY(!submit->isEnabled());

    popover.setText(QStringLiteral("agora sim"));
    QVERIFY(submit->isEnabled());
}

void TstReviewUi::dialogSendsToAgentWhenFree()
{
    ReviewSession session;
    fillTwoComments(session);
    SendReviewDialog dialog(session, QStringLiteral("p1"), QStringLiteral("claude"), false);

    QCOMPARE(dialog.destination(), SendReviewDialog::Destination::Agent);
    QCOMPARE(dialog.previewText(), session.agentPrompt(QStringLiteral("p1")));
    QVERIFY(dialog.canSend());
}

void TstReviewUi::agentComboIsDark()
{
    theme::setAccent(theme::Accent::Yellow);
    ReviewSession session;
    fillTwoComments(session);
    SendReviewDialog dialog(session, QStringLiteral("p1"),
                            {{QStringLiteral("p1"), QStringLiteral("alpha"), QString(), false},
                             {QStringLiteral("p2"), QStringLiteral("beta"), QString(), false}},
                            QString());
    dialog.resize(640, 480);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* box = dialog.findChild<QComboBox*>();
    QVERIFY(box);
    QVERIFY(box->isVisible());
    box->setCurrentIndex(0);
    QVERIFY(nearColor(comboFieldColor(box), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(box, 1), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(box, 0), theme::accent()));
}

void TstReviewUi::dialogForcesPullRequestWhenAgentBlocked()
{
    ReviewSession session;
    fillTwoComments(session);
    SendReviewDialog dialog(session, QStringLiteral("p1"), QStringLiteral("claude"), true);

    QCOMPARE(dialog.destination(), SendReviewDialog::Destination::PullRequest);
    QVERIFY(!dialog.canSend());

    dialog.setPullRequestNumber(5);
    QVERIFY(dialog.canSend());

    dialog.setDestination(SendReviewDialog::Destination::Agent);
    QVERIFY(!dialog.canSend());
}

void TstReviewUi::dialogSavesScreenshots()
{
    const QByteArray outputDir = qgetenv("BELKA_REVIEW_SHOTS_DIR");
    if (outputDir.isEmpty())
        QSKIP("defina BELKA_REVIEW_SHOTS_DIR para gravar as capturas");

    ReviewSession session;
    fillTwoComments(session);

    CommentPopover popover;
    popover.open(QStringLiteral("src/a.cpp"), 3, QStringLiteral("int a = 1;"), QPoint(40, 40));
    popover.setText(QStringLiteral("Use constante em vez de literal."));
    QVERIFY(popover.grab().save(QDir(QString::fromUtf8(outputDir)).filePath(QStringLiteral("10-popover.png"))));

    SendReviewDialog dialog(session, QStringLiteral("p1"), QStringLiteral("claude"), true);
    dialog.setPullRequestNumber(5);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QVERIFY(dialog.grab().save(QDir(QString::fromUtf8(outputDir)).filePath(QStringLiteral("10-dialog.png"))));
}

void TstReviewUi::preselectsAgentInsideWorktree()
{
    const QList<AgentChoice> agents {
        {QStringLiteral("root"), QStringLiteral("harness"), QStringLiteral("/r"), false},
        {QStringLiteral("wt"), QStringLiteral("repo"), QStringLiteral("/r/.worktrees/x/Repo"), false},
    };
    QCOMPARE(SendReviewDialog::preselectedAgentIndex(agents, QStringLiteral("/r/.worktrees/x/Repo")), 1);
}

void TstReviewUi::preselectsNearestAncestorAgent()
{
    const QList<AgentChoice> agents {
        {QStringLiteral("root"), QStringLiteral("harness"), QStringLiteral("/r"), false},
        {QStringLiteral("mid"), QStringLiteral("outro"), QStringLiteral("/r/.worktrees/x"), false},
    };
    QCOMPARE(SendReviewDialog::preselectedAgentIndex(agents, QStringLiteral("/r/.worktrees/x/Repo")), 1);
    QCOMPARE(SendReviewDialog::preselectedAgentIndex(agents, QStringLiteral("/r/.worktrees/y/Repo")), 0);
}

void TstReviewUi::preselectsFirstAgentWhenUnrelated()
{
    const QList<AgentChoice> agents {
        {QStringLiteral("a"), QStringLiteral("a"), QStringLiteral("/one"), false},
        {QStringLiteral("b"), QStringLiteral("b"), QStringLiteral("/two"), false},
    };
    QCOMPARE(SendReviewDialog::preselectedAgentIndex(agents, QStringLiteral("/elsewhere/Repo")), 0);
    QCOMPARE(SendReviewDialog::preselectedAgentIndex({}, QStringLiteral("/elsewhere/Repo")), -1);
}

void TstReviewUi::dialogHeaderNamesWorktreeWhenAgentIsOutside()
{
    const QString worktree = QStringLiteral("/r/.worktrees/x/Repo");
    ReviewSession session;
    session.add(worktree, QStringLiteral("src/a.cpp"), 3, QStringLiteral("int a = 1;"), QStringLiteral("Use constante."));
    const QList<AgentChoice> agents {
        {QStringLiteral("root"), QStringLiteral("harness"), QStringLiteral("/r"), false},
        {QStringLiteral("wt"), QStringLiteral("repo"), worktree, false},
    };
    SendReviewDialog dialog(session, worktree, agents, worktree);

    QCOMPARE(dialog.selectedAgentPaneId(), QStringLiteral("wt"));
    QVERIFY(!dialog.agentPromptText().startsWith(QStringLiteral("Review of the worktree")));

    dialog.findChild<QComboBox*>()->setCurrentIndex(0);
    QCOMPARE(dialog.selectedAgentPaneId(), QStringLiteral("root"));
    QVERIFY(dialog.agentPromptText().startsWith(QStringLiteral("Review of the worktree %1:\n\n").arg(worktree)));
    QVERIFY(dialog.agentPromptText().endsWith(session.agentPrompt(worktree)));
    QCOMPARE(dialog.previewText(), dialog.agentPromptText());
}

void TstReviewUi::dialogOmitsHeaderWhenAgentIsInside()
{
    const QString worktree = QStringLiteral("/r/.worktrees/x/Repo");
    ReviewSession session;
    session.add(worktree, QStringLiteral("src/a.cpp"), 3, QStringLiteral("int a = 1;"), QStringLiteral("Use constante."));
    const QList<AgentChoice> agents {
        {QStringLiteral("wt"), QStringLiteral("repo"), worktree, false},
    };
    SendReviewDialog dialog(session, worktree, agents, worktree);

    QCOMPARE(dialog.agentPromptText(), session.agentPrompt(worktree));
}

void TstReviewUi::dialogDisablesAgentWhenSpaceHasNoAgent()
{
    const QString worktree = QStringLiteral("/r/.worktrees/x/Repo");
    ReviewSession session;
    session.add(worktree, QStringLiteral("src/a.cpp"), 3, QStringLiteral("int a = 1;"), QStringLiteral("Use constante."));
    SendReviewDialog dialog(session, worktree, {}, worktree);

    QVERIFY(!dialog.findChildren<QRadioButton*>().first()->isEnabled());
    QCOMPARE(dialog.destination(), SendReviewDialog::Destination::PullRequest);
    QVERIFY(dialog.selectedAgentPaneId().isEmpty());
    dialog.setDestination(SendReviewDialog::Destination::Agent);
    QVERIFY(!dialog.canSend());
}

}

QTEST_MAIN(belka::review::TstReviewUi)
#include "tst_reviewui.moc"
