#include "language.h"

#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QSettings>
#include <QTranslator>

namespace belka::app::language {

namespace {
constexpr auto kKey = "appearance/language";
}

QString storedSetting()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    return settings.value(QLatin1String(kKey), QStringLiteral("system")).toString();
}

void setStoredSetting(const QString& value)
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.setValue(QLatin1String(kKey), value);
}

QString resolve(const QString& setting, const QStringList& uiLanguages)
{
    if (setting == QLatin1String("pt_BR") || setting == QLatin1String("en"))
        return setting;
    for (QString name : uiLanguages) {
        name.replace(QLatin1Char('-'), QLatin1Char('_'));
        if (name.startsWith(QLatin1String("pt")))
            return QStringLiteral("pt_BR");
        if (name.startsWith(QLatin1String("en")))
            return QStringLiteral("en");
    }
    return QStringLiteral("en");
}

void install(QCoreApplication* app, const QString& resolved)
{
    const QLocale locale(resolved);

    if (resolved != QLatin1String("en")) {
        auto* qtTranslator = new QTranslator(app);
        if (qtTranslator->load(locale, QStringLiteral("qtbase"), QStringLiteral("_"),
                               QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
            app->installTranslator(qtTranslator);
        } else {
            delete qtTranslator;
        }
    }

    auto* belkaTranslator = new QTranslator(app);
    if (belkaTranslator->load(locale, QStringLiteral("belka"), QStringLiteral("_"), QStringLiteral(":/i18n"))) {
        app->installTranslator(belkaTranslator);
    } else {
        delete belkaTranslator;
    }
}

void installFromSettings(QCoreApplication* app)
{
    install(app, resolve(storedSetting(), QLocale::system().uiLanguages()));
}

}
