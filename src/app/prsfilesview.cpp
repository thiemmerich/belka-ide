#include "prsfilesview.h"

#include "backend/agentbackend.h"
#include "diff/sidebysidediffview.h"
#include "diff/unifieddiffview.h"
#include "git/documentbuilder.h"
#include "git/repository.h"
#include "icons.h"
#include "markdown.h"
#include "review/prprompt.h"
#include "review/reviewsession.h"
#include "theme/theme.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QFrame>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QStringList>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace belka::app {

namespace {

constexpr int kMaxSideLines = 5000;

struct ScanResult {
    bool found = false;
    bool checkedOut = true;
    bool baseMissing = false;
    QString ref;
    QString path;
    QString agentName;
    git::AheadBehind aheadBehind;
    QList<git::FileChange> files;
    QString error;
};

struct FileResult {
    bool ok = false;
    bool binary = false;
    int lines = 0;
    diff::DiffDocument document;
};

ScanResult scanRef(const git::Repository& repository, const PrsFilesView::Candidate& candidate, const QString& ref,
                   const QString& baseRef, const QString& headOid, bool checkedOut)
{
    ScanResult result;
    result.found = true;
    result.checkedOut = checkedOut;
    result.ref = ref;
    result.path = candidate.path;
    result.agentName = candidate.agentName;
    if (!headOid.isEmpty())
        result.aheadBehind = repository.aheadBehind(ref, headOid);
    const QString base = QStringLiteral("origin/") + baseRef;
    if (!repository.mergeBase(base)) {
        result.baseMissing = true;
        return result;
    }
    result.files = repository.changesBetween(base, ref, &result.error);
    return result;
}

ScanResult scanWorktrees(const QString& headRef, const QString& baseRef, const QString& headOid,
                         const QList<PrsFilesView::Candidate>& candidates)
{
    for (const auto& candidate : candidates) {
        auto repository = git::Repository::open(candidate.path);
        if (repository && repository->currentBranch() == headRef)
            return scanRef(*repository, candidate, headRef, baseRef, headOid, true);
    }
    const QStringList refs{headRef, QStringLiteral("origin/") + headRef};
    std::optional<std::pair<PrsFilesView::Candidate, QString>> fallback;
    for (const auto& candidate : candidates) {
        auto repository = git::Repository::open(candidate.path);
        if (!repository)
            continue;
        for (const QString& ref : refs) {
            if (!repository->hasRef(ref))
                continue;
            if (headOid.isEmpty())
                return scanRef(*repository, candidate, ref, baseRef, headOid, false);
            const git::AheadBehind state = repository->aheadBehind(ref, headOid);
            if (state.known && state.behind == 0)
                return scanRef(*repository, candidate, ref, baseRef, headOid, false);
            if (!fallback)
                fallback = std::make_pair(candidate, ref);
        }
    }
    if (!fallback)
        return {};
    auto repository = git::Repository::open(fallback->first.path);
    if (!repository)
        return {};
    return scanRef(*repository, fallback->first, fallback->second, baseRef, headOid, false);
}

int chunkAtRightLine(const diff::DiffDocument& document, int line)
{
    const int target = line - 1;
    for (int i = 0; i < document.chunks.size(); ++i) {
        const diff::Chunk& chunk = document.chunks.at(i);
        if (target < chunk.rightStart + std::max(chunk.rightCount, 1))
            return i;
    }
    return 0;
}

int lineCount(const QString& text)
{
    if (text.isEmpty())
        return 0;
    return text.count(QLatin1Char('\n')) + (text.endsWith(QLatin1Char('\n')) ? 0 : 1);
}

FileResult loadFile(const QString& worktree, const QString& baseRef, const QString& headRef, const QString& filePath)
{
    FileResult result;
    auto repository = git::Repository::open(worktree);
    if (!repository)
        return result;
    const auto fileDiff = repository->fileDiffBetween(QStringLiteral("origin/") + baseRef, headRef, filePath);
    if (!fileDiff)
        return result;
    result.ok = true;
    result.binary = fileDiff->change.binary;
    result.lines = std::max(lineCount(fileDiff->oldText), lineCount(fileDiff->newText));
    if (!result.binary)
        result.document = git::toDocument(*fileDiff);
    return result;
}

QString folderOf(const QString& path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : path.left(slash);
}

QString baseNameOf(const QString& path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? path : path.mid(slash + 1);
}

QString kindLetter(git::ChangeKind kind)
{
    switch (kind) {
    case git::ChangeKind::Added:
        return QStringLiteral("A");
    case git::ChangeKind::Deleted:
        return QStringLiteral("D");
    case git::ChangeKind::Renamed:
        return QStringLiteral("R");
    case git::ChangeKind::Untracked:
        return QStringLiteral("?");
    case git::ChangeKind::Modified:
        break;
    }
    return QStringLiteral("M");
}

class FileRow : public QFrame {
public:
    using QFrame::QFrame;

