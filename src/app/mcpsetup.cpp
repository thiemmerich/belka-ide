#include "app/mcpsetup.h"

#include "backend/installedtools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace belka::app::mcp {

namespace {

constexpr auto kServerName = "belka";
constexpr auto kClaudeAgent = "claude";
constexpr auto kInstallCommand = "curl -fsSL https://github.com/thiemmerich/belka-ide/releases/latest/download/install.sh | bash";

QString tomlString(const QString& value)
{
    QString escaped = value;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QStringLiteral("\"%1\"").arg(escaped);
}

QJsonArray argsArray(const Launcher& launcher)
{
    QJsonArray args;
    for (const QString& arg : launcher.args)
        args.append(arg);
    return args;
}

QString tomlArgs(const Launcher& launcher)
{
    QStringList quoted;
    for (const QString& arg : launcher.args)
        quoted.append(tomlString(arg));
    return QStringLiteral("[%1]").arg(quoted.join(QStringLiteral(", ")));
}

}

Launcher launcher()
{
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!appImage.isEmpty() || backend::installed::runsFromInstall(appDir)) {
        const QString fixed = backend::installed::executable(QStringLiteral("belka-mcp"));
        if (!fixed.isEmpty())
            return {fixed, {}};
    }
    if (!appImage.isEmpty())
        return {appImage, {QStringLiteral("mcp")}};
    return {QDir::toNativeSeparators(appDir + QLatin1Char('/') + backend::installed::fileName(QStringLiteral("belka-mcp"))), {}};
}

bool isInstalled(const Launcher& launcher)
{
    return QFileInfo::exists(launcher.program);
}

bool installNeeded()
{
    return !qEnvironmentVariable("APPIMAGE").isEmpty()
           && backend::installed::executable(QStringLiteral("belka-mcp")).isEmpty();
}

QString installCommandText()
{
    return QLatin1String(kInstallCommand);
}

QString installNoticeText()
{
    return QCoreApplication::translate("McpSetup", "Install Belka with install.sh to connect the MCP:");
}

QString shellQuoted(const QString& text)
{
    static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9_./:=@+-]+$"));
    if (safe.match(text).hasMatch())
        return text;
    QString quoted = text;
    quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QStringLiteral("'%1'").arg(quoted);
}

QString commandText(const Launcher& launcher)
{
    QStringList parts{shellQuoted(launcher.program)};
    for (const QString& arg : launcher.args)
        parts.append(shellQuoted(arg));
    return parts.join(QLatin1Char(' '));
}

QString claudeAddCommandText(const Launcher& launcher)
{
    return QStringLiteral("claude mcp add --scope user %1 -- %2").arg(QLatin1String(kServerName), commandText(launcher));
}

QString codexSnippet(const Launcher& launcher)
{
    return QStringLiteral("[mcp_servers.%1]\ncommand = %2\nargs = %3\n")
        .arg(QLatin1String(kServerName), tomlString(launcher.program), tomlArgs(launcher));
}

QString geminiSnippet(const Launcher& launcher)
{
    QJsonObject server;
    server.insert(QStringLiteral("command"), launcher.program);
    server.insert(QStringLiteral("args"), argsArray(launcher));

    QJsonObject servers;
    servers.insert(QLatin1String(kServerName), server);

    QJsonObject root;
    root.insert(QStringLiteral("mcpServers"), servers);
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

QString hooksSnippet()
{
    return QString::fromUtf8(R"({
  "hooks": {
    "Notification": [
      { "hooks": [ { "type": "command", "command": "belka-server report --status blocked" } ] }
    ],
    "Stop": [
      { "hooks": [ { "type": "command", "command": "belka-server report --status done" } ] }
    ],
    "UserPromptSubmit": [
      { "hooks": [ { "type": "command", "command": "belka-server report --status working" } ] }
    ]
  }
}
)");
}

QString serverExecutable()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!qEnvironmentVariable("APPIMAGE").isEmpty() || backend::installed::runsFromInstall(appDir)) {
        const QString fixed = backend::installed::executable(QStringLiteral("belka-server"));
        if (!fixed.isEmpty())
            return fixed;
    }
    return QDir::toNativeSeparators(appDir + QLatin1Char('/') + backend::installed::fileName(QStringLiteral("belka-server")));
}

bool hooksAvailable()
{
#ifdef Q_OS_WIN
    return false;
#else
    return true;
#endif
}

QString agentSetupPromptText(const Launcher& launcher, const QString& agent)
{
    QString command = QStringLiteral("the command %1").arg(shellQuoted(launcher.program));
    if (launcher.args.isEmpty())
        command += QStringLiteral(" and no arguments");
    else
        command += QStringLiteral(" and the arguments %1").arg(launcher.args.join(QLatin1Char(' ')));

    QString prompt = QStringLiteral(
        "Set up the Belka IDE MCP server in this agent client. In your client's MCP configuration, "
        "at user scope (applies to all projects), register a server named belka, of type stdio, "
        "with %1. Do not change anything else in the configuration. After registering, tell the person that this "
        "session must be restarted to load the server.")
                      .arg(command);
    if (agent == QLatin1String(kClaudeAgent) && hooksAvailable()) {
        const QString server = shellQuoted(serverExecutable());
        prompt += QStringLiteral(
            " Since this agent is Claude Code, also add to ~/.claude/settings.json, inside hooks, "
            "these three entries, alongside the existing ones and without deleting anything; each one is a group "
            "{\"hooks\": [{\"type\": \"command\", \"command\": \"...\"}]} in the event's list. Notification: "
            "%1 report --status blocked. Stop: %1 report --status done. UserPromptSubmit: "
            "%1 report --status working. If one already exists, do not duplicate it.")
                      .arg(server);
    }
    return prompt;
}

}
