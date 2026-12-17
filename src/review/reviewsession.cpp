#include "review/reviewsession.h"

#include <algorithm>

namespace belka::review {

namespace {

bool byFileAndLine(const ReviewComment& a, const ReviewComment& b)
{
    if (a.file != b.file)
        return a.file < b.file;
    return a.line < b.line;
}

}

ReviewSession::ReviewSession(QObject* parent) : QObject(parent) {}

int ReviewSession::add(const QString& paneId, const QString& file, int line, const QString& lineText, const QString& body)
{
    if (body.trimmed().isEmpty())
        return 0;

    const int id = m_nextId++;
    m_comments.append(ReviewComment{id, paneId, file, line, lineText, body});
    emit changed(paneId);
    return id;
}

bool ReviewSession::remove(int id)
{
    const auto it = std::find_if(m_comments.begin(), m_comments.end(),
                                 [id](const ReviewComment& c) { return c.id == id; });
    if (it == m_comments.end())
        return false;

    const QString paneId = it->paneId;
    m_comments.erase(it);
    emit changed(paneId);
    return true;
}

void ReviewSession::clear(const QString& paneId)
{
    m_comments.removeIf([&paneId](const ReviewComment& c) { return c.paneId == paneId; });
    emit changed(paneId);
}

QList<ReviewComment> ReviewSession::comments(const QString& paneId) const
{
    QList<ReviewComment> result;
    for (const ReviewComment& c : m_comments) {
        if (c.paneId == paneId)
            result.append(c);
    }
    std::stable_sort(result.begin(), result.end(), byFileAndLine);
    return result;
}

QList<ReviewComment> ReviewSession::commentsForFile(const QString& paneId, const QString& file) const
{
    QList<ReviewComment> result;
    for (const ReviewComment& c : m_comments) {
        if (c.paneId == paneId && c.file == file)
            result.append(c);
    }
    std::stable_sort(result.begin(), result.end(), byFileAndLine);
    return result;
}

int ReviewSession::count(const QString& paneId) const
{
    int total = 0;
    for (const ReviewComment& c : m_comments) {
        if (c.paneId == paneId)
            ++total;
    }
    return total;
}

QString ReviewSession::agentPrompt(const QString& paneId) const
{
    const QList<ReviewComment> list = comments(paneId);
    if (list.isEmpty())
        return {};

    QStringList items;
    int index = 1;
    for (const ReviewComment& c : list) {
        items.append(QString::number(index++) + QStringLiteral(". ") + c.file + QLatin1Char(':')
                     + QString::number(c.line + 1) + QStringLiteral("\n   > ") + c.lineText.trimmed()
                     + QStringLiteral("\n   ") + c.body);
    }

    return QStringLiteral("Code review. Fix the points below and tell me when you are done.\n\n")
           + items.join(QStringLiteral("\n\n"));
}

QList<PullRequestComment> ReviewSession::pullRequestComments(const QString& paneId) const
{
    QList<PullRequestComment> result;
    for (const ReviewComment& c : comments(paneId))
        result.append(PullRequestComment{c.file, c.line + 1, QStringLiteral("RIGHT"), c.body});
    return result;
}

}
