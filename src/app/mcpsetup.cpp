#include "app/mcpsetup.h"

#include "backend/installedtools.h"

#include <QCoreApplication>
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
    return {appDir + QStringLiteral("/belka-mcp"), {}};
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
    return QStringLiteral("Instale a Belka com o install.sh para ligar o MCP:");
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
    return appDir + QStringLiteral("/belka-server");
}

QString agentSetupPromptText(const Launcher& launcher, const QString& agent)
{
    QString command = QStringLiteral("o comando %1").arg(shellQuoted(launcher.program));
    if (launcher.args.isEmpty())
        command += QStringLiteral(" e nenhum argumento");
    else
        command += QStringLiteral(" e os argumentos %1").arg(launcher.args.join(QLatin1Char(' ')));

    QString prompt = QStringLiteral(
        "Configure o servidor MCP da Belka IDE neste cliente de agente. Na configuração de MCP do seu cliente, "
        "em escopo de usuário (vale para todos os projetos), registre um servidor chamado belka, do tipo stdio, "
        "com %1. Não mexa em mais nada da configuração. Depois de registrar, avise a pessoa de que esta sessão "
        "precisa ser reiniciada para carregar o servidor.")
                      .arg(command);
    if (agent == QLatin1String(kClaudeAgent)) {
        const QString server = shellQuoted(serverExecutable());
        prompt += QStringLiteral(
            " Como este agente é o Claude Code, acrescente também em ~/.claude/settings.json, dentro de hooks, "
            "estas três entradas, somando às que já existirem e sem apagar nada; cada uma é um grupo "
            "{\"hooks\": [{\"type\": \"command\", \"command\": \"...\"}]} na lista do evento. Notification: "
            "%1 report --status blocked. Stop: %1 report --status done. UserPromptSubmit: "
            "%1 report --status working. Se alguma já existir, não duplique.")
                      .arg(server);
    }
    return prompt;
}

}