    std::function<void()> onClick;

protected:
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (onClick && event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
            onClick();
        QFrame::mouseReleaseEvent(event);
    }
};

void setRowSelected(QWidget* row, bool selected)
{
    QColor selection = theme::accent();
    selection.setAlpha(46);
    QPalette palette = row->palette();
    palette.setColor(QPalette::Window, selected ? selection : Qt::transparent);
    row->setAutoFillBackground(true);
    row->setPalette(palette);
}

QToolButton* makeIconButton(icons::Icon which, const QString& tooltip)
{
    auto* button = new QToolButton;
    button->setIcon(icons::icon(which, QColor(0xC9, 0xCB, 0xD1), theme::px(14)));
    button->setToolTip(tooltip);
    button->setAutoRaise(true);
    button->setFixedSize(theme::px(24), theme::px(22));
    return button;
}

}

struct PrsFilesView::Private {
    protocol::PullRequest pr;
    QString key;
    ScanResult scan;
    FileResult file;
    bool fileLoaded = false;
    int selected = -1;
    int generation = 0;
    bool unified = false;
    QString pendingPath;
    int pendingLine = 0;

    QFrame* band = nullptr;
    QLabel* bandTitle = nullptr;
    QLabel* bandRange = nullptr;
    QLabel* bandAhead = nullptr;
    QLabel* message = nullptr;
    QWidget* body = nullptr;
    QWidget* listBody = nullptr;
    QVBoxLayout* listLayout = nullptr;
    QToolButton* prevDiff = nullptr;
    QToolButton* nextDiff = nullptr;
    QLabel* diffLabel = nullptr;
    QToolButton* prevFile = nullptr;
    QToolButton* nextFile = nullptr;
    QLabel* fileLabel = nullptr;
    QPushButton* sideButton = nullptr;
    QPushButton* unifiedButton = nullptr;
    QStackedWidget* views = nullptr;
    diff::SideBySideDiffView* side = nullptr;
    diff::UnifiedDiffView* unifiedView = nullptr;
    QLabel* diffMessage = nullptr;

    backend::AgentBackend* backend = nullptr;
    QList<protocol::PullRequestThread> threads;
    QString threadsError;
    QLabel* threadError = nullptr;
    QLabel* threadOutdated = nullptr;
    QFrame* threadCard = nullptr;
    review::ReviewSession* review = nullptr;
    QFrame* reviewFooter = nullptr;
    QLabel* reviewCount = nullptr;
    QPushButton* reviewSend = nullptr;
};

