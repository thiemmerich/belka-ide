#include "server/agentdetector.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

#include <cstring>

#if defined(Q_OS_WIN)
#include "server/processinfo_win.h"
#elif defined(Q_OS_MACOS)
#include <libproc.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

#include <utility>

namespace belka::server {

namespace {

constexpr int kReportWindowSeconds = 30;
constexpr qint64 kGenericWorkingMs = 2000;

#if defined(Q_OS_WIN)

QString executableNameOf(qint64 pid)
{
    return winproc::imageName(pid);
}

QStringList commandLineOf(qint64 pid)
{
    return winproc::commandLine(pid);
}

#else

QString readProcFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromLocal8Bit(file.readAll());
}

QString executableNameOf(qint64 pid)
{
#if defined(Q_OS_MACOS)
    char buffer[PROC_PIDPATHINFO_MAXSIZE];
    if (proc_pidpath(static_cast<pid_t>(pid), buffer, sizeof buffer) <= 0)
        return {};
    return QFileInfo(QString::fromLocal8Bit(buffer)).fileName();
#else
    return readProcFile(QStringLiteral("/proc/%1/comm").arg(pid)).trimmed();
#endif
}

QStringList commandLineOf(qint64 pid)
{
#if defined(Q_OS_MACOS)
    int mib[3] = {CTL_KERN, KERN_PROCARGS2, static_cast<int>(pid)};
    size_t size = 0;
    if (sysctl(mib, 3, nullptr, &size, nullptr, 0) != 0 || size == 0)
        return {};
    QByteArray buffer(static_cast<qsizetype>(size), Qt::Uninitialized);
    if (sysctl(mib, 3, buffer.data(), &size, nullptr, 0) != 0)
        return {};
    buffer.resize(static_cast<qsizetype>(size));
    return commandLineFromKernArgs(buffer);
#else
    const QString raw = readProcFile(QStringLiteral("/proc/%1/cmdline").arg(pid));
    return raw.split(QLatin1Char('\0'), Qt::SkipEmptyParts);
#endif
}

#endif

int optionNumber(const QString& line)
{
    static const QRegularExpression option(QStringLiteral(R"(^\s*(?:\x{276F}\s*)?([12])\.)"));
    const QRegularExpressionMatch match = option.match(line);
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

bool agentMovedOn(const QStringList& lines, qsizetype from)
{
    bool afterRule = false;
    for (qsizetype i = from; i < lines.size(); ++i) {
        const QString text = lines.at(i).simplified();
        if (text.contains(QLatin1String("esc to interrupt")))
            return true;
        if (text.isEmpty())
            continue;
        const bool prompt = text.startsWith(QChar(0x276F)) || text.startsWith(QLatin1Char('>'));
        if (afterRule && prompt && optionNumber(text) == 0)
            return true;
        afterRule = text.startsWith(QString(3, QChar(0x2500)));
    }
    return false;
}

bool hasPermissionDialog(const QStringList& lines)
{
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString& line = lines.at(i);
        if (!line.contains(QLatin1String("Do you want to")) && !line.contains(QLatin1String("Would you like to")))
            continue;
        bool sawFirstOption = false;
        for (qsizetype j = i + 1; j < lines.size(); ++j) {
            const int number = optionNumber(lines.at(j));
            if (!sawFirstOption && number == 1)
                sawFirstOption = true;
            else if (sawFirstOption && number == 2 && !agentMovedOn(lines, j + 1))
                return true;
        }
    }
    return false;
}

bool endsWithConfirmFooter(const QStringList& lines)
{
    for (const QString& line : lines.mid(qMax<qsizetype>(0, lines.size() - 2))) {
        if (line.trimmed().startsWith(QLatin1String("enter to confirm"), Qt::CaseInsensitive))
            return true;
    }
    return false;
}

bool hasTrustDialog(const QStringList& lines)
{
    if (!endsWithConfirmFooter(lines))
        return false;
    bool sawQuestion = false;
    for (const QString& line : lines) {
        if (line.contains(QLatin1String("Do you trust the files in this folder?")))
            return true;
        if (line.trimmed() == QLatin1String("Trust this folder?"))
            sawQuestion = true;
        else if (sawQuestion && line.contains(QLatin1String("Yes, I trust this folder")))
            return true;
    }
    return false;
}

QString baseNameOf(const QString& path)
{
    const qsizetype separator = qMax(path.lastIndexOf(QLatin1Char('/')), path.lastIndexOf(QLatin1Char('\\')));
    QString name = path.mid(separator + 1);
    if (name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        name.chop(4);
    return name;
}

QString scriptNameOf(const QString& path)
{
    QString name = baseNameOf(path);
    for (const char* extension : {".js", ".mjs", ".cjs", ".py"}) {
        if (name.endsWith(QLatin1String(extension))) {
            name.chop(static_cast<qsizetype>(std::strlen(extension)));
            break;
        }
    }
    return name;
}

bool isInterpreter(const QString& program)
{
    static const QStringList interpreters = {
        QStringLiteral("node"), QStringLiteral("nodejs"), QStringLiteral("bun"), QStringLiteral("deno"),
        QStringLiteral("python"), QStringLiteral("python3"),
    };
    return interpreters.contains(program);
}

}

QStringList commandLineFromKernArgs(const QByteArray& buffer)
{
    const qsizetype end = buffer.size();
    if (end < static_cast<qsizetype>(sizeof(int)))
        return {};
    int argc = 0;
    std::memcpy(&argc, buffer.constData(), sizeof argc);

    qsizetype pos = sizeof argc;
    while (pos < end && buffer.at(pos) != '\0')
        ++pos;
    while (pos < end && buffer.at(pos) == '\0')
        ++pos;

    QStringList arguments;
    for (int i = 0; i < argc && pos < end; ++i) {
        const qsizetype start = pos;
        while (pos < end && buffer.at(pos) != '\0')
            ++pos;
        arguments.append(QString::fromLocal8Bit(buffer.mid(start, pos - start)));
        ++pos;
    }
    return arguments;
}

QString foregroundCwd(qint64 pid)
{
    if (pid <= 0)
        return {};
#if defined(Q_OS_WIN)
    return {}; // sem API documentada para o diretório de outro processo: vale o do terminal
#elif defined(Q_OS_MACOS)
    proc_vnodepathinfo info {};
    if (proc_pidinfo(static_cast<pid_t>(pid), PROC_PIDVNODEPATHINFO, 0, &info, sizeof info) <= 0)
        return {};
    return QString::fromLocal8Bit(info.pvi_cdir.vip_path);
#else
    return QFile::symLinkTarget(QStringLiteral("/proc/%1/cwd").arg(pid));
#endif
}

QString foregroundProcessName(qint64 pid)
{
    if (pid <= 0)
        return {};

    const QString name = executableNameOf(pid);
    if (!agentForProcess(name).isEmpty())
        return name;
    const QString agent = agentFromCommandLine(commandLineOf(pid));
    return agent.isEmpty() ? name : agent;
}

QString agentFromCommandLine(const QStringList& arguments)
{
    if (arguments.isEmpty())
        return {};

    for (const QString& argument : arguments) {
        const QString path = QString(argument).replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (path.contains(QLatin1String("@anthropic-ai/claude-code")))
            return QStringLiteral("claude");
    }

    const QString program = baseNameOf(arguments.first());
    const QString direct = agentForProcess(program);
    if (!direct.isEmpty() || !isInterpreter(program))
        return direct;

    for (qsizetype i = 1; i < arguments.size(); ++i) {
        const QString& argument = arguments.at(i);
        if (argument == QLatin1String("-m") && i + 1 < arguments.size())
            return agentForProcess(arguments.at(i + 1));
        if (!argument.startsWith(QLatin1Char('-')))
            return agentForProcess(scriptNameOf(argument));
    }
    return {};
}

bool commandLineIsClaude(const QStringList& arguments)
{
    return agentFromCommandLine(arguments) == QLatin1String("claude");
}

QString agentForProcess(const QString& processName)
{
    static const QHash<QString, QString> agents = {
        {QStringLiteral("claude"), QStringLiteral("claude")},
        {QStringLiteral("codex"), QStringLiteral("codex")},
        {QStringLiteral("gemini"), QStringLiteral("gemini")},
        {QStringLiteral("opencode"), QStringLiteral("opencode")},
        {QStringLiteral("aider"), QStringLiteral("aider")},
        {QStringLiteral("cursor-agent"), QStringLiteral("cursor-agent")},
        {QStringLiteral("amp"), QStringLiteral("amp")},
        {QStringLiteral("goose"), QStringLiteral("goose")},
        {QStringLiteral("qwen"), QStringLiteral("qwen")},
    };
    return agents.value(processName);
}

namespace {

struct BypassArgument {
    QString flag;
    QString value;
};

bool matchesBypass(const BypassArgument& rule, const QStringList& command, qsizetype index)
{
    const QString& argument = command.at(index);
    const qsizetype equals = argument.indexOf(QLatin1Char('='));
    const QString name = equals < 0 ? argument : argument.left(equals);
    if (name != rule.flag)
        return false;
    if (rule.value.isEmpty())
        return true;
    if (equals >= 0)
        return argument.mid(equals + 1) == rule.value;
    return index + 1 < command.size() && command.at(index + 1) == rule.value;
}

}

bool bypassFlagIn(const QStringList& command)
{
    static const QHash<QString, QList<BypassArgument>> rules = {
        {QStringLiteral("claude"), {{QStringLiteral("--dangerously-skip-permissions"), {}},
                                    {QStringLiteral("--permission-mode"), QStringLiteral("bypassPermissions")}}},
        {QStringLiteral("codex"), {{QStringLiteral("--dangerously-bypass-approvals-and-sandbox"), {}},
                                   {QStringLiteral("--yolo"), {}}}},
        {QStringLiteral("gemini"), {{QStringLiteral("--yolo"), {}}, {QStringLiteral("-y"), {}},
                                    {QStringLiteral("--approval-mode"), QStringLiteral("yolo")}}},
        {QStringLiteral("qwen"), {{QStringLiteral("--yolo"), {}}, {QStringLiteral("-y"), {}},
                                  {QStringLiteral("--approval-mode"), QStringLiteral("yolo")}}},
        {QStringLiteral("cursor-agent"), {{QStringLiteral("--yolo"), {}}, {QStringLiteral("--force"), {}},
                                          {QStringLiteral("-f"), {}}}},
    };
    if (command.isEmpty())
        return false;
    const QString agent = agentForProcess(baseNameOf(command.first()));
    QList<BypassArgument> candidates;
    if (agent.isEmpty()) {
        for (const QList<BypassArgument>& agentRules : std::as_const(rules))
            candidates += agentRules;
    } else {
        candidates = rules.value(agent);
    }
    for (qsizetype index = 0; index < command.size(); ++index) {
        for (const BypassArgument& rule : std::as_const(candidates)) {
            if (matchesBypass(rule, command, index))
                return true;
        }
    }
    return false;
}

QStringList screenTail(const QStringList& screenLines)
{
    qsizetype end = screenLines.size();
    while (end > 0 && screenLines.at(end - 1).trimmed().isEmpty())
        --end;
    const qsizetype first = qMax<qsizetype>(0, end - 15);
    return screenLines.mid(first, end - first);
}

QString blockedReasonFromScreen(const QStringList& screenLines)
{
    const QStringList tail = screenTail(screenLines);
    if (hasPermissionDialog(tail))
        return QStringLiteral("permission");
    if (hasTrustDialog(tail))
        return QStringLiteral("trust");
    return {};
}

protocol::Status claudeStatusFromScreen(const QStringList& screenLines, protocol::Status previous)
{
    const QStringList tail = screenTail(screenLines);

