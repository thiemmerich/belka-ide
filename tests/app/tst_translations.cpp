#include "app/language.h"

#include <QCoreApplication>
#include <QTest>

class TstTranslations : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void dialogFrameCancelIsPortuguese();
    void settingsRestartNoticeIsPortuguese();
    void pluralArgumentIsPortuguese();
    void zeroCountIsPluralInPortuguese();
};

void TstTranslations::initTestCase()
{
    belka::app::language::install(QCoreApplication::instance(), QStringLiteral("pt_BR"));
}

void TstTranslations::dialogFrameCancelIsPortuguese()
{
    QCOMPARE(QCoreApplication::translate("DialogFrame", "Cancel"), QStringLiteral("Cancelar"));
}

void TstTranslations::settingsRestartNoticeIsPortuguese()
{
    QCOMPARE(QCoreApplication::translate("belka::app::SettingsView", "Restart Belka to apply"),
             QStringLiteral("Reinicie a Belka para aplicar"));
}

void TstTranslations::pluralArgumentIsPortuguese()
{
    QCOMPARE(QCoreApplication::translate("belka::review::SendReviewDialog", "Send (%1)").arg(3),
             QStringLiteral("Enviar (3)"));
}

void TstTranslations::zeroCountIsPluralInPortuguese()
{
    QCOMPARE(QCoreApplication::translate("ImportDialog", "0 agents"), QStringLiteral("0 agentes"));
    QCOMPARE(QCoreApplication::translate("belka::app::ImportDialog", "0 spaces imported"), QStringLiteral("0 spaces importados"));
    QCOMPARE(QCoreApplication::translate("ImportDialog", "%n agent(s)", nullptr, 1), QStringLiteral("1 agente"));
    QCOMPARE(QCoreApplication::translate("ImportDialog", "%n agent(s)", nullptr, 2), QStringLiteral("2 agentes"));
}

QTEST_MAIN(TstTranslations)
#include "tst_translations.moc"