PrsFilesView::PrsFilesView(QWidget* parent)
    : QWidget(parent)
    , d(std::make_unique<Private>())
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    d->band = new QFrame;
    d->band->setObjectName(QStringLiteral("prsFilesBand"));
    auto* bandLayout = new QVBoxLayout(d->band);
    bandLayout->setContentsMargins(theme::px(12), theme::px(8), theme::px(12), theme::px(8));
    bandLayout->setSpacing(theme::px(2));
    d->bandTitle = new QLabel;
    d->bandTitle->setObjectName(QStringLiteral("prsFilesBandTitle"));
    d->bandRange = new QLabel;
    d->bandRange->setObjectName(QStringLiteral("prsFilesRange"));
    d->bandAhead = new QLabel;
    d->bandAhead->setObjectName(QStringLiteral("prsFilesAhead"));
    d->bandAhead->setWordWrap(true);
    bandLayout->addWidget(d->bandTitle);
    bandLayout->addWidget(d->bandRange);
    bandLayout->addWidget(d->bandAhead);
    root->addWidget(d->band);
    d->band->hide();

    d->message = new QLabel;
    d->message->setObjectName(QStringLiteral("prsFilesMessage"));
    d->message->setWordWrap(true);
    d->message->setOpenExternalLinks(true);
    d->message->setContentsMargins(theme::px(12), theme::px(12), theme::px(12), theme::px(12));
    root->addWidget(d->message);

    d->body = new QWidget;
    auto* bodyLayout = new QHBoxLayout(d->body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(0);

    d->reviewFooter = new QFrame;
    d->reviewFooter->setObjectName(QStringLiteral("prsReviewFooter"));
    auto* footerLayout = new QVBoxLayout(d->reviewFooter);
    footerLayout->setContentsMargins(theme::px(12), theme::px(8), theme::px(12), theme::px(8));
    footerLayout->setSpacing(theme::px(6));
    d->reviewCount = new QLabel;
    d->reviewCount->setObjectName(QStringLiteral("prsReviewCount"));
    d->reviewSend = new QPushButton;
    d->reviewSend->setObjectName(QStringLiteral("prsReviewSend"));
    footerLayout->addWidget(d->reviewCount);
    footerLayout->addWidget(d->reviewSend);
    d->reviewFooter->hide();

    auto* listScroll = new QScrollArea;
    listScroll->setObjectName(QStringLiteral("prsFilesList"));
    listScroll->setWidgetResizable(true);
    listScroll->setFrameShape(QFrame::NoFrame);
    d->listBody = new QWidget;
    d->listBody->setObjectName(QStringLiteral("prsFilesListBody"));
    d->listBody->setAttribute(Qt::WA_StyledBackground);
    d->listLayout = new QVBoxLayout(d->listBody);
    d->listLayout->setContentsMargins(0, 0, 0, 0);
    d->listLayout->setSpacing(0);
    listScroll->setWidget(d->listBody);

    auto* listColumn = new QWidget;
    listColumn->setObjectName(QStringLiteral("prsFilesColumn"));
    listColumn->setAttribute(Qt::WA_StyledBackground);
    listColumn->setFixedWidth(theme::px(224));
    auto* listColumnLayout = new QVBoxLayout(listColumn);
    listColumnLayout->setContentsMargins(0, 0, 0, 0);
    listColumnLayout->setSpacing(0);
    listColumnLayout->addWidget(listScroll, 1);
    listColumnLayout->addWidget(d->reviewFooter);
    bodyLayout->addWidget(listColumn);

    auto* work = new QWidget;
    auto* workLayout = new QVBoxLayout(work);
    workLayout->setContentsMargins(0, 0, 0, 0);
    workLayout->setSpacing(0);

    auto* toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(theme::px(8), theme::px(4), theme::px(8), theme::px(4));
    toolbar->setSpacing(theme::px(4));
    d->prevDiff = makeIconButton(icons::Icon::ArrowUp, tr("Previous difference"));
    d->nextDiff = makeIconButton(icons::Icon::ArrowDown, tr("Next difference"));
    d->diffLabel = new QLabel;
    d->prevFile = makeIconButton(icons::Icon::ArrowLeft, tr("Previous file"));
    d->nextFile = makeIconButton(icons::Icon::ArrowRight, tr("Next file"));
    d->fileLabel = new QLabel;
    d->sideButton = new QPushButton(tr("Side by side"));
    d->sideButton->setCheckable(true);
    d->unifiedButton = new QPushButton(tr("Unified"));
    d->unifiedButton->setCheckable(true);
    auto* modes = new QButtonGroup(this);
    modes->setExclusive(true);
    modes->addButton(d->sideButton);
    modes->addButton(d->unifiedButton);
    d->sideButton->setChecked(true);

    toolbar->addWidget(d->prevDiff);
    toolbar->addWidget(d->nextDiff);
    toolbar->addWidget(d->diffLabel);
    toolbar->addStretch(1);
    toolbar->addWidget(d->prevFile);
    toolbar->addWidget(d->nextFile);
    toolbar->addWidget(d->fileLabel);
    toolbar->addStretch(1);
    toolbar->addWidget(d->sideButton);
    toolbar->addWidget(d->unifiedButton);
    workLayout->addLayout(toolbar);

    d->threadError = new QLabel;
    d->threadError->setObjectName(QStringLiteral("prsFilesThreadError"));
    d->threadError->setTextFormat(Qt::PlainText);
    d->threadError->setWordWrap(true);
    d->threadError->setContentsMargins(theme::px(12), theme::px(6), theme::px(12), theme::px(6));
    d->threadError->hide();
    d->threadOutdated = new QLabel;
    d->threadOutdated->setObjectName(QStringLiteral("prsFilesOutdated"));
    d->threadOutdated->setContentsMargins(theme::px(12), theme::px(6), theme::px(12), theme::px(6));
    d->threadOutdated->hide();
    workLayout->addWidget(d->threadError);
    workLayout->addWidget(d->threadOutdated);

    d->side = new diff::SideBySideDiffView;
    d->unifiedView = new diff::UnifiedDiffView;
    d->diffMessage = new QLabel;
    d->diffMessage->setAlignment(Qt::AlignCenter);
    d->diffMessage->setWordWrap(true);
    d->views = new QStackedWidget;
    d->views->addWidget(d->side);
    d->views->addWidget(d->unifiedView);
    d->views->addWidget(d->diffMessage);
    workLayout->addWidget(d->views, 1);
    bodyLayout->addWidget(work, 1);

    root->addWidget(d->body, 1);
    d->body->hide();
    d->message->hide();

    connect(d->prevDiff, &QToolButton::clicked, this, [this] { stepChunk(-1); });
    connect(d->nextDiff, &QToolButton::clicked, this, [this] { stepChunk(1); });
    connect(d->prevFile, &QToolButton::clicked, this, [this] { showFileStep(-1); });
    connect(d->nextFile, &QToolButton::clicked, this, [this] { showFileStep(1); });
    connect(d->sideButton, &QPushButton::clicked, this, [this] { setUnified(false); });
    connect(d->unifiedButton, &QPushButton::clicked, this, [this] { setUnified(true); });
    connect(d->side, &diff::SideBySideDiffView::currentChunkChanged, this, [this] { updateToolbar(); });
    connect(d->unifiedView, &diff::UnifiedDiffView::currentChunkChanged, this, [this] { updateToolbar(); });
    connect(d->side, &diff::SideBySideDiffView::lineMarkerClicked, this, &PrsFilesView::onMarkerClicked);
    connect(d->unifiedView, &diff::UnifiedDiffView::lineMarkerClicked, this, &PrsFilesView::onMarkerClicked);
    connect(d->side, &diff::SideBySideDiffView::addCommentRequested, this, &PrsFilesView::requestComment);
    connect(d->unifiedView, &diff::UnifiedDiffView::addCommentRequested, this, &PrsFilesView::requestComment);
    connect(d->reviewSend, &QPushButton::clicked, this, [this] { emit sendReviewRequested(d->pr); });
    connect(d->threadOutdated, &QLabel::linkActivated, this, [this] {
        for (const auto& thread : std::as_const(d->threads)) {
            if (!thread.outdated)
                continue;
            openCard({thread}, {}, d->threadOutdated->mapToGlobal(d->threadOutdated->rect().bottomLeft()));
            return;
        }
    });
}

