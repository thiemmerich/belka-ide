#include "agentinstructions.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace belka::app::agentinstructions {

namespace {

const QString kBegin = QStringLiteral("<!-- belka:begin -->");
const QString kEnd = QStringLiteral("<!-- belka:end -->");

struct Span {
    qsizetype begin = -1;
    qsizetype end = -1;

    bool valid() const { return begin >= 0; }
};

Span findBlock(const QString& content)
{
    const qsizetype begin = content.indexOf(kBegin);
    if (begin < 0)
        return {};
    const qsizetype endMarker = content.indexOf(kEnd, begin + kBegin.size());
    if (endMarker < 0)
        return {};
    return {begin, endMarker + kEnd.size()};
}

QString innerText(const QString& content, const Span& span)
{
    const qsizetype start = span.begin + kBegin.size();
    const qsizetype length = span.end - kEnd.size() - start;
    return content.mid(start, length).trimmed();
}

}

QString instructionsText()
{
    return QStringLiteral(
        "## Belka IDE\n"
        "\n"
        "- When you create or enter a worktree to work in, call `set_worktree` with its path. "
        "When you finish or abandon it, call `clear_worktree`. This is how Belka knows what to review.\n"
        "- Keep your activity list up to date, one activity per task: `add_activity`, `start_activity` when you "
        "start and `done_activity` when you finish.\n"
        "- Write pending items, ideas and decisions on the board with `add_note`, instead of leaving them only in the chat.\n"
        "- The implementation order is the board queue (notes with `queue: N`), set by the person. "
        "The next job is `queue: 1`. Only the person changes the queue.\n"
        "- When you start a note, assume it with `assign_to_me`; when you deliver, mark it done with `done_note`.");
}

QString promptText()
{
    return QStringLiteral(
        "Tell Belka the worktree you are working in: call set_worktree with its path. "
        "Do this whenever you create or enter a worktree, and call clear_worktree when you finish.");
}

QString activityPromptText()
{
    return QStringLiteral(
        "Belka shows what each agent is doing, on the Activity screen. "
        "Keep your activity list up to date through the Belka MCP, one activity per task: "
        "add_activity when you plan, start_activity when you start and done_activity when you finish. "
        "Start now by recording what you are doing.");
}

QString blockText()
{
    return kBegin + QLatin1Char('\n') + instructionsText() + QLatin1Char('\n') + kEnd;
}

BlockState blockState(const QString& content)
{
    const Span span = findBlock(content);
    if (!span.valid())
        return BlockState::NotInstalled;
    return innerText(content, span) == instructionsText().trimmed() ? BlockState::Installed : BlockState::Outdated;
}

QString installBlock(const QString& content)
{
    const QString block = blockText();
    const Span span = findBlock(content);
    if (span.valid())
        return content.left(span.begin) + block + content.mid(span.end);
    if (content.isEmpty())
        return block + QLatin1Char('\n');
    const QString head = content.endsWith(QLatin1Char('\n')) ? content : content + QLatin1Char('\n');
    return head + QLatin1Char('\n') + block + QLatin1Char('\n');
}

QString removeBlock(const QString& content)
{
    const Span span = findBlock(content);
    if (!span.valid())
        return content;
    QString before = content.left(span.begin);
    QString after = content.mid(span.end);
    if (after.startsWith(QLatin1Char('\n')))
        after.remove(0, 1);
    if (before.endsWith(QStringLiteral("\n\n")))
        before.chop(1);
    return before + after;
}

QString expandHome(const QString& path)
{
    if (path == QLatin1String("~"))
        return QDir::homePath();
    if (path.startsWith(QStringLiteral("~/")))
        return QDir::homePath() + path.mid(1);
    return path;
}

QString readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

bool writeFile(const QString& path, const QString& content, QString* error)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error)
            *error = QCoreApplication::translate("AgentInstructions", "Could not create the folder %1")
                         .arg(info.absolutePath());
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.write(content.toUtf8());
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

}
