#include "app/closespacedialog.h"

#include <QDialog>
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QTest>
#include <QTimer>

namespace model = belka::model;
using belka::app::CloseSpaceDialog;
using belka::app::closeSpaceNotesText;
using belka::app::closeSpaceTerminalsHtml;

namespace {

model::Agent agentNamed(const QString& title, model::AgentStatus status)
{
    model::Agent agent;
    agent.paneId = title;
    agent.workspaceId = QStringLiteral("w1");
    agent.title = title;
    agent.status = status;
    return agent;
}

QList<model::Agent> manyAgents(int count)
{
    QList<model::Agent> agents;
    for (int i = 0; i < count; ++i)
        agents.append(agentNamed(QStringLiteral("agent-%1").arg(i), model::AgentStatus::Idle));
    return agents;
}

}

class TstCloseSpaceDialog : public QObject {
    Q_OBJECT

private slots:
    void htmlMarksWorkingAndBlockedAgents();
    void htmlEscapesTitles();
    void htmlLimitsListToEight();
    void dialogDefaultsToCancel();
    void dialogWithoutTerminalsHasOnlyFilesLine();
    void notesTextCountsPostIts();
    void dialogShowsNotesLineOnlyWithNotes();
    void confirmAccepts();
    void cancelRejects();
    void dialogSnapshot();
};

void TstCloseSpaceDialog::htmlMarksWorkingAndBlockedAgents()
{
    const QString html = closeSpaceTerminalsHtml({agentNamed(QStringLiteral("alpha"), model::AgentStatus::Working),
                                                  agentNamed(QStringLiteral("beta"), model::AgentStatus::Blocked),
                                                  agentNamed(QStringLiteral("gamma"), model::AgentStatus::Idle)});
    QVERIFY(html.contains(QStringLiteral("The 3 terminal(s) of this space")));
    QVERIFY(html.contains(QStringLiteral("alpha (working)")));
    QVERIFY(html.contains(QStringLiteral("beta (blocked)")));
    QVERIFY(!html.contains(QStringLiteral("gamma (")));
    QVERIFY(html.toLower().contains(QStringLiteral("#e5a23b")));
}

void TstCloseSpaceDialog::htmlEscapesTitles()
{
    const QString html = closeSpaceTerminalsHtml({agentNamed(QStringLiteral("<b>x</b>"), model::AgentStatus::Idle)});
    QVERIFY(html.contains(QStringLiteral("&lt;b&gt;x&lt;/b&gt;")));
    QVERIFY(!html.contains(QStringLiteral("<b>x")));
}

void TstCloseSpaceDialog::htmlLimitsListToEight()
{
    const QString html = closeSpaceTerminalsHtml(manyAgents(10));
    QCOMPARE(html.count(QStringLiteral("<div>")), 8);
    QVERIFY(html.contains(QStringLiteral("and 2 more")));
    QVERIFY(html.contains(QStringLiteral("The 10 terminal(s)")));
    QVERIFY(closeSpaceTerminalsHtml({}).isEmpty());
}

void TstCloseSpaceDialog::dialogDefaultsToCancel()
{
    CloseSpaceDialog dialog(QStringLiteral("demo"), {agentNamed(QStringLiteral("alpha"), model::AgentStatus::Blocked)});
    QCOMPARE(dialog.windowTitle(), QStringLiteral("Close the space demo?"));
    QVERIFY(dialog.findChild<QPushButton*>(QStringLiteral("cancelCloseSpace"))->isDefault());
    QVERIFY(!dialog.findChild<QPushButton*>(QStringLiteral("confirmCloseSpace"))->isDefault());
    auto* body = dialog.findChild<QLabel*>(QStringLiteral("closeSpaceTerminals"));
    QVERIFY(body);
    QVERIFY(body->text().contains(QStringLiteral("(blocked)")));
    QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("closeSpaceFiles")));
}

void TstCloseSpaceDialog::dialogWithoutTerminalsHasOnlyFilesLine()
{
    CloseSpaceDialog dialog(QStringLiteral("vazio"), {});
    QVERIFY(!dialog.findChild<QLabel*>(QStringLiteral("closeSpaceTerminals")));
    QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("closeSpaceFiles")));
}

void TstCloseSpaceDialog::notesTextCountsPostIts()
{
    QVERIFY(closeSpaceNotesText(0).isEmpty());
    QCOMPARE(closeSpaceNotesText(1), QStringLiteral("1 board note(s) of this space will also be deleted."));
    QCOMPARE(closeSpaceNotesText(3), QStringLiteral("3 board note(s) of this space will also be deleted."));
}

void TstCloseSpaceDialog::dialogShowsNotesLineOnlyWithNotes()
{
    CloseSpaceDialog withNotes(QStringLiteral("demo"), {}, 2);
    auto* line = withNotes.findChild<QLabel*>(QStringLiteral("closeSpaceNotes"));
    QVERIFY(line);
    QCOMPARE(line->text(), QStringLiteral("2 board note(s) of this space will also be deleted."));

    CloseSpaceDialog without(QStringLiteral("demo"), {}, 0);
    QVERIFY(!without.findChild<QLabel*>(QStringLiteral("closeSpaceNotes")));
}

void TstCloseSpaceDialog::confirmAccepts()
{
    CloseSpaceDialog dialog(QStringLiteral("demo"), {});
    QTimer::singleShot(0, &dialog, [&dialog] {
        dialog.findChild<QPushButton*>(QStringLiteral("confirmCloseSpace"))->click();
    });
    QCOMPARE(dialog.exec(), static_cast<int>(QDialog::Accepted));
}

void TstCloseSpaceDialog::cancelRejects()
{
    CloseSpaceDialog dialog(QStringLiteral("demo"), {});
    QTimer::singleShot(0, &dialog, [&dialog] {
        dialog.findChild<QPushButton*>(QStringLiteral("cancelCloseSpace"))->click();
    });
    QCOMPARE(dialog.exec(), static_cast<int>(QDialog::Rejected));
}

void TstCloseSpaceDialog::dialogSnapshot()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar o PNG do diálogo de fechar space");

    CloseSpaceDialog dialog(QStringLiteral("demo-app"),
                            {agentNamed(QStringLiteral("alpha"), model::AgentStatus::Working),
                             agentNamed(QStringLiteral("beta"), model::AgentStatus::Blocked),
                             agentNamed(QStringLiteral("gamma"), model::AgentStatus::Idle)});
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QTest::qWait(50);
    QVERIFY(dialog.grab().save(QDir(dir).filePath(QStringLiteral("72-close-space-dialog.png"))));
}

QTEST_MAIN(TstCloseSpaceDialog)
#include "tst_closespacedialog.moc"
