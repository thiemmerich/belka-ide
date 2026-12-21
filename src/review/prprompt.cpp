#include "review/prprompt.h"

#include <QStringList>

namespace belka::review {

namespace {

QString indented(const QString& text)
{
    QStringList lines;
    for (const QString& line : text.trimmed().split(QLatin1Char('\n'))) {
        lines.append(QStringLiteral("  ") + line.trimmed());
    }
    return lines.join(QLatin1Char('\n'));
}

QStringList failingChecks(const protocol::PullRequest& pr)
{
    QStringList lines;
    for (const protocol::PullRequestCheck& check : pr.checkList) {
        if (!protocol::isFailingCheck(check.state)) {
            continue;
        }
        QString line = QStringLiteral("- ") + check.name;
        if (!check.url.isEmpty()) {
            line += QStringLiteral(": ") + check.url;
        }
        if (!check.detail.trimmed().isEmpty()) {
            line += QLatin1Char('\n') + indented(check.detail);
        }
        lines.append(line);
    }
    return lines;
}

QString changesRequestedLine(const protocol::PullRequest& pr)
{
    QStringList authors;
    for (const protocol::PullRequestReview& review : pr.reviews) {
        if (review.state.compare(QLatin1String("changes_requested"), Qt::CaseInsensitive) == 0
            && !authors.contains(review.author)) {
            authors.append(review.author);
        }
    }
    if (authors.isEmpty() && pr.review != QLatin1String("changes_requested")) {
        return {};
    }
    if (authors.isEmpty()) {
        return QStringLiteral("Review: changes requested.");
    }
    return QStringLiteral("Review: changes requested by %1.").arg(authors.join(QStringLiteral(", ")));
}

QStringList commentLines(const protocol::PullRequest& pr)
{
    QStringList lines;
    for (const protocol::PullRequestComment& comment : pr.comments) {
        const QString body = comment.body.trimmed();
        if (comment.path.isEmpty()) {
            lines.append(QStringLiteral("- (%1): %2").arg(comment.author, body));
        } else {
            lines.append(QStringLiteral("- %1:%2 (%3): %4")
                             .arg(comment.path, QString::number(comment.line), comment.author, body));
        }
    }
    return lines;
}

}

QString pullRequestPrompt(const protocol::PullRequest& pr)
{
    const QStringList checks = failingChecks(pr);
    const QString review = changesRequestedLine(pr);
    const QStringList comments = commentLines(pr);
    if (checks.isEmpty() && review.isEmpty() && comments.isEmpty()) {
        return {};
    }

    QStringList sections;
    sections.append(QStringLiteral("Your pull request %1#%2 (%3) needs attention. %4")
                        .arg(pr.repo, QString::number(pr.number), pr.title, pr.url));
    if (!checks.isEmpty()) {
        sections.append(QStringLiteral("Failing checks:\n%1").arg(checks.join(QLatin1Char('\n'))));
    }
    if (!review.isEmpty()) {
        sections.append(review);
    }
    if (!comments.isEmpty()) {
        sections.append(QStringLiteral("New review comments:\n%1").arg(comments.join(QLatin1Char('\n'))));
    }
    sections.append(QStringLiteral(
        "Fix what is needed, push to the same branch, and reply on the PR if a comment needs an answer."));
    return sections.join(QStringLiteral("\n\n"));
}

QString pullRequestReviewKey(const QString& pullRequestId)
{
    return QStringLiteral("pr:") + pullRequestId;
}

QString pullRequestReviewPrompt(const protocol::PullRequest& pr, const QString& worktree, const QString& agentPrompt)
{
    return QStringLiteral("Review of PR #%1 (branch %2, worktree %3).\n\n%4")
        .arg(QString::number(pr.number), pr.headRef, worktree, agentPrompt);
}

QString pullRequestThreadPrompt(const protocol::PullRequest& pr, const protocol::PullRequestThread& thread)
{
    QString location = thread.path;
    if (thread.line > 0)
        location += QLatin1Char(':') + QString::number(thread.line);

    QStringList comments;
    for (const protocol::PullRequestThreadComment& comment : thread.comments)
        comments.append(comment.author + QStringLiteral(": ") + comment.body.trimmed());

    if (!thread.url.isEmpty())
        location += QStringLiteral(", ") + thread.url;

    return QStringLiteral("Conversation on GitHub in PR #%1 (%2).\n\n%3\n\nFix what the conversation asks for and tell me when you are done.")
        .arg(QString::number(pr.number), location, comments.join(QStringLiteral("\n\n")));
}

}
