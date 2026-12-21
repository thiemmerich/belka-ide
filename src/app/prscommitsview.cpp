#include "prscommitsview.h"

#include "git/repository.h"
#include "theme/theme.h"

#include <QFrame>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QStringList>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <algorithm>

namespace belka::app {

namespace {

struct CommitsResult {
    bool ok = false;
    QList<git::CommitInfo> commits;
    QString error;
};

CommitsResult loadCommits(const QString& worktree, const QString& baseRef, const QString& headRef)
{
    CommitsResult result;
    auto repository = git::Repository::open(worktree, &result.error);
    if (!repository)
        return result;
    result.commits = repository->commitsBetween(QStringLiteral("origin/") + baseRef, headRef, &result.error);
    result.ok = result.error.isEmpty();
    return result;
}

QWidget* makeColumn(const QList<QWidget*>& children)
{
    auto* body = new QWidget;
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(theme::px(12), theme::px(10), theme::px(12), theme::px(10));
    column->setSpacing(theme::px(8));
    for (QWidget* child : children)
        column->addWidget(child);
    column->addStretch(1);
    return body;
}

void swapBody(QVBoxLayout* outer, QWidget*& body, QWidget* fresh)
{
    if (body) {
        outer->replaceWidget(body, fresh);
        body->deleteLater();
    } else {
        outer->addWidget(fresh);
    }
    body = fresh;
}

}

struct PrsCommitsView::Private {
    QString key;
    QList<git::CommitInfo> commits;
    QWidget* body = nullptr;
    QVBoxLayout* outer = nullptr;
};

PrsCommitsView::PrsCommitsView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    d->outer = new QVBoxLayout(this);
    d->outer->setContentsMargins(0, 0, 0, 0);
    d->outer->setSpacing(0);
    showMessage({});
}

PrsCommitsView::~PrsCommitsView() = default;

void PrsCommitsView::setSource(const protocol::PullRequest& pr, const QString& worktree, const QString& emptyMessage,
                               const QString& headRef)
{
    const QString ref = headRef.isEmpty() ? pr.headRef : headRef;
    const QString key = QStringList{pr.id, ref, pr.headOid, pr.baseRef, worktree, emptyMessage}.join(QLatin1Char('\n'));
    if (key == d->key)
        return;

    d->key = key;
    d->commits.clear();
    emit countChanged(-1);
    if (worktree.isEmpty()) {
        showMessage(emptyMessage);
        return;
    }
    showMessage(tr("Loading the commits..."));

    auto* watcher = new QFutureWatcher<CommitsResult>(this);
    connect(watcher, &QFutureWatcher<CommitsResult>::finished, this, [this, watcher, key] {
        watcher->deleteLater();
        if (key != d->key)
            return;
        const CommitsResult result = watcher->result();
        if (!result.ok) {
            const QString error = result.error.toHtmlEscaped();
            showMessage(error.isEmpty() ? tr("Could not read the commits.")
                                        : tr("Could not read the commits: %1").arg(error));
            emit countChanged(-1);
            return;
        }
        d->commits = result.commits;
        showCommits(result.commits);
        emit countChanged(static_cast<int>(result.commits.size()));
    });
    watcher->setFuture(QtConcurrent::run(loadCommits, worktree, pr.baseRef, ref));
}

int PrsCommitsView::commitCount() const
{
    return static_cast<int>(d->commits.size());
}

void PrsCommitsView::showMessage(const QString& html)
{
    auto* label = new QLabel(html);
    label->setObjectName(QStringLiteral("prEmpty"));
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);
    label->setOpenExternalLinks(true);
    swapBody(d->outer, d->body, makeColumn({label}));
}

void PrsCommitsView::showCommits(const QList<git::CommitInfo>& commits)
{
    QList<QWidget*> children;
    if (commits.isEmpty()) {
        auto* empty = new QLabel(tr("No commits in this branch that are not in the base."));
        empty->setObjectName(QStringLiteral("prEmpty"));
        empty->setWordWrap(true);
        children << empty;
    }
    for (const git::CommitInfo& commit : commits) {
        auto* row = new QFrame;
        row->setObjectName(QStringLiteral("prSection"));
        row->setProperty("oid", commit.oid);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(theme::px(4), theme::px(6), theme::px(4), theme::px(6));
        line->setSpacing(theme::px(10));

        auto* oid = new QLabel(commit.shortOid);
        oid->setObjectName(QStringLiteral("prFile"));
        oid->setFont(theme::monoFont());
        line->addWidget(oid, 0, Qt::AlignTop);

        auto* text = new QVBoxLayout;
        text->setSpacing(theme::px(2));
        auto* summary = new QLabel(commit.summary);
        summary->setObjectName(QStringLiteral("prCommentBody"));
        summary->setTextFormat(Qt::PlainText);
        summary->setWordWrap(true);
        text->addWidget(summary);
        auto* meta = new QLabel(commit.author + QStringLiteral(" · ") + ageText(commit.time));
        meta->setObjectName(QStringLiteral("prMeta"));
        text->addWidget(meta);
        line->addLayout(text, 1);
        children << row;
    }
    swapBody(d->outer, d->body, makeColumn(children));
}

QString PrsCommitsView::ageText(const QDateTime& when) const
{
    if (!when.isValid())
        return {};
    const qint64 seconds = std::max<qint64>(0, when.secsTo(QDateTime::currentDateTime()));
    if (seconds < 60)
        return tr("%1 s ago").arg(seconds);
    if (seconds < 3600)
        return tr("%1 min ago").arg(seconds / 60);
    if (seconds < 86400)
        return tr("%1 h ago").arg(seconds / 3600);
    return tr("%1 d ago").arg(seconds / 86400);
}

}
