#pragma once

#include <QString>
#include <QStringList>

class QCoreApplication;

namespace belka::app::language {

QString storedSetting();
void setStoredSetting(const QString& value);

// Returns "pt_BR" or "en". Unknown settings count as "system".
QString resolve(const QString& setting, const QStringList& uiLanguages);

// Installs the Qt and Belka translators; nothing for "en", the source language.
void install(QCoreApplication* app, const QString& resolved);

// Reads the stored setting and the system languages, then installs.
void installFromSettings(QCoreApplication* app);

}