PrsFilesView::~PrsFilesView()
{
    closeThread();
}

void PrsFilesView::setBackend(backend::AgentBackend* agentBackend)
{
    d->backend = agentBackend;
    loadThreads();
}

void PrsFilesView::setReviewSession(review::ReviewSession* session)
{
    d->review = session;
    if (!session)
        return;
    connect(session, &review::ReviewSession::changed, this, [this](const QString& paneId) {
        if (paneId == review::pullRequestReviewKey(d->pr.id))
            updateReview();
    });
}

void PrsFilesView::setPullRequest(const protocol::PullRequest& pr, const QList<Candidate>& candidates)
{
    QStringList parts{pr.id, pr.headRef, pr.headOid, pr.baseRef};
    for (const auto& candidate : candidates)
        parts << candidate.path << candidate.agentName;
    const QString key = parts.join(QLatin1Char('\n'));
    if (key == d->key)
        return;

    d->key = key;
    d->pr = pr;
    d->scan = {};
    d->file = {};
    d->fileLoaded = false;
    d->selected = -1;
    d->pendingPath.clear();
    d->pendingLine = 0;
    d->threads.clear();
    d->threadsError.clear();
    const int generation = ++d->generation;
    closeThread();

    rebuildList();
    updateThreadNotes();
    updateReviewFooter();
    d->band->hide();
    d->body->hide();
    d->message->setText(tr("Loading the branch..."));
    d->message->show();

    auto* watcher = new QFutureWatcher<ScanResult>(this);
    connect(watcher, &QFutureWatcher<ScanResult>::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation != d->generation)
            return;
        d->scan = watcher->result();
        showScan();
    });
    watcher->setFuture(QtConcurrent::run(scanWorktrees, pr.headRef, pr.baseRef, pr.headOid, candidates));
    loadThreads();
}

void PrsFilesView::loadThreads()
{
    if (!d->backend || d->pr.id.isEmpty() || !d->backend->supportsPullRequests())
        return;
    QPointer<PrsFilesView> self(this);
    const QString key = d->key;
    d->backend->pullRequestThreads(d->pr.id, [self, key](bool ok, const QList<protocol::PullRequestThread>& threads,
                                                         const QString& error) {
        if (!self || self->d->key != key)
            return;
        self->d->threads = ok ? threads : QList<protocol::PullRequestThread>{};
        self->d->threadsError = ok ? QString() : error;
        self->applyThreads();
    });
}

void PrsFilesView::applyThreads()
{
    rebuildList();
    updateThreadNotes();
    if (showingDiff())
        markLines();
}

void PrsFilesView::updateThreadNotes()
{
    d->threadError->setText(tr("Could not read the GitHub conversations: %1").arg(d->threadsError));
    d->threadError->setVisible(!d->threadsError.isEmpty());

    const int outdated = std::count_if(d->threads.cbegin(), d->threads.cend(),
                                       [](const protocol::PullRequestThread& thread) { return thread.outdated; });
    d->threadOutdated->setText(QStringLiteral("<a href=\"outdated\">%1</a>")
                                   .arg(tr("%1 outdated conversation(s)").arg(outdated)));
    d->threadOutdated->setVisible(outdated > 0);
}

