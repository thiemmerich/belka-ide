#include "prsthreadsview.h"

#include "backend/agentbackend.h"
#include "markdown.h"
#include "theme/theme.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMap>
#include <QPointer>
#include <QPushButton>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace belka::app {

namespace {

using protocol::PullRequestThread;

bool isOpen(const PullRequestThread& thread)
{
    return !thread.resolved && !thread.outdated;
}

QList<PullRequestThread> selectThreads(const QList<PullRequestThread>& threads, bool open)
{
    QList<PullRequestThread> result;
    for (const auto& thread : threads) {
        if (isOpen(thread) == open)
            result << thread;
    }
    return result;
}

QMap<QString, QList<PullRequestThread>> groupByPath(const QList<PullRequestThread>& threads)
{
    QMap<QString, QList<PullRequestThread>> groups;
    for (const auto& thread : threads)
        groups[thread.path] << thread;
    for (auto& group : groups) {
        std::stable_sort(group.begin(), group.end(),
                         [](const PullRequestThread& a, const PullRequestThread& b) { return a.line < b.line; });
    }
    return groups;
}

QLabel* emptyLabel(const QString& text)
{
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("prEmpty"));
    label->setWordWrap(true);
    return label;
}

}

struct PrsThreadsView::Private {
    QString prId;
    QString key;
    backend::AgentBackend* backend = nullptr;
    QList<PullRequestThread> threads;
    QString error;
    bool loaded = false;
    bool showHidden = false;
    QWidget* body = nullptr;
    QVBoxLayout* outer = nullptr;
};

PrsThreadsView::PrsThreadsView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    d->outer = new QVBoxLayout(this);
    d->outer->setContentsMargins(0, 0, 0, 0);
    d->outer->setSpacing(0);
    rebuild();
}

PrsThreadsView::~PrsThreadsView() = default;

void PrsThreadsView::setBackend(backend::AgentBackend* agentBackend)
{
    d->backend = agentBackend;
    load();
}

void PrsThreadsView::setPullRequest(const protocol::PullRequest& pr)
{
    const QString key = QStringList{pr.id, pr.updatedAt}.join(QLatin1Char('\n'));
    if (key == d->key)
        return;

    d->key = key;
    d->prId = pr.id;
    d->threads.clear();
    d->error.clear();
    d->loaded = false;
    d->showHidden = false;
    emit countChanged(-1);
    rebuild();
    load();
}

void PrsThreadsView::load()
{
    if (!d->backend || d->prId.isEmpty() || !d->backend->supportsPullRequests())
        return;
    QPointer<PrsThreadsView> self(this);
    const QString key = d->key;
    d->backend->pullRequestThreads(d->prId, [self, key](bool ok, const QList<PullRequestThread>& threads,
                                                        const QString& error) {
        if (!self || self->d->key != key)
            return;
        self->d->loaded = true;
        self->d->threads = ok ? threads : QList<PullRequestThread>{};
        self->d->error = ok ? QString() : error;
        const int unresolved = static_cast<int>(std::count_if(
            self->d->threads.cbegin(), self->d->threads.cend(),
            [](const PullRequestThread& thread) { return !thread.resolved; }));
        emit self->countChanged(ok ? unresolved : -1);
        self->rebuild();
    });
}

void PrsThreadsView::rebuild()
{
    QWidget* fresh = makeBody();
    if (d->body) {
        d->outer->replaceWidget(d->body, fresh);
        d->body->deleteLater();
    } else {
        d->outer->addWidget(fresh);
    }
    d->body = fresh;
}

QWidget* PrsThreadsView::makeBody()
{
    auto* body = new QWidget;
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(theme::px(12), theme::px(10), theme::px(12), theme::px(10));
    column->setSpacing(theme::px(8));

    if (!d->error.isEmpty()) {
        column->addWidget(emptyLabel(tr("Could not read the GitHub conversations: %1").arg(d->error)));
    } else if (!d->loaded) {
        column->addWidget(emptyLabel(tr("Loading the conversations...")));
    } else if (d->threads.isEmpty()) {
        column->addWidget(emptyLabel(tr("No conversations on this PR.")));
    } else {
        const QList<PullRequestThread> open = selectThreads(d->threads, true);
        const QList<PullRequestThread> hidden = selectThreads(d->threads, false);
        if (open.isEmpty())
            column->addWidget(emptyLabel(tr("No open conversations.")));
        const auto openGroups = groupByPath(open);
        for (auto it = openGroups.cbegin(); it != openGroups.cend(); ++it)
            column->addWidget(makeFileGroup(it.key(), it.value()));

        if (!hidden.isEmpty()) {
            auto* toggle = new QPushButton(d->showHidden ? tr("Hide resolved/outdated")
                                                          : tr("Show %1 resolved/outdated").arg(hidden.size()));
            toggle->setObjectName(QStringLiteral("prClosedToggle"));
            toggle->setCursor(Qt::PointingHandCursor);
            connect(toggle, &QPushButton::clicked, this, [this] {
                d->showHidden = !d->showHidden;
                rebuild();
            });
            column->addWidget(toggle);
            if (d->showHidden) {
                const auto groups = groupByPath(hidden);
                for (auto it = groups.cbegin(); it != groups.cend(); ++it)
                    column->addWidget(makeFileGroup(it.key(), it.value()));
            }
        }
    }
    column->addStretch(1);
    return body;
}