    if (!blockedReasonFromScreen(tail).isEmpty())
        return protocol::Status::Blocked;

    for (const QString& line : tail) {
        if (line.contains(QLatin1String("esc to interrupt")))
            return protocol::Status::Working;
    }

    if (previous == protocol::Status::Working || previous == protocol::Status::Blocked || previous == protocol::Status::Done)
        return protocol::Status::Done;
    return protocol::Status::Idle;
}

AgentTracker::Update AgentTracker::observe(const QString& processName, const QStringList& screenLines, const QDateTime& now)
{
    m_agent = agentForProcess(processName);
    if (m_agent.isEmpty()) {
        m_status = protocol::Status::Unknown;
        m_blockedReason.clear();
        m_reported = protocol::Status::Unknown;
        m_hasScreen = false;
        return {};
    }

    const protocol::Status fromScreen = statusFromScreen(screenLines, now);
    const bool reportIsFresh = m_reported != protocol::Status::Unknown && m_reportedAt.secsTo(now) < kReportWindowSeconds;
    m_status = reportIsFresh && fromScreen != protocol::Status::Blocked ? m_reported : fromScreen;
    m_blockedReason = m_status == protocol::Status::Blocked ? blockedReasonFromScreen(screenLines) : QString();

    return {m_agent, m_status, m_blockedReason};
}

protocol::Status AgentTracker::statusFromScreen(const QStringList& screenLines, const QDateTime& now)
{
    if (m_agent == QLatin1String("claude"))
        return claudeStatusFromScreen(screenLines, m_status);
    return genericStatusFromScreen(screenLines, now);
}

protocol::Status AgentTracker::genericStatusFromScreen(const QStringList& screenLines, const QDateTime& now)
{
    const std::size_t hash = qHash(screenLines.join(QLatin1Char('\n')));
    if (!m_hasScreen) {
        m_hasScreen = true;
    } else if (hash != m_screenHash) {
        m_screenChangedAt = now;
    }
    m_screenHash = hash;

    if (m_screenChangedAt.isValid() && m_screenChangedAt.msecsTo(now) < kGenericWorkingMs)
        return protocol::Status::Working;
    if (m_status == protocol::Status::Working || m_status == protocol::Status::Blocked || m_status == protocol::Status::Done)
        return protocol::Status::Done;
    return protocol::Status::Idle;
}

void AgentTracker::report(protocol::Status status, const QDateTime& now)
{
    m_reported = status;
    m_reportedAt = now;
    m_status = status;
}

void AgentTracker::markSeen()
{
    if (m_status == protocol::Status::Done)
        m_status = protocol::Status::Idle;
    if (m_reported == protocol::Status::Done)
        m_reported = protocol::Status::Unknown;
}

}