void PrsFilesView::markLines()
{
    QList<int> left;
    QList<int> right;
    const QString path = currentPath();
    for (const auto& thread : std::as_const(d->threads)) {
        if (thread.path != path || thread.outdated || thread.line <= 0)
            continue;
        if (thread.side == QLatin1String("LEFT"))
            left << thread.line - 1;
        else if (thread.side == QLatin1String("RIGHT"))
            right << thread.line - 1;
    }
    if (d->review) {
        for (const review::ReviewComment& comment : d->review->commentsForFile(review::pullRequestReviewKey(d->pr.id), path))
            right << comment.line;
    }
    d->side->setLineMarkers(left, right);
    d->unifiedView->setLineMarkers(left, right);
}

void PrsFilesView::onMarkerClicked(bool rightSide, int line, QPoint globalPos)
{
    const QString side = rightSide ? QStringLiteral("RIGHT") : QStringLiteral("LEFT");
    const QString path = currentPath();
    QList<protocol::PullRequestThread> matches;
    for (const auto& thread : std::as_const(d->threads)) {
        if (thread.path == path && !thread.outdated && thread.line > 0 && thread.side == side && thread.line - 1 == line)
            matches << thread;
    }
    QList<review::ReviewComment> pending;
    if (rightSide && d->review) {
        for (const review::ReviewComment& comment : d->review->commentsForFile(review::pullRequestReviewKey(d->pr.id), path)) {
            if (comment.line == line)
                pending << comment;
        }
    }
    if (!matches.isEmpty() || !pending.isEmpty())
        openCard(matches, pending, globalPos);
}

void PrsFilesView::openCard(const QList<protocol::PullRequestThread>& threads, const QList<review::ReviewComment>& pending,
                            QPoint anchorGlobal)
{
    closeThread();
    if (threads.isEmpty() && pending.isEmpty())
        return;

    QVBoxLayout* column = startCard(pending.isEmpty() ? tr("Conversation on GitHub") : tr("Pending comment"));

    for (const review::ReviewComment& comment : pending) {
        auto* body = new QLabel(comment.body);
        body->setObjectName(QStringLiteral("prsPendingBody"));
        body->setTextFormat(Qt::PlainText);
        body->setWordWrap(true);
        column->addWidget(body);
        auto* actions = new QHBoxLayout;
        auto* remove = new QPushButton(tr("Remove"));
        remove->setObjectName(QStringLiteral("prsPendingRemove"));
        connect(remove, &QPushButton::clicked, this, [this, id = comment.id] { removePending(id); });
        actions->addWidget(remove);
        actions->addStretch(1);
        column->addLayout(actions);
    }

    for (const auto& thread : threads) {
        if (thread.resolved) {
            auto* resolved = new QLabel(tr("resolved"));
            resolved->setObjectName(QStringLiteral("prsThreadResolved"));
            column->addWidget(resolved);
        }
        for (const auto& comment : thread.comments) {
            auto* author = new QLabel(comment.author);
            QFont authorFont = author->font();
            authorFont.setBold(true);
            author->setFont(authorFont);
            auto* meta = new QHBoxLayout;
            meta->addWidget(author);
            auto* age = new QLabel(ageText(comment.createdAt));
            age->setObjectName(QStringLiteral("prsThreadAge"));
            meta->addWidget(age);
            if (comment.isNew) {
                auto* fresh = new QLabel(tr("new"));
                fresh->setObjectName(QStringLiteral("prsThreadNew"));
                meta->addWidget(fresh);
            }
            meta->addStretch(1);
            column->addLayout(meta);

            auto* body = new QLabel;
            body->setObjectName(QStringLiteral("prsThreadBody"));
            body->setTextFormat(Qt::RichText);
            body->setText(markdown::toHtml(comment.body, font()));
            body->setWordWrap(true);
            body->setOpenExternalLinks(true);
            column->addWidget(body);
        }

        auto* actions = new QHBoxLayout;
        auto* open = new QPushButton(tr("Open on GitHub"));
        open->setEnabled(!thread.url.isEmpty());
        connect(open, &QPushButton::clicked, this, [url = thread.url] { QDesktopServices::openUrl(QUrl(url)); });
        auto* send = new QPushButton(tr("Send to agent"));
        connect(send, &QPushButton::clicked, this, [this, thread] { emit sendThreadToAgentRequested(d->pr, thread); });
        actions->addWidget(open);
        actions->addWidget(send);
        actions->addStretch(1);
        column->addLayout(actions);
    }

    showCard(anchorGlobal);
}

