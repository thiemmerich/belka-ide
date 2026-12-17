#include "app/language.h"
#include "backend/belkabackend.h"

#include <QCoreApplication>
#include <QJsonObject>
#include <QTest>

class TstTranslations : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void dialogFrameCancelIsPortuguese();
    void settingsRestartNoticeIsPortuguese();
    void pluralArgumentIsPortuguese();
    void zeroCountIsPluralInPortuguese();
    void gitFileCountKeepsZeroPlural();
    void serverErrorKeyIsPortuguese();
    void serverErrorWithoutKeyKeepsMessage();
    void englishLoadsItsPluralForms();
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

void TstTranslations::gitFileCountKeepsZeroPlural()
{
    QCOMPARE(QCoreApplication::translate("belka::app::GitToolView", "0 files"), QStringLiteral("0 arquivos"));
    QCOMPARE(QCoreApplication::translate("belka::app::GitToolView", "%n file(s)", nullptr, 1), QStringLiteral("1 arquivo"));
    QCOMPARE(QCoreApplication::translate("belka::app::GitToolView", "%n file(s)", nullptr, 3), QStringLiteral("3 arquivos"));
}

void TstTranslations::serverErrorKeyIsPortuguese()
{
    const QJsonObject notFound {{QStringLiteral("code"), QStringLiteral("not_found")},
                                {QStringLiteral("key"), QStringLiteral("terminal_not_found")},
                                {QStringLiteral("message"), QStringLiteral("terminal not found")}};
    QCOMPARE(belka::backend::serverErrorText(notFound), QStringLiteral("terminal não encontrado"));

    const QJsonObject unknown {{QStringLiteral("code"), QStringLiteral("bad_request")},
                               {QStringLiteral("key"), QStringLiteral("unknown_method")},
                               {QStringLiteral("message"), QStringLiteral("unknown method: note.list")}};
    QCOMPARE(belka::backend::serverErrorText(unknown), QStringLiteral("método desconhecido: note.list"));
}

void TstTranslations::serverErrorWithoutKeyKeepsMessage()
{
    const QJsonObject legacy {{QStringLiteral("code"), QStringLiteral("not_found")},
                              {QStringLiteral("message"), QStringLiteral("terminal não encontrado")}};
    QCOMPARE(belka::backend::serverErrorText(legacy), QStringLiteral("terminal não encontrado"));

    const QJsonObject unknownKey {{QStringLiteral("code"), QStringLiteral("not_found")},
                                  {QStringLiteral("key"), QStringLiteral("key_from_the_future")},
                                  {QStringLiteral("message"), QStringLiteral("something new")}};
    QCOMPARE(belka::backend::serverErrorText(unknownKey), QStringLiteral("something new"));
}

void TstTranslations::englishLoadsItsPluralForms()
{
    belka::app::language::install(QCoreApplication::instance(), QStringLiteral("en"));
    QCOMPARE(QCoreApplication::translate("belka::app::ActivityView", "%n agent(s)", nullptr, 2), QStringLiteral("2 agents"));
    QCOMPARE(QCoreApplication::translate("belka::app::ActivityView", "%n agent(s)", nullptr, 1), QStringLiteral("1 agent"));
}

QTEST_MAIN(TstTranslations)
#include "tst_translations.moc"
