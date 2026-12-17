#include "app/newagentdialog.h"
#include "backend/agentbackend.h"

#include <QComboBox>
#include <QDir>
#include <QTest>

using namespace belka::app;
namespace backend = belka::backend;
namespace herdr = belka::herdr;

namespace {

class PlainTerminalBackend : public backend::AgentBackend {
public:
    QString name() const override { return QStringLiteral("fake"); }
    void start() override {}
    bool isConnected() const override { return true; }
    const herdr::Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }
    void createSpace(const QString&, const QString&, backend::Done) override {}
    void renameSpace(const QString&, const QString&, backend::Done) override {}
    void createTerminal(const QString&, const QString&, const QString&, const QString&, backend::Done) override {}
    void renameTerminal(const QString&, const QString&, backend::Done) override {}
    void prompt(const QString&, const QString&, backend::Done) override {}
    bool supportsPlainTerminals() const override { return true; }

private:
    herdr::Snapshot m_snapshot;
};

}

class TstNewAgentDialog : public QObject {
    Q_OBJECT

private slots:
    void defaultFolderUsesFirstAgentCwd();
    void defaultFolderFallsBackToHome();
    void agentKindsIncludeClaudeFirst();
    void plainTerminalIsFirstAndDefault();
    void plainTerminalHasNoAgentKind();
    void withoutPlainTerminalsThereIsNoTerminalOption();
};

void TstNewAgentDialog::defaultFolderUsesFirstAgentCwd()
{
    herdr::Snapshot snapshot;
    herdr::Agent other;
    other.paneId = QStringLiteral("w2:p1");
    other.workspaceId = QStringLiteral("w2");
    other.cwd = QStringLiteral("/elsewhere");
    herdr::Agent noCwd;
    noCwd.paneId = QStringLiteral("w1:p1");
    noCwd.workspaceId = QStringLiteral("w1");
    herdr::Agent mine;
    mine.paneId = QStringLiteral("w1:p2");
    mine.workspaceId = QStringLiteral("w1");
    mine.cwd = QStringLiteral("/work/app");
    snapshot.agents = {other, noCwd, mine};
    QCOMPARE(newagent::defaultFolder(snapshot, QStringLiteral("w1")), QStringLiteral("/work/app"));
}

void TstNewAgentDialog::defaultFolderFallsBackToHome()
{
    herdr::Snapshot snapshot;
    QCOMPARE(newagent::defaultFolder(snapshot, QStringLiteral("w9")), QDir::homePath());
}

void TstNewAgentDialog::agentKindsIncludeClaudeFirst()
{
    const QStringList kinds = newagent::agentKinds();
    QCOMPARE(kinds.first(), QStringLiteral("claude"));
    QVERIFY(kinds.contains(QStringLiteral("amp")));
}

void TstNewAgentDialog::plainTerminalIsFirstAndDefault()
{
    PlainTerminalBackend backend;
    NewAgentDialog dialog(QDir::homePath(), nullptr, backend.supportsPlainTerminals());
    auto* kind = dialog.findChild<QComboBox*>();
    QVERIFY(kind);
    QCOMPARE(kind->itemText(0), QStringLiteral("Terminal"));
    QCOMPARE(kind->currentIndex(), 0);
    QCOMPARE(dialog.windowTitle(), QStringLiteral("New terminal"));
}

void TstNewAgentDialog::plainTerminalHasNoAgentKind()
{
    NewAgentDialog dialog(QDir::homePath(), nullptr, true);
    QCOMPARE(dialog.agentKind(), QString());
    QVERIFY(dialog.agentName().isEmpty());
}

void TstNewAgentDialog::withoutPlainTerminalsThereIsNoTerminalOption()
{
    NewAgentDialog dialog(QDir::homePath());
    auto* kind = dialog.findChild<QComboBox*>();
    QVERIFY(kind);
    QVERIFY(kind->findText(QStringLiteral("Terminal")) < 0);
    QCOMPARE(kind->itemText(0), QStringLiteral("claude"));
    QCOMPARE(dialog.agentKind(), QStringLiteral("claude"));
    QCOMPARE(dialog.windowTitle(), QStringLiteral("New agent"));
}

QTEST_MAIN(TstNewAgentDialog)
#include "tst_newagentdialog.moc"