QVBoxLayout* PrsFilesView::startCard(const QString& title)
{
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("prsThreadCard"));
    card->setFrameShape(QFrame::StyledPanel);
    d->threadCard = card;
    auto* column = new QVBoxLayout(card);
    column->setContentsMargins(theme::px(12), theme::px(8), theme::px(12), theme::px(8));
    column->setSpacing(theme::px(8));

    auto* head = new QHBoxLayout;
    auto* heading = new QLabel(title);
    QFont titleFont = heading->font();
    titleFont.setBold(true);
    heading->setFont(titleFont);
    head->addWidget(heading);
    head->addStretch(1);
    auto* close = new QToolButton;
    close->setText(QStringLiteral("\u00D7"));
    close->setToolTip(tr("Close"));
    close->setAutoRaise(true);
    connect(close, &QToolButton::clicked, this, [this] { closeThread(); });
    head->addWidget(close);
    column->addLayout(head);
    return column;
}

void PrsFilesView::showCard(QPoint anchorGlobal)
{
    QFrame* card = d->threadCard;
    card->setFixedWidth(width() * 6 / 10);
    card->adjustSize();
    placeThreadCard(anchorGlobal);
    card->show();
    card->raise();
    QCoreApplication::instance()->installEventFilter(this);
}

void PrsFilesView::removePending(int id)
{
    closeThread();
    if (d->review)
        d->review->remove(id);
}

void PrsFilesView::requestComment(int rightLine)
{
    const QStringList& lines = d->file.document.rightLines;
    const QString lineText = rightLine >= 0 && rightLine < lines.size() ? lines.at(rightLine) : QString();
    closeThread();
    emit commentRequested(review::pullRequestReviewKey(d->pr.id), currentPath(), rightLine, lineText, QCursor::pos());
}

void PrsFilesView::updateReview()
{
    updateReviewFooter();
    if (showingDiff())
        markLines();
}

void PrsFilesView::updateReviewFooter()
{
    const int count = d->review ? d->review->count(review::pullRequestReviewKey(d->pr.id)) : 0;
    d->reviewCount->setText(tr("Pending review · %1").arg(count));
    d->reviewSend->setText(tr("Send to agent (%1)").arg(count));
    d->reviewSend->setVisible(!d->pr.terminalId.isEmpty());
    d->reviewFooter->setVisible(count > 0);
}

void PrsFilesView::closeThread()
{
    if (!d->threadCard)
        return;
    QCoreApplication::instance()->removeEventFilter(this);
    d->threadCard->hide();
    d->threadCard->deleteLater();
    d->threadCard = nullptr;
}

void PrsFilesView::placeThreadCard(QPoint anchorGlobal)
{
    QFrame* card = d->threadCard;
    const QPoint anchor = mapFromGlobal(anchorGlobal);
    const int x = std::clamp(anchor.x() - card->width() / 2, 0, std::max(0, width() - card->width()));
    const int y = std::clamp(anchor.y() + theme::px(12), 0, std::max(0, height() - card->height()));
    card->move(x, y);
}

bool PrsFilesView::eventFilter(QObject* watched, QEvent* event)
{
    if (d->threadCard && event->type() == QEvent::KeyPress
        && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        closeThread();
        return true;
    }
    if (d->threadCard && event->type() == QEvent::MouseButtonPress) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QPoint inCard = d->threadCard->mapFromGlobal(mouse->globalPosition().toPoint());
        if (!d->threadCard->rect().contains(inCard))
            closeThread();
    }
    return QWidget::eventFilter(watched, event);
}

bool PrsFilesView::hasUnresolvedThread(const QString& path) const
{
    return std::any_of(d->threads.cbegin(), d->threads.cend(), [&path](const protocol::PullRequestThread& thread) {
        return thread.path == path && !thread.resolved;
    });
}

QString PrsFilesView::ageText(const QString& isoTime) const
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

void PrsFilesView::openFile(const QString& path, int rightLine)
{
    d->pendingPath = path;
    d->pendingLine = rightLine;
    selectPendingFile();
}

void PrsFilesView::selectPendingFile()
{
    if (d->pendingPath.isEmpty() || !d->scan.found)
        return;
    const QString path = d->pendingPath;
    const int line = d->pendingLine;
    d->pendingPath.clear();
    d->pendingLine = 0;
    const auto& files = d->scan.files;
    const auto found = std::find_if(files.cbegin(), files.cend(),
                                    [&path](const git::FileChange& change) { return change.path == path; });
    if (found == files.cend())
        return;
    showFile(static_cast<int>(found - files.cbegin()));
    d->pendingLine = line;
}

int PrsFilesView::fileCount() const
{
    return d->scan.found ? d->scan.files.size() : 0;
}

QString PrsFilesView::worktreePath() const
{
    return d->scan.found && !d->scan.baseMissing ? d->scan.path : QString();
}

