#include "app/foldertrust.h"

#include <QFile>
#include <QTest>

using belka::app::nextTrustStep;
using belka::app::TrustStep;

namespace {

QString fixture(const char* name)
{
    QFile file(QString(BELKA_FIXTURES_DIR) + QLatin1Char('/') + QLatin1String(name));
    file.open(QIODevice::ReadOnly);
    return QString::fromUtf8(file.readAll());
}

}

class TestFolderTrust : public QObject {
    Q_OBJECT

private slots:
    void numberedDialogTypesOne() { QCOMPARE(nextTrustStep(fixture("claude-trust.txt")), TrustStep::TypeOne); }
    void menuStartsOnNoAndMovesDown() { QCOMPARE(nextTrustStep(fixture("claude-trust-menu.txt")), TrustStep::MoveDown); }
    void menuOnYesConfirms()
    {
        QString screen = fixture("claude-trust-menu.txt");
        screen.replace(QStringLiteral("❯ No"), QStringLiteral("  No"));
        screen.replace(QStringLiteral("  Yes"), QStringLiteral("❯ Yes"));
        QCOMPARE(nextTrustStep(screen), TrustStep::Confirm);
    }
    void otherScreensDoNothing()
    {
        QCOMPARE(nextTrustStep(fixture("claude-blocked.txt")), TrustStep::None);
        QCOMPARE(nextTrustStep(QString()), TrustStep::None);
    }
    void trustTextAboveAnotherDialogDoesNothing()
    {
        const QString permission = QStringLiteral("\n Do you want to proceed?\n ❯ 1. Yes\n   2. No\n\n Esc to cancel");
        const QString warning = QStringLiteral("\n ❯ 1. No, exit\n   2. Yes, I accept\n\n Enter to confirm · Esc to cancel");
        for (const char* name : {"claude-trust.txt", "claude-trust-menu.txt"}) {
            QCOMPARE(nextTrustStep(fixture(name) + permission), TrustStep::None);
            QCOMPARE(nextTrustStep(fixture(name) + warning), TrustStep::None);
        }
    }
};

QTEST_GUILESS_MAIN(TestFolderTrust)
#include "tst_foldertrust.moc"