QWidget* PrsThreadsView::makeFileGroup(const QString& path, const QList<PullRequestThread>& threads)
{
    auto* group = new QWidget;
    auto* column = new QVBoxLayout(group);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(theme::px(6));

    auto* header = new QLabel(path);
    header->setObjectName(QStringLiteral("prFile"));
    header->setFont(theme::monoFont());
    column->addWidget(header);

    for (const auto& thread : threads)
        column->addWidget(makeThreadCard(thread));
    return group;
}

QWidget* PrsThreadsView::makeThreadCard(const PullRequestThread& thread)
{
    auto* card = new QFrame;
    card->setObjectName(QStringLiteral("prComment"));
    auto* column = new QVBoxLayout(card);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("prCommentFile"));
    auto* barRow = new QHBoxLayout(bar);
    barRow->setContentsMargins(theme::px(10), theme::px(6), theme::px(10), theme::px(6));
    if (thread.outdated) {
        auto* outdated = new QLabel(tr("outdated"));
        outdated->setObjectName(QStringLiteral("prAgo"));
        barRow->addWidget(outdated);
    } else {
        auto* link = new QPushButton(tr("Line %1").arg(thread.line));
        link->setObjectName(QStringLiteral("prLink"));
        link->setCursor(Qt::PointingHandCursor);
        const int rightLine = thread.side == QLatin1String("RIGHT") ? thread.line : 0;
        connect(link, &QPushButton::clicked, this,
                [this, path = thread.path, rightLine] { emit openFileRequested(path, rightLine); });
        barRow->addWidget(link);
    }
    if (thread.resolved) {
        auto* resolved = new QLabel(tr("resolved"));
        resolved->setObjectName(QStringLiteral("prAgo"));
        barRow->addWidget(resolved);
    }
    barRow->addStretch(1);
    column->addWidget(bar);

    auto* body = new QWidget;
    auto* bodyColumn = new QVBoxLayout(body);
    bodyColumn->setContentsMargins(theme::px(10), theme::px(8), theme::px(10), theme::px(8));
    bodyColumn->setSpacing(theme::px(6));
    for (const auto& comment : thread.comments) {
        auto* head = new QHBoxLayout;
        auto* author = new QLabel(comment.author);
        author->setObjectName(QStringLiteral("prStrong"));
        head->addWidget(author);
        auto* age = new QLabel(ageText(comment.createdAt));
        age->setObjectName(QStringLiteral("prAgo"));
        head->addWidget(age);
        if (comment.isNew) {
            auto* fresh = new QLabel(tr("new"));
            fresh->setStyleSheet(QStringLiteral("QLabel { color: %1; font-weight: 600; }").arg(theme::css(theme::accent())));
            head->addWidget(fresh);
        }
        head->addStretch(1);
        bodyColumn->addLayout(head);

        auto* text = new QLabel;
        text->setObjectName(QStringLiteral("prCommentBody"));
        text->setTextFormat(Qt::RichText);
        text->setText(markdown::toHtml(comment.body, font()));
        text->setWordWrap(true);
        text->setOpenExternalLinks(true);
        bodyColumn->addWidget(text);
    }

    auto* actions = new QHBoxLayout;
    auto* open = new QPushButton(tr("Open on GitHub"));
    open->setObjectName(QStringLiteral("prButton"));
    open->setCursor(Qt::PointingHandCursor);
    open->setEnabled(!thread.url.isEmpty());
    connect(open, &QPushButton::clicked, this, [url = thread.url] { QDesktopServices::openUrl(QUrl(url)); });
    actions->addWidget(open);
    actions->addStretch(1);
    bodyColumn->addLayout(actions);
    column->addWidget(body);

    return card;
}

QString PrsThreadsView::ageText(const QString& isoTime) const
{
    const QDateTime when = QDateTime::fromString(isoTime, Qt::ISODate);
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