QString PrsFilesView::headRef() const
{
    return d->scan.found ? d->scan.ref : d->pr.headRef;
}

QString PrsFilesView::bandText() const
{
    if (d->band->isHidden())
        return {};
    QStringList lines{d->bandTitle->text(), d->bandRange->text()};
    if (!d->bandAhead->text().isEmpty())
        lines << d->bandAhead->text();
    return lines.join(QLatin1Char('\n'));
}

QString PrsFilesView::messageText() const
{
    return d->message->isHidden() ? QString() : d->message->text();
}

QString PrsFilesView::currentPath() const
{
    if (d->selected < 0 || d->selected >= d->scan.files.size())
        return {};
    return d->scan.files.at(d->selected).path;
}

bool PrsFilesView::showingDiff() const
{
    const QWidget* page = d->views->currentWidget();
    return page == d->side || page == d->unifiedView;
}

void PrsFilesView::showScan()
{
    const ScanResult& scan = d->scan;
    d->selected = -1;
    d->fileLoaded = false;

    if (!scan.found) {
        rebuildList();
        d->band->hide();
        d->body->hide();
        d->message->setText(tr("This branch was not found in the folders of the space.") + QStringLiteral("<br><a href=\"%1\">%2</a>")
                                .arg(d->pr.url.toHtmlEscaped(), tr("Open the PR on GitHub")));
        d->message->show();
        emit changesLoaded(-1);
        return;
    }

    d->bandTitle->setText(scan.checkedOut
                              ? tr("Local branch in the worktree of %1")
                                    .arg(scan.agentName.isEmpty() ? scan.path : scan.agentName)
                              : tr("Branch not checked out here; diff from local refs"));
    d->bandRange->setText(QStringLiteral("origin/%1...%2").arg(d->pr.baseRef, scan.ref));
    QStringList notes;
    if (scan.aheadBehind.known && scan.aheadBehind.ahead > 0)
        notes << tr("Local branch is %1 commit(s) ahead of the PR").arg(scan.aheadBehind.ahead);
    const bool headNotFetched = !d->pr.headOid.isEmpty() && !scan.aheadBehind.known;
    if (headNotFetched || scan.aheadBehind.behind > 0)
        notes << tr("The PR has commits this worktree does not have");
    d->bandAhead->setText(notes.join(QLatin1Char('\n')));
    d->bandAhead->setVisible(!notes.isEmpty());
    d->band->show();

    if (scan.baseMissing || !scan.error.isEmpty()) {
        rebuildList();
        d->body->hide();
        d->message->setText(scan.baseMissing
                                ? tr("origin/%1 does not exist in this worktree. Run git fetch in it.").arg(d->pr.baseRef)
                                : scan.error);
        d->message->show();
        emit changesLoaded(-1);
        return;
    }

    std::sort(d->scan.files.begin(), d->scan.files.end(),
              [](const git::FileChange& a, const git::FileChange& b) { return a.path < b.path; });
    d->message->hide();
    d->body->show();
    rebuildList();
    showDiffMessage(tr("Select a file to see its diff."));
    updateToolbar();
    selectPendingFile();
    emit changesLoaded(d->scan.files.size());
}

