#include "app/language.h"

#include <QSettings>
#include <QTest>

using namespace belka::app::language;

class TstLanguage : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanup();
    void explicitSettingWins();
    void systemUsesFirstKnownUiLanguage();
    void systemFallsBackToEnglish();
    void unknownSettingBehavesLikeSystem();
    void settingPersists();
};

void TstLanguage::initTestCase()
{
    QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide")).clear();
}

void TstLanguage::cleanup()
{
    QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide")).clear();
}

void TstLanguage::explicitSettingWins()
{
    QCOMPARE(resolve(QStringLiteral("pt_BR"), {QStringLiteral("en-US")}), QStringLiteral("pt_BR"));
    QCOMPARE(resolve(QStringLiteral("en"), {QStringLiteral("pt-BR")}), QStringLiteral("en"));
}

void TstLanguage::systemUsesFirstKnownUiLanguage()
{
    QCOMPARE(resolve(QStringLiteral("system"), {QStringLiteral("pt-BR"), QStringLiteral("en-US")}), QStringLiteral("pt_BR"));
    QCOMPARE(resolve(QStringLiteral("system"), {QStringLiteral("fr-FR"), QStringLiteral("en_US")}), QStringLiteral("en"));
    QCOMPARE(resolve(QStringLiteral("system"), {QStringLiteral("fr-FR"), QStringLiteral("pt-PT")}), QStringLiteral("pt_BR"));
}

void TstLanguage::systemFallsBackToEnglish()
{
    QCOMPARE(resolve(QStringLiteral("system"), {QStringLiteral("fr-FR"), QStringLiteral("de")}), QStringLiteral("en"));
    QCOMPARE(resolve(QStringLiteral("system"), {}), QStringLiteral("en"));
}

void TstLanguage::unknownSettingBehavesLikeSystem()
{
    QCOMPARE(resolve(QStringLiteral("klingon"), {QStringLiteral("pt-BR")}), QStringLiteral("pt_BR"));
    QCOMPARE(resolve(QStringLiteral("klingon"), {}), QStringLiteral("en"));
}

void TstLanguage::settingPersists()
{
    QCOMPARE(storedSetting(), QStringLiteral("system"));
    setStoredSetting(QStringLiteral("pt_BR"));
    QCOMPARE(storedSetting(), QStringLiteral("pt_BR"));
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    QCOMPARE(settings.value(QStringLiteral("appearance/language")).toString(), QStringLiteral("pt_BR"));
}

QTEST_MAIN(TstLanguage)
#include "tst_language.moc"
