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
    QCOMPARE(QCoreApplication::translate("belka::review::SendReviewDialog", "Enviar (%1)").arg(3),
             QStringLiteral("Enviar (3)"));
}

QTEST_MAIN(TstTranslations)
#include "tst_translations.moc"