void PrsFilesView::rebuildList()
{
    while (QLayoutItem* item = d->listLayout->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    const QList<git::FileChange>& files = d->scan.files;
    QString previousFolder;
    for (int i = 0; i < files.size(); ++i) {
        const git::FileChange& file = files.at(i);
        const QString folder = folderOf(file.path);
        if (i == 0 || folder != previousFolder) {
            auto* header = new QLabel(folder.isEmpty() ? tr("Root") : folder);
            header->setObjectName(QStringLiteral("prsFileFolder"));
            d->listLayout->addWidget(header);
            previousFolder = folder;
        }

        auto* row = new FileRow;
        row->setObjectName(QStringLiteral("prsFileRow"));
        row->setProperty("index", i);
        row->setProperty("path", file.path);
        row->setToolTip(file.path);
        row->setCursor(Qt::PointingHandCursor);
        row->onClick = [this, i] { showFile(i); };

        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(theme::px(14), theme::px(4), theme::px(8), theme::px(4));
        layout->setSpacing(theme::px(6));
        const QString letter = kindLetter(file.kind);
        auto* kind = new QLabel(letter);
        kind->setObjectName(QStringLiteral("prsFileKind"));
        kind->setProperty("kind", letter);
        auto* name = new QLabel(baseNameOf(file.path));
        name->setObjectName(QStringLiteral("prsFileName"));
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto* counts = new QLabel(file.binary
                                      ? tr("binary")
                                      : QStringLiteral("<span style=\"color:#73BD79\">+%1</span> "
                                                       "<span style=\"color:#E06C75\">-%2</span>")
                                            .arg(file.additions)
                                            .arg(file.deletions));
        counts->setObjectName(QStringLiteral("prsFileCounts"));
        layout->addWidget(kind);
        layout->addWidget(name, 1);
        if (hasUnresolvedThread(file.path)) {
            auto* dot = new QLabel(QStringLiteral("\u25CF"));
            dot->setObjectName(QStringLiteral("prsFileThread"));
            dot->setToolTip(tr("Unresolved conversation on GitHub"));
            dot->setStyleSheet(QStringLiteral("color: %1;").arg(theme::accent().name()));
            layout->addWidget(dot);
        }
        layout->addWidget(counts);
        d->listLayout->addWidget(row);
    }
    d->listLayout->addStretch(1);
    updateRowSelection();
}

void PrsFilesView::updateRowSelection()
{
    for (QWidget* row : d->listBody->findChildren<QWidget*>(QStringLiteral("prsFileRow")))
        setRowSelected(row, row->property("index").toInt() == d->selected);
}

void PrsFilesView::showFile(int index)
{
    if (index < 0 || index >= d->scan.files.size())
        return;
    d->selected = index;
    d->fileLoaded = false;
    d->pendingLine = 0;
    closeThread();
    updateRowSelection();
    showDiffMessage(tr("Loading the diff..."));
    updateToolbar();

    const int generation = ++d->generation;
    auto* watcher = new QFutureWatcher<FileResult>(this);
    connect(watcher, &QFutureWatcher<FileResult>::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation != d->generation)
            return;
        d->file = watcher->result();
        d->fileLoaded = true;
        showFileResult();
    });
    watcher->setFuture(QtConcurrent::run(loadFile, d->scan.path, d->pr.baseRef, d->scan.ref,
                                         d->scan.files.at(index).path));
}

void PrsFilesView::showFileStep(int step)
{
    showFile(d->selected + step);
}

void PrsFilesView::showFileResult()
{
    const FileResult& file = d->file;
    if (!file.ok) {
        showDiffMessage(tr("Could not read the diff of this file."));
    } else if (file.binary) {
        showDiffMessage(tr("Binary file"));
    } else if (!d->unified && file.lines > kMaxSideLines) {
        showDiffMessage(tr("File too large for the side-by-side diff (%1 lines)").arg(file.lines));
    } else {
        QWidget* page = d->unified ? static_cast<QWidget*>(d->unifiedView) : static_cast<QWidget*>(d->side);
        if (d->unified)
            d->unifiedView->setDocument(file.document);
        else
            d->side->setDocument(file.document);
        markLines();
        d->views->setCurrentWidget(page);
        if (activeChunkCount() > 0)
            goToChunk(d->pendingLine > 0 ? chunkAtRightLine(file.document, d->pendingLine) : 0);
        d->pendingLine = 0;
    }
    updateToolbar();
}

void PrsFilesView::showDiffMessage(const QString& text)
{
    d->diffMessage->setText(text);
    d->views->setCurrentWidget(d->diffMessage);
}

void PrsFilesView::setUnified(bool unified)
{
    d->unified = unified;
    d->sideButton->setChecked(!unified);
    d->unifiedButton->setChecked(unified);
    if (d->fileLoaded)
        showFileResult();
}

void PrsFilesView::stepChunk(int step)
{
    if (!showingDiff())
        return;
    if (d->unified && step > 0)
        d->unifiedView->nextChunk();
    else if (d->unified)
        d->unifiedView->previousChunk();
    else if (step > 0)
        d->side->nextChunk();
    else
        d->side->previousChunk();
    updateToolbar();
}

void PrsFilesView::goToChunk(int index)
{
    if (d->unified)
        d->unifiedView->goToChunk(index);
    else
        d->side->goToChunk(index);
    updateToolbar();
}

int PrsFilesView::activeChunkCount() const
{
    return d->unified ? d->unifiedView->chunkCount() : d->side->chunkCount();
}

int PrsFilesView::activeChunk() const
{
    return d->unified ? d->unifiedView->currentChunk() : d->side->currentChunk();
}

void PrsFilesView::updateToolbar()
{
    const bool diff = showingDiff();
    const int count = diff ? activeChunkCount() : 0;
    const int current = diff ? activeChunk() : -1;
    d->diffLabel->setText(count > 0 ? tr("Difference %1 of %2").arg(current + 1).arg(count) : QString());
    d->prevDiff->setEnabled(count > 0 && current > 0);
    d->nextDiff->setEnabled(count > 0 && current < count - 1);

    const int files = fileCount();
    d->fileLabel->setText(tr("%1/%2 files").arg(d->selected + 1).arg(files));
    d->prevFile->setEnabled(d->selected > 0);
    d->nextFile->setEnabled(d->selected < files - 1);
}

}
