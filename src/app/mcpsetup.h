#pragma once

#include <QString>
#include <QStringList>

namespace belka::app::mcp {

struct Launcher {
    QString program;
    QStringList args;
};

Launcher launcher();
bool isInstalled(const Launcher& launcher);
bool installNeeded();
QString installCommandText();
QString installNoticeText();
QString shellQuoted(const QString& text);
QString commandText(const Launcher& launcher);
QString claudeAddCommandText(const Launcher& launcher);
QString codexSnippet(const Launcher& launcher);
QString geminiSnippet(const Launcher& launcher);
bool hooksAvailable();
QString hooksSnippet();
QString serverExecutable();
QString agentSetupPromptText(const Launcher& launcher, const QString& agent);

}
