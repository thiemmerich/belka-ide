#include "prsview.h"

#include "backend/agentbackend.h"
#include "app/markdown.h"
#include "dialogframe.h"
#include "prscommitsview.h"
#include "prsfilesview.h"
#include "prsstyle.h"
#include "prsthreadsview.h"
#include "island.h"
#include "theme/theme.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>

namespace belka::app {

namespace {

using protocol::PullRequest;
using protocol::PullRequestCheck;
using protocol::PullRequestComment;
using protocol::PullRequestReview;

constexpr int kLeftWidth = 340;
constexpr int kClosedMaxHeight = 240;
constexpr int kAgeTickMs = 60000;
constexpr int kDiffLines = 2;

const QColor kOk{0x73, 0xBD, 0x79};
const QColor kBad{0xE0, 0x6C, 0x6C};
const QColor kRun{0x35, 0x74, 0xF0};
const QColor kWarn{0xE5, 0xA2, 0x3B};
const QColor kIdle{0x8A, 0x91, 0x9C};

enum class Tone { Ok, Bad, Run, Warn, Idle, Accent };
enum class CheckKind { Failed, Passed, Running };

QColor toneColor(Tone tone)
{
    switch (tone) {
    case Tone::Ok: return kOk;
    case Tone::Bad: return kBad;
    case Tone::Run: return kRun;
    case Tone::Warn: return kWarn;
    case Tone::Idle: return kIdle;
    case Tone::Accent: return theme::accent();
    }
    return kIdle;
}

QString rgba(const QColor& color, int alpha)
{
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(alpha);
}

QLabel* makeTag(const QString& text, Tone tone)
{
    const QColor color = toneColor(tone);
    auto* tag = new QLabel(text);
    tag->setObjectName(QStringLiteral("prTag"));
    tag->setStyleSheet(QStringLiteral("QLabel { background: %1; color: %2; border-radius: %3px; padding: 1px %4px; font-size: %5px; }")
                           .arg(rgba(color, 41), color.name())
                           .arg(theme::px(8))
                           .arg(theme::px(7))
                           .arg(theme::px(11)));
    return tag;
}

CheckKind checkKind(const QString& state)
{
    static const QStringList failed{QStringLiteral("failing"), QStringLiteral("failure"), QStringLiteral("failed"),
                                    QStringLiteral("error"), QStringLiteral("fail"), QStringLiteral("timed_out")};
    static const QStringList passed{QStringLiteral("passing"), QStringLiteral("success"), QStringLiteral("passed"),
                                    QStringLiteral("pass"), QStringLiteral("neutral"), QStringLiteral("skipped")};
    if (failed.contains(state))
        return CheckKind::Failed;
    if (passed.contains(state))
        return CheckKind::Passed;
    return CheckKind::Running;
}

QString richTitle(const PullRequest& pr)
{
    return pr.title.toHtmlEscaped() + QStringLiteral(" <span style='color:#7F8691; font-weight:400;'>")
        + pr.repo.toHtmlEscaped() + QLatin1Char('#') + QString::number(pr.number) + QStringLiteral("</span>");
}

const PullRequest* findIn(const QList<PullRequest>& list, const QString& prId)
{
    const auto found = std::find_if(list.cbegin(), list.cend(), [&prId](const PullRequest& item) { return item.id == prId; });
    return found == list.cend() ? nullptr : &*found;
}

void clearLayout(QLayout* layout)
{
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        else if (QLayout* child = item->layout())
            clearLayout(child);
        delete item;
    }
}

QFont monoFont()
{
    return theme::monoFont();
}

void setMarkdownText(QLabel* label, const QString& text)
{
    const auto doc = markdown::toDocument(text, label->font(), -1);
    QTextBlockFormat noTopMargin;
    noTopMargin.setTopMargin(0);
    QTextCursor(doc->firstBlock()).mergeBlockFormat(noTopMargin);
    QTextBlockFormat noBottomMargin;
    noBottomMargin.setBottomMargin(0);
    QTextCursor(doc->lastBlock()).mergeBlockFormat(noBottomMargin);

    label->setTextFormat(Qt::RichText);
    label->setOpenExternalLinks(true);
    label->setTextInteractionFlags(Qt::TextBrowserInteraction);
    label->setWordWrap(true);
    label->setText(doc->toHtml());
}

QFrame* newSection(const QString& title, QVBoxLayout*& layout)
{
    auto* section = new QFrame;
    section->setObjectName(QStringLiteral("prSection"));
    layout = new QVBoxLayout(section);
    layout->setContentsMargins(theme::px(18), theme::px(12), theme::px(18), theme::px(12));
    layout->setSpacing(theme::px(6));
    auto* heading = new QLabel(title.toUpper());
    heading->setObjectName(QStringLiteral("prSectionTitle"));
    layout->addWidget(heading);
    return section;
}

class ClickFrame : public QFrame {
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

}

QString prsStyleSheet()
{
    const QString accent = theme::css(theme::accent());
    return QStringLiteral(R"(
        #prsView QLabel, #issuesView QLabel { color: #C8CCD4; background: transparent; }
        QFrame#prsHead, QFrame#prDetailHead { background: transparent; border-bottom: 1px solid #393B40; }
        QLabel#prsHeadTitle { color: #DFE1E5; font-weight: bold; font-size: 13px; }
        QLabel#prsMuted, QLabel#prsUpdated, QLabel#prAgo, QLabel#prMeta { color: #7F8691; font-size: 12px; }
        QLabel#prsNotice { color: #E5A23B; background: rgba(229, 162, 59, 36); border-radius: 5px; padding: 6px 10px; margin: 8px 10px 0 10px; font-size: 12px; }
        QLabel#prsUnsupported { color: #7F8691; font-style: italic; }
        QLabel#prEmpty { color: #7F8691; font-style: italic; font-size: 12px; padding: 4px 8px; }
        QFrame#prRow { border-left: 3px solid transparent; border-radius: 6px; }
        QFrame#prRow[selected="true"] { background: #343B47; border-left: 3px solid %1; }
        QLabel#prTitle, QLabel#prDetailTitle { color: #DFE1E5; font-weight: bold; }
        QLabel#prDetailTitle { font-size: 16px; }
        QFrame#prClosedRow { border-bottom: 1px solid #393B40; }
        QPushButton#prButton { border: 1px solid #393B40; border-radius: 5px; padding: 3px 10px; font-size: 12px; color: #C8CCD4; background: #2B2D30; }
        QPushButton#prButton:hover { background: #343B47; }
        QPushButton#prPrimary { border: 1px solid %1; border-radius: 5px; padding: 3px 10px; font-size: 12px; font-weight: 600; color: #1E1F22; background: %1; }
        QPushButton#prPrimary:disabled { border-color: #343B47; color: #7F8691; background: #343B47; }
        QPushButton#prDanger { border: 1px solid #E06C6C; border-radius: 5px; padding: 3px 10px; font-size: 12px; color: #E06C6C; background: transparent; }
        QPushButton#prLink { border: none; background: transparent; color: %1; font-size: 12px; padding: 0 4px; }
        QPushButton#prTab { border: none; border-bottom: 2px solid transparent; background: transparent; color: #7F8691; font-size: 12px; padding: 6px 10px; }
        QPushButton#prTab:checked { color: #DFE1E5; font-weight: 600; border-bottom: 2px solid %1; }
        QPushButton#prClosedToggle { border: none; background: transparent; color: #7F8691; font-size: 12px; padding: 9px 14px; text-align: left; }
        QFrame#prSection { border-bottom: 1px solid #393B40; }
        QLabel#prSectionTitle { color: #7F8691; font-size: 12px; font-weight: 600; }
        QLabel#prStrong { color: #DFE1E5; font-weight: bold; }
        QFrame#prComment { border: 1px solid #393B40; border-radius: 6px; background: #1E1F22; }
        QFrame#prCommentFile { background: #2B2D30; }
        QLabel#prFile { color: #7F8691; }
        QLabel#prCommentBody { color: #C8CCD4; }
        QLabel#prLog { color: #BCBEC4; background: #1E2127; border-radius: 5px; padding: 8px 10px; }
        QWidget#prCode { background: #1E1F22; }
        QFrame#prsFilesBand { background: #2B2D30; border-bottom: 1px solid #393B40; }
        QLabel#prsFilesBandTitle { color: #C8CCD4; font-size: 11.5px; font-weight: 600; }
        QLabel#prsFilesRange, QLabel#prsFilesAhead { color: #7F8691; font-size: 11.5px; }
        QWidget#prsFilesColumn { background: #2B2D30; border-right: 1px solid #393B40; }
        QWidget#prsFilesListBody { background: #2B2D30; }
        QScrollArea#prsFilesList, QScrollArea#prsFilesList > QWidget#qt_scrollarea_viewport { background: #2B2D30; border: none; }
        QLabel#prsFileFolder { color: #7F8691; font-size: 12px; padding: 6px 8px 2px 8px; }
        QLabel#prsFileName { color: #DFE1E5; font-size: 12.5px; }
        QLabel#prsFileKind { color: #7F8691; font-size: 11px; font-weight: 600; }
        QLabel#prsFileKind[kind="M"], QLabel#prsFileKind[kind="R"] { color: #6F9FF5; }
        QLabel#prsFileKind[kind="A"], QLabel#prsFileKind[kind="?"] { color: #73BD79; }
        QLabel#prsFileCounts { color: #7F8691; font-size: 11px; }
        QScrollArea#prsScroll, QScrollArea#prsScroll > QWidget#qt_scrollarea_viewport,
        QWidget#prsListHost, QWidget#prDetail { background: transparent; border: none; }
    )")
        .arg(accent);
}

enum class DetailTab { Summary, Files, Comments, Commits };

struct PrsView::Private {
    backend::AgentBackend* backend = nullptr;
    model::Snapshot snapshot;
    QString workspaceId;
    QList<protocol::PullRequest> open;
    QList<protocol::PullRequest> closed;
    QString selectedId;
    bool closedExpanded = false;
    bool supported = true;
    bool active = false;
    QString syncCode;
    QString syncMessage;

    QPushButton* find = nullptr;
    QLabel* unsupported = nullptr;
    QWidget* content = nullptr;
    QLabel* count = nullptr;
    QLabel* updated = nullptr;
    QLabel* notice = nullptr;
    QVBoxLayout* listLayout = nullptr;
    QVBoxLayout* closedLayout = nullptr;
    QPushButton* closedToggle = nullptr;
    QScrollArea* closedScroll = nullptr;
    QVBoxLayout* detailLayout = nullptr;
    QTimer* ageTimer = nullptr;
    PrsFilesView* files = nullptr;
    PrsThreadsView* threads = nullptr;
    PrsCommitsView* commits = nullptr;
    QPointer<QPushButton> filesTab;
    QPointer<QPushButton> threadsTab;
    QPointer<QPushButton> commitsTab;
    QList<protocol::AgentWorktree> worktrees;
    DetailTab detailTab = DetailTab::Summary;
    QString filesPrId;
    int filesCount = -1;
    int threadsCount = -1;
    int commitsCount = -1;
};

PrsView::PrsView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    buildUi();
}

PrsView::~PrsView() = default;

void PrsView::buildUi()
{
    setObjectName(QStringLiteral("prsView"));
    setStyleSheet(prsStyleSheet());
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this,
            [this] { setStyleSheet(prsStyleSheet()); });

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    d->unsupported = new QLabel(tr("PRs need an updated belka-server."));
    d->unsupported->setObjectName(QStringLiteral("prsUnsupported"));
    d->unsupported->setAlignment(Qt::AlignCenter);
    d->unsupported->setWordWrap(true);
    d->unsupported->hide();

    d->content = new QWidget;
    auto* row = new QHBoxLayout(d->content);
    row->setContentsMargins(theme::islandGap, theme::islandGap, theme::islandGap, theme::islandGap);
    row->setSpacing(theme::islandGap);

    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);

    auto* head = new QFrame;
    head->setObjectName(QStringLiteral("prsHead"));
    auto* headLayout = new QVBoxLayout(head);
    headLayout->setContentsMargins(14, 10, 14, 10);
    headLayout->setSpacing(2);
    auto* headRow = new QWidget;
    auto* rowLayout = new QHBoxLayout(headRow);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(8);
    auto* title = new QLabel(tr("PRs"));
    title->setObjectName(QStringLiteral("prsHeadTitle"));
    d->count = new QLabel;
    d->count->setObjectName(QStringLiteral("prsMuted"));
    d->updated = new QLabel;
    d->updated->setObjectName(QStringLiteral("prsUpdated"));
    d->updated->hide();
    auto* refresh = new QPushButton(QStringLiteral("⟳"));
    refresh->setObjectName(QStringLiteral("prButton"));
    refresh->setToolTip(tr("Refresh"));
    d->find = new QPushButton(tr("Find PRs"));
    d->find->setObjectName(QStringLiteral("prButton"));
    d->find->setToolTip(tr("Look for open PRs of the branches in the agents' worktrees"));
    auto* add = new QPushButton(QStringLiteral("+"));
    add->setObjectName(QStringLiteral("prButton"));
    add->setToolTip(tr("Add a PR by URL"));
    rowLayout->addWidget(title);
    rowLayout->addWidget(d->count, 1);
    rowLayout->addWidget(refresh);
    rowLayout->addWidget(d->find);
    rowLayout->addWidget(add);
    headLayout->addWidget(headRow);
    headLayout->addWidget(d->updated);
    leftLayout->addWidget(head);

    connect(refresh, &QPushButton::clicked, this, [this] {
        if (!d->backend || d->workspaceId.isEmpty())
            return;
        const QString space = d->workspaceId;
        QPointer<PrsView> self(this);
        d->backend->refreshPullRequests(space, [self, space](bool ok, const QString&, const QString& error) {
            if (!self || self->d->workspaceId != space || ok)
                return;
            emit self->statusMessage(self->errorText(error));
        });
    });
    connect(d->find, &QPushButton::clicked, this, [this] { findAgentPullRequests(); });
    connect(add, &QPushButton::clicked, this, [this] { askAddPullRequest(); });

    d->notice = new QLabel;
    d->notice->setObjectName(QStringLiteral("prsNotice"));
    d->notice->setWordWrap(true);
    d->notice->hide();
    leftLayout->addWidget(d->notice);

    auto* listHost = new QWidget;
    listHost->setObjectName(QStringLiteral("prsListHost"));
    d->listLayout = new QVBoxLayout(listHost);
    d->listLayout->setContentsMargins(6, 6, 6, 6);
    d->listLayout->setSpacing(2);
    auto* listScroll = new QScrollArea;
    listScroll->setObjectName(QStringLiteral("prsScroll"));
    listScroll->setWidgetResizable(true);
    listScroll->setFrameShape(QFrame::NoFrame);
    listScroll->setWidget(listHost);
    leftLayout->addWidget(listScroll, 1);

    d->closedToggle = new QPushButton;
    d->closedToggle->setObjectName(QStringLiteral("prClosedToggle"));
    d->closedToggle->setCursor(Qt::PointingHandCursor);
    connect(d->closedToggle, &QPushButton::clicked, this, [this] {
        d->closedExpanded = !d->closedExpanded;
        rebuildClosed();
    });
    leftLayout->addWidget(d->closedToggle);

    auto* closedHost = new QWidget;
    closedHost->setObjectName(QStringLiteral("prsListHost"));
    d->closedLayout = new QVBoxLayout(closedHost);
    d->closedLayout->setContentsMargins(6, 0, 6, 6);
    d->closedLayout->setSpacing(2);
    d->closedScroll = new QScrollArea;
    d->closedScroll->setObjectName(QStringLiteral("prsScroll"));
    d->closedScroll->setWidgetResizable(true);
    d->closedScroll->setFrameShape(QFrame::NoFrame);
    d->closedScroll->setMaximumHeight(theme::px(kClosedMaxHeight));
    d->closedScroll->setWidget(closedHost);
    d->closedScroll->hide();
    leftLayout->addWidget(d->closedScroll);

    auto* leftIsland = new Island(left);
    leftIsland->setFixedWidth(theme::px(kLeftWidth));
    row->addWidget(leftIsland);

    auto* detailHost = new QWidget;
    detailHost->setObjectName(QStringLiteral("prDetail"));
    d->detailLayout = new QVBoxLayout(detailHost);
    d->detailLayout->setContentsMargins(0, 0, 0, 0);
    d->detailLayout->setSpacing(0);
    d->files = new PrsFilesView(detailHost);
    d->files->setMinimumHeight(theme::px(420));
    d->files->hide();
    connect(d->files, &PrsFilesView::changesLoaded, this, [this](int count) {
        d->filesCount = count;
        updateTabTexts();
        refreshCommits();
    });
    d->threads = new PrsThreadsView(detailHost);
    d->threads->hide();
    connect(d->threads, &PrsThreadsView::countChanged, this, [this](int count) {
        d->threadsCount = count;
        updateTabTexts();
    });
    connect(d->threads, &PrsThreadsView::openFileRequested, this,
            [this](const QString& path, int rightLine) { openThreadFile(path, rightLine); });
    d->commits = new PrsCommitsView(detailHost);
    d->commits->hide();
    connect(d->commits, &PrsCommitsView::countChanged, this, [this](int count) {
        d->commitsCount = count;
        updateTabTexts();
    });
    connect(d->files, &PrsFilesView::commentRequested, this,
            [this](const QString& reviewKey, const QString& file, int line, const QString& lineText, const QPoint& globalPos) {
                emit commentRequested(reviewKey, file, line, lineText, globalPos);
            });
    connect(d->files, &PrsFilesView::sendReviewRequested, this,
            [this](const protocol::PullRequest& pr) { emit sendReviewRequested(pr); });
    connect(d->files, &PrsFilesView::sendThreadToAgentRequested, this,
            [this](const protocol::PullRequest& pr, const protocol::PullRequestThread& thread) {
                emit sendThreadToAgentRequested(pr, thread);
            });
    auto* detailScroll = new QScrollArea;
    detailScroll->setObjectName(QStringLiteral("prsScroll"));
    detailScroll->setWidgetResizable(true);
    detailScroll->setFrameShape(QFrame::NoFrame);
    detailScroll->setWidget(detailHost);
    auto* right = new QWidget;
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->addWidget(detailScroll);
    row->addWidget(new Island(right), 1);

    root->addWidget(d->content, 1);
    root->addWidget(d->unsupported, 1);

    d->ageTimer = new QTimer(this);
    d->ageTimer->setInterval(kAgeTickMs);
    connect(d->ageTimer, &QTimer::timeout, this, [this] { updateAges(); });

    afterListChange();
}

void PrsView::setBackend(backend::AgentBackend* agentBackend)
{
    if (d->backend)
        disconnect(d->backend, nullptr, this, nullptr);
    d->backend = agentBackend;
    d->files->setBackend(agentBackend);
    d->threads->setBackend(agentBackend);
    if (!d->backend)
        return;
    connectBackend();
    setUnsupported(!d->backend->supportsPullRequests());
    loadPullRequests();
    loadWorktrees();
}

void PrsView::connectBackend()
{
    connect(d->backend, &backend::AgentBackend::pullRequestChanged, this, [this](const protocol::PullRequest& pr) {
        if (pr.spaceId == d->workspaceId)
            applyChange(pr);
    });
    connect(d->backend, &backend::AgentBackend::pullRequestRemoved, this,
            [this](const QString& prId, const QString& spaceId) {
                if (spaceId == d->workspaceId)
                    eraseFromLists(prId);
            });
    connect(d->backend, &backend::AgentBackend::pullRequestSyncError, this,
            [this](const QString& spaceId, const QString& code, const QString& message) {
                if (spaceId != d->workspaceId)
                    return;
                d->syncCode = code;
                d->syncMessage = message;
                updateNotice();
            });
    connect(d->backend, &backend::AgentBackend::agentWorktreesChanged, this, [this](const QString& spaceId) {
        if (spaceId == d->workspaceId)
            loadWorktrees();
    });
}

void PrsView::setUnsupported(bool unsupported)
{
    d->supported = !unsupported;
    d->content->setVisible(!unsupported);
    d->unsupported->setVisible(unsupported);
    if (unsupported) {
        d->open.clear();
        d->closed.clear();
        d->selectedId.clear();
        d->syncCode.clear();
        d->syncMessage.clear();
    }
    afterListChange();
}

void PrsView::setSnapshot(const model::Snapshot& snapshot)
{
    const QStringList before = agentNames();
    d->snapshot = snapshot;
    if (agentNames() == before)
        return;
    rebuildLists();
    rebuildClosed();
    rebuildDetail();
}

QStringList PrsView::agentNames() const
{
    QStringList names;
    for (const PullRequest& pr : std::as_const(d->open))
        names << agentName(pr.terminalId);
    for (const PullRequest& pr : std::as_const(d->closed))
        names << agentName(pr.terminalId);
    return names;
}

void PrsView::selectSpace(const QString& workspaceId)
{
    if (workspaceId == d->workspaceId)
        return;
    d->workspaceId = workspaceId;
    d->open.clear();
    d->closed.clear();
    d->selectedId.clear();
    d->syncCode.clear();
    d->syncMessage.clear();
    d->worktrees.clear();
    afterListChange();
    loadPullRequests();
    loadWorktrees();
}

void PrsView::setActive(bool active)
{
    d->active = active;
    if (!active) {
        d->ageTimer->stop();
        return;
    }
    d->ageTimer->start();
    updateAges();
    loadPullRequests();
}

void PrsView::loadPullRequests()
{
    if (!d->backend || d->workspaceId.isEmpty() || !d->backend->supportsPullRequests())
        return;
    const QString space = d->workspaceId;
    QPointer<PrsView> self(this);
    d->backend->listPullRequests(space, false, [self, space](bool ok, const QList<PullRequest>& prs, const QString& error) {
        if (!self || self->d->workspaceId != space)
            return;
        if (!ok) {
            emit self->statusMessage(self->errorText(error));
            return;
        }
        self->applyList(prs, false);
    });
    d->backend->listPullRequests(space, true, [self, space](bool ok, const QList<PullRequest>& prs, const QString& error) {
        if (!self || self->d->workspaceId != space)
            return;
        if (!ok) {
            emit self->statusMessage(self->errorText(error));
            return;
        }
        self->applyList(prs, true);
    });
}

void PrsView::applyList(const QList<PullRequest>& prs, bool closedList)
{
    QList<PullRequest> filtered;
    for (const PullRequest& pr : prs) {
        const bool isOpen = pr.state == QStringLiteral("open");
        if (isOpen != !closedList)
            continue;
        filtered.append(pr);
    }
    (closedList ? d->closed : d->open) = filtered;
    afterListChange();
}

void PrsView::applyChange(const PullRequest& pr)
{
    const bool isOpen = pr.state == QStringLiteral("open");
    QList<PullRequest>& target = isOpen ? d->open : d->closed;
    QList<PullRequest>& other = isOpen ? d->closed : d->open;
    other.erase(std::remove_if(other.begin(), other.end(), [&pr](const PullRequest& item) { return item.id == pr.id; }),
                other.end());
    const auto found = std::find_if(target.begin(), target.end(), [&pr](const PullRequest& item) { return item.id == pr.id; });
    if (found == target.end())
        target.append(pr);
    else
        *found = pr;
    afterListChange();
}

void PrsView::eraseFromLists(const QString& prId)
{
    const auto same = [&prId](const PullRequest& item) { return item.id == prId; };
    const int before = d->open.size() + d->closed.size();
    d->open.erase(std::remove_if(d->open.begin(), d->open.end(), same), d->open.end());
    d->closed.erase(std::remove_if(d->closed.begin(), d->closed.end(), same), d->closed.end());
    if (d->open.size() + d->closed.size() != before)
        afterListChange();
}

void PrsView::ensureSelection()
{
    if (findIn(d->open, d->selectedId))
        return;
    d->selectedId = d->open.isEmpty() ? QString() : d->open.constFirst().id;
}

void PrsView::afterListChange()
{
    ensureSelection();
    rebuildLists();
    rebuildClosed();
    rebuildDetail();
    updateNotice();
    updateHeader();
    emit countChanged(d->supported ? d->open.size() : 0);
}

void PrsView::updateNotice()
{
    if (d->syncCode.isEmpty()) {
        d->notice->hide();
        return;
    }
    QString text;
    if (d->syncCode == QStringLiteral("gh_missing"))
        text = tr("The GitHub CLI (gh) was not found. Install it to follow PRs.");
    else if (d->syncCode == QStringLiteral("gh_auth"))
        text = tr("gh is not logged in. Run: gh auth login");
    else
        text = d->syncMessage.isEmpty() ? d->syncCode : d->syncMessage;
    d->notice->setText(text);
    d->notice->show();
}

void PrsView::updateHeader()
{
    QString newest;
    QDateTime newestTime;
    const auto consider = [&newest, &newestTime](const PullRequest& pr) {
        const QDateTime time = QDateTime::fromString(pr.syncedAt, Qt::ISODate);
        if (time.isValid() && (!newestTime.isValid() || time > newestTime)) {
            newestTime = time;
            newest = pr.syncedAt;
        }
    };
    for (const PullRequest& pr : std::as_const(d->open))
        consider(pr);
    for (const PullRequest& pr : std::as_const(d->closed))
        consider(pr);

    d->count->setText(tr("%1 open").arg(d->supported ? d->open.size() : 0));
    const QString ago = agoText(newest);
    d->updated->setText(ago.isEmpty() ? QString() : tr("updated %1").arg(ago));
    d->updated->setVisible(!ago.isEmpty());
}

void PrsView::updateAges()
{
    for (QLabel* label : findChildren<QLabel*>(QStringLiteral("prAgo")))
        label->setText(agoText(label->property("time").toString()));
    updateHeader();
}

void PrsView::rebuildLists()
{
    clearLayout(d->listLayout);
    if (d->open.isEmpty()) {
        auto* empty = new QLabel(tr("No open PR in this space. The agent adds one with add_pr when it opens a PR, or use the +."));
        empty->setObjectName(QStringLiteral("prEmpty"));
        empty->setWordWrap(true);
        d->listLayout->addWidget(empty);
    } else {
        for (const PullRequest& pr : std::as_const(d->open))
            d->listLayout->addWidget(makeRow(pr, pr.id == d->selectedId));
    }
    d->listLayout->addStretch(1);
}

void PrsView::rebuildClosed()
{
    clearLayout(d->closedLayout);
    for (const PullRequest& pr : std::as_const(d->closed))
        d->closedLayout->addWidget(makeClosedRow(pr));
    d->closedLayout->addStretch(1);
    d->closedScroll->setVisible(d->closedExpanded && !d->closed.isEmpty());
    const QString arrow = d->closedExpanded ? QStringLiteral(" ▾") : QStringLiteral(" ▸");
    d->closedToggle->setText(tr("Closed (%1)").arg(d->closed.size()) + arrow);
    d->closedToggle->setVisible(d->supported);
}

void PrsView::loadWorktrees()
{
    if (!d->backend || d->workspaceId.isEmpty() || !d->backend->supportsAgentWorktrees())
        return;
    const QString space = d->workspaceId;
    QPointer<PrsView> self(this);
    d->backend->listAgentWorktrees(space, [self, space](bool ok, const QList<protocol::AgentWorktree>& worktrees, const QString&) {
        if (!self || self->d->workspaceId != space || !ok)
            return;
        self->d->worktrees = worktrees;
        if (const PullRequest* pr = findIn(self->d->open, self->d->selectedId))
            self->updateFiles(*pr);
    });
}

void PrsView::updateFiles(const PullRequest& pr)
{
    if (d->filesPrId != pr.id) {
        d->filesPrId = pr.id;
        d->filesCount = -1;
        updateTabTexts();
    }
    QList<PrsFilesView::Candidate> candidates;
    for (const auto& worktree : std::as_const(d->worktrees)) {
        if (worktree.terminalId == pr.terminalId)
            candidates << PrsFilesView::Candidate{worktree.path, agentName(worktree.terminalId)};
    }
    for (const auto& worktree : std::as_const(d->worktrees)) {
        if (worktree.terminalId != pr.terminalId)
            candidates << PrsFilesView::Candidate{worktree.path, agentName(worktree.terminalId)};
    }
    for (const model::Workspace& workspace : std::as_const(d->snapshot.workspaces)) {
        if (workspace.id == d->workspaceId && !workspace.cwd.isEmpty())
            candidates << PrsFilesView::Candidate{workspace.cwd, QString()};
    }
    d->files->setPullRequest(pr, candidates);
}

void PrsView::updateTabTexts()
{
    if (d->filesTab)
        d->filesTab->setText(d->filesCount >= 0 ? tr("Files %1").arg(d->filesCount) : tr("Files"));
    if (d->threadsTab)
        d->threadsTab->setText(d->threadsCount >= 0 ? tr("Comments %1").arg(d->threadsCount) : tr("Comments"));
    if (d->commitsTab)
        d->commitsTab->setText(d->commitsCount >= 0 ? tr("Commits %1").arg(d->commitsCount) : tr("Commits"));
}

void PrsView::refreshCommits()
{
    const PullRequest* pr = findIn(d->open, d->selectedId);
    if (pr)
        d->commits->setSource(*pr, d->files->worktreePath(), d->files->messageText(), d->files->headRef());
}

void PrsView::openThreadFile(const QString& path, int rightLine)
{
    d->detailTab = DetailTab::Files;
    rebuildDetail();
    d->files->openFile(path, rightLine);
}

QWidget* PrsView::makeTabs()
{
    auto* bar = new QWidget;
    bar->setObjectName(QStringLiteral("prTabs"));
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(theme::px(12), theme::px(4), theme::px(12), 0);
    layout->setSpacing(theme::px(4));

    auto* summary = new QPushButton(tr("Summary"));
    auto* files = new QPushButton;
    auto* comments = new QPushButton;
    auto* commits = new QPushButton;
    const std::pair<QPushButton*, DetailTab> tabs[] = {
        {summary, DetailTab::Summary},
        {files, DetailTab::Files},
        {comments, DetailTab::Comments},
        {commits, DetailTab::Commits},
    };
    for (const auto& [tab, which] : tabs) {
        tab->setObjectName(QStringLiteral("prTab"));
        tab->setCheckable(true);
        tab->setCursor(Qt::PointingHandCursor);
        tab->setChecked(d->detailTab == which);
        connect(tab, &QPushButton::clicked, this, [this, which] {
            d->detailTab = which;
            rebuildDetail();
        });
        layout->addWidget(tab);
    }
    d->filesTab = files;
    d->threadsTab = comments;
    d->commitsTab = commits;
    layout->addStretch(1);
    updateTabTexts();
    return bar;
}

void PrsView::rebuildDetail()
{
    QWidget* const pages[] = {d->files, d->threads, d->commits};
    for (QWidget* page : pages) {
        d->detailLayout->removeWidget(page);
        page->hide();
    }
    clearLayout(d->detailLayout);
    const PullRequest* pr = findIn(d->open, d->selectedId);
    if (!pr) {
        auto* empty = new QLabel(tr("Select a PR to see its checks, reviews and comments."));
        empty->setObjectName(QStringLiteral("prEmpty"));
        empty->setWordWrap(true);
        d->detailLayout->addWidget(empty);
        d->detailLayout->addStretch(1);
        return;
    }
    d->detailLayout->addWidget(makeDetailHead(*pr));
    updateFiles(*pr);
    d->threads->setPullRequest(*pr);
    refreshCommits();
    d->detailLayout->addWidget(makeTabs());

    QWidget* page = nullptr;
    switch (d->detailTab) {
    case DetailTab::Files:
        page = d->files;
        break;
    case DetailTab::Comments:
        page = d->threads;
        break;
    case DetailTab::Commits:
        page = d->commits;
        break;
    case DetailTab::Summary:
        break;
    }
    if (page) {
        d->detailLayout->addWidget(page, 1);
        page->show();
        return;
    }
    if (!pr->checkList.isEmpty())
        d->detailLayout->addWidget(makeChecksSection(*pr));
    if (!pr->reviews.isEmpty())
        d->detailLayout->addWidget(makeReviewsSection(*pr));
    if (!pr->comments.isEmpty())
        d->detailLayout->addWidget(makeCommentsSection(*pr));
    d->detailLayout->addStretch(1);
}

QWidget* PrsView::makeRow(const PullRequest& pr, bool selected)
{
    auto* row = new ClickFrame;
    row->setObjectName(QStringLiteral("prRow"));
    row->setProperty("selected", selected ? "true" : "false");
    row->setProperty("prId", pr.id);
    row->setCursor(Qt::PointingHandCursor);

    auto* layout = new QVBoxLayout(row);
    layout->setContentsMargins(theme::px(10), theme::px(9), theme::px(10), theme::px(9));
    layout->setSpacing(theme::px(3));

    auto* top = new QHBoxLayout;
    auto* titleLabel = new QLabel(richTitle(pr));
    titleLabel->setObjectName(QStringLiteral("prTitle"));
    titleLabel->setTextFormat(Qt::RichText);
    titleLabel->setWordWrap(true);
    top->addWidget(titleLabel, 1);
    top->addWidget(makeAgo(pr.updatedAt), 0, Qt::AlignTop);
    layout->addLayout(top);

    const QString who = pr.terminalId.isEmpty() ? tr("added by you") : agentName(pr.terminalId);
    auto* meta = new QLabel(who + QStringLiteral(" · ") + pr.headRef + QStringLiteral(" → ") + pr.baseRef);
    meta->setObjectName(QStringLiteral("prMeta"));
    meta->setWordWrap(true);
    layout->addWidget(meta);

    layout->addLayout(makeTagsRow(pr));

    for (QWidget* child : row->findChildren<QWidget*>())
        child->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->onClick = [this, id = pr.id] { selectPullRequest(id); };
    return row;
}

QWidget* PrsView::makeClosedRow(const PullRequest& pr)
{
    auto* row = new QFrame;
    row->setObjectName(QStringLiteral("prClosedRow"));
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(theme::px(8), theme::px(6), theme::px(8), theme::px(6));
    layout->setSpacing(theme::px(8));

    auto* col = new QVBoxLayout;
    col->setSpacing(theme::px(2));
    auto* titleLabel = new QLabel(richTitle(pr));
    titleLabel->setObjectName(QStringLiteral("prTitle"));
    titleLabel->setTextFormat(Qt::RichText);
    titleLabel->setWordWrap(true);
    col->addWidget(titleLabel);
    auto* stateRow = new QHBoxLayout;
    const bool merged = pr.state == QStringLiteral("merged");
    stateRow->addWidget(makeTag(merged ? tr("merged") : tr("closed"), merged ? Tone::Ok : Tone::Idle));
    stateRow->addStretch(1);
    col->addLayout(stateRow);
    layout->addLayout(col, 1);

    auto* reopenButton = new QPushButton(tr("Reopen tracking"));
    reopenButton->setObjectName(QStringLiteral("prButton"));
    connect(reopenButton, &QPushButton::clicked, this, [this, id = pr.id] { reopen(id); });
    layout->addWidget(reopenButton, 0, Qt::AlignTop);
    return row;
}

QLayout* PrsView::makeTagsRow(const PullRequest& pr)
{
    auto* tags = new QHBoxLayout;
    tags->setContentsMargins(0, theme::px(3), 0, 0);
    tags->setSpacing(theme::px(6));
    const auto add = [tags](const QString& text, Tone tone) { tags->addWidget(makeTag(text, tone)); };

    if (pr.checks == QStringLiteral("failing")) {
        QStringList names;
        for (const PullRequestCheck& check : pr.checkList) {
            if (checkKind(check.state) == CheckKind::Failed)
                names << check.name;
        }
        add(names.isEmpty() ? tr("CI failed") : tr("CI failed: %1").arg(names.join(QStringLiteral(", "))), Tone::Bad);
    } else if (pr.checks == QStringLiteral("pending")) {
        int finished = 0;
        for (const PullRequestCheck& check : pr.checkList) {
            if (checkKind(check.state) != CheckKind::Running)
                ++finished;
        }
        add(tr("CI running (%1/%2)").arg(finished).arg(pr.checkList.size()), Tone::Run);
    } else if (pr.checks == QStringLiteral("passing")) {
        add(tr("CI green"), Tone::Ok);
    }

    if (pr.review == QStringLiteral("approved"))
        add(tr("approved"), Tone::Ok);
    else if (pr.review == QStringLiteral("changes_requested"))
        add(tr("changes requested"), Tone::Warn);
    else if (pr.review == QStringLiteral("pending"))
        add(tr("review pending"), Tone::Idle);

    if (pr.mergeable == QStringLiteral("conflict"))
        add(tr("conflict with %1").arg(pr.baseRef), Tone::Bad);
    else if (pr.checks == QStringLiteral("passing") && pr.review == QStringLiteral("approved")
             && pr.mergeable == QStringLiteral("yes"))
        add(tr("ready to merge"), Tone::Ok);

    if (pr.newComments > 0)
        add(tr("%n new comment(s)", nullptr, pr.newComments), Tone::Accent);
    if (pr.draft)
        add(tr("draft"), Tone::Idle);

    tags->addStretch(1);
    return tags;
}

QWidget* PrsView::makeDetailHead(const PullRequest& pr)
{
    auto* head = new QFrame;
    head->setObjectName(QStringLiteral("prDetailHead"));
    auto* layout = new QVBoxLayout(head);
    layout->setContentsMargins(theme::px(18), theme::px(14), theme::px(18), theme::px(12));
    layout->setSpacing(theme::px(4));

    auto* titleLabel = new QLabel(richTitle(pr));
    titleLabel->setObjectName(QStringLiteral("prDetailTitle"));
    titleLabel->setTextFormat(Qt::RichText);
    titleLabel->setWordWrap(true);
    layout->addWidget(titleLabel);

    QStringList parts{pr.repo, pr.headRef + QStringLiteral(" → ") + pr.baseRef};
    parts << (pr.terminalId.isEmpty() ? tr("added by you") : tr("opened by %1").arg(agentName(pr.terminalId)));
    if (pr.mergeable == QStringLiteral("conflict"))
        parts << tr("with conflict");
    else if (pr.mergeable == QStringLiteral("yes"))
        parts << tr("no conflict");
    auto* meta = new QLabel(parts.join(QStringLiteral(" · ")));
    meta->setObjectName(QStringLiteral("prMeta"));
    meta->setWordWrap(true);
    layout->addWidget(meta);

    auto* actions = new QHBoxLayout;
    actions->setContentsMargins(0, theme::px(8), 0, 0);
    actions->setSpacing(theme::px(8));

    auto* send = new QPushButton(tr("Send to agent…"));
    send->setObjectName(QStringLiteral("prPrimary"));
    send->setEnabled(!pr.terminalId.isEmpty());
    if (pr.terminalId.isEmpty())
        send->setToolTip(tr("Added by you, so there is no agent to send it to."));
    connect(send, &QPushButton::clicked, this, [this, pr] { emit sendToAgentRequested(pr); });
    actions->addWidget(send);

    auto* openButton = new QPushButton(tr("Open on GitHub"));
    openButton->setObjectName(QStringLiteral("prButton"));
    connect(openButton, &QPushButton::clicked, this, [url = pr.url] { QDesktopServices::openUrl(QUrl(url)); });
    actions->addWidget(openButton);

    auto* seen = new QPushButton(tr("Mark as seen"));
    seen->setObjectName(QStringLiteral("prButton"));
    connect(seen, &QPushButton::clicked, this, [this, id = pr.id] { markSeen(id); });
    actions->addWidget(seen);

    actions->addStretch(1);
    auto* remove = new QPushButton(tr("Remove from list"));
    remove->setObjectName(QStringLiteral("prDanger"));
    connect(remove, &QPushButton::clicked, this, [this, id = pr.id] { stopTracking(id); });
    actions->addWidget(remove);

    layout->addLayout(actions);
    return head;
}

QWidget* PrsView::makeChecksSection(const PullRequest& pr)
{
    int failed = 0;
    int passed = 0;
    for (const PullRequestCheck& check : pr.checkList) {
        const CheckKind kind = checkKind(check.state);
        failed += kind == CheckKind::Failed;
        passed += kind == CheckKind::Passed;
    }

    QVBoxLayout* layout = nullptr;
    QFrame* section = newSection(tr("Checks · %1 failed, %2 passed").arg(failed).arg(passed), layout);
    for (const PullRequestCheck& check : pr.checkList) {
        const CheckKind kind = checkKind(check.state);
        const QColor color = kind == CheckKind::Failed ? kBad : kind == CheckKind::Passed ? kOk : kRun;
        const QString glyph = kind == CheckKind::Failed ? QStringLiteral("✕")
                              : kind == CheckKind::Passed ? QStringLiteral("✓")
                                                          : QStringLiteral("●");

        auto* line = new QHBoxLayout;
        line->setSpacing(theme::px(9));
        auto* mark = new QLabel(glyph);
        mark->setFixedSize(theme::px(16), theme::px(16));
        mark->setAlignment(Qt::AlignCenter);
        mark->setStyleSheet(QStringLiteral("QLabel { background: %1; color: %2; border-radius: %3px; font-size: %4px; font-weight: bold; }")
                                .arg(color.name(), kind == CheckKind::Running ? QStringLiteral("#FFFFFF") : QStringLiteral("#1E1F22"))
                                .arg(theme::px(8))
                                .arg(theme::px(10)));
        line->addWidget(mark);

        auto* name = new QLabel(check.name);
        line->addWidget(name, 1);
        if (!check.url.isEmpty()) {
            auto* link = new QPushButton(tr("view log"));
            link->setObjectName(QStringLiteral("prLink"));
            link->setCursor(Qt::PointingHandCursor);
            connect(link, &QPushButton::clicked, this, [url = check.url] { QDesktopServices::openUrl(QUrl(url)); });
            line->addWidget(link);
        }
        layout->addLayout(line);

        const QString log = check.detail.trimmed();
        if (!log.isEmpty()) {
            auto* text = new QLabel(log);
            text->setObjectName(QStringLiteral("prLog"));
            text->setFont(monoFont());
            text->setTextFormat(Qt::PlainText);
            text->setWordWrap(true);
            auto* indent = new QHBoxLayout;
            indent->setContentsMargins(theme::px(25), 0, 0, 0);
            indent->addWidget(text);
            layout->addLayout(indent);
        }
    }
    return section;
}

QWidget* PrsView::makeReviewsSection(const PullRequest& pr)
{
    QVBoxLayout* layout = nullptr;
    QFrame* section = newSection(tr("Review"), layout);
    for (const PullRequestReview& review : pr.reviews) {
        Tone tone = Tone::Idle;
        QString text = review.state;
        if (review.state == QStringLiteral("approved")) {
            tone = Tone::Ok;
            text = tr("approved");
        } else if (review.state == QStringLiteral("changes_requested")) {
            tone = Tone::Warn;
            text = tr("changes requested");
        } else if (review.state == QStringLiteral("commented")) {
            text = tr("commented");
        } else if (review.state == QStringLiteral("pending")) {
            text = tr("pending");
        }

        auto* line = new QHBoxLayout;
        line->setSpacing(theme::px(9));
        line->addWidget(makeTag(text, tone));
        auto* author = new QLabel(review.author);
        author->setObjectName(QStringLiteral("prStrong"));
        line->addWidget(author);
        line->addWidget(makeAgo(review.submittedAt));
        line->addStretch(1);
        layout->addLayout(line);
    }
    return section;
}

QWidget* PrsView::makeCommentsSection(const PullRequest& pr)
{
    QVBoxLayout* layout = nullptr;
    QFrame* section = newSection(tr("Comments · %1 new").arg(pr.comments.size()), layout);
    for (const PullRequestComment& comment : pr.comments)
        layout->addWidget(makeCommentCard(comment));
    return section;
}

QWidget* PrsView::makeCommentCard(const protocol::PullRequestComment& comment)
{
    auto* card = new QFrame;
    card->setObjectName(QStringLiteral("prComment"));
    auto* column = new QVBoxLayout(card);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* fileBar = new QFrame;
    fileBar->setObjectName(QStringLiteral("prCommentFile"));
    auto* fileRow = new QHBoxLayout(fileBar);
    fileRow->setContentsMargins(theme::px(10), theme::px(6), theme::px(10), theme::px(6));
    auto* file = new QLabel(comment.path + QLatin1Char(':') + QString::number(comment.line));
    file->setObjectName(QStringLiteral("prFile"));
    file->setFont(monoFont());
    fileRow->addWidget(file);
    fileRow->addStretch(1);
    fileRow->addWidget(makeTag(tr("new"), Tone::Accent));
    column->addWidget(fileBar);

    const QStringList lines = comment.diffHunk.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (!lines.isEmpty()) {
        auto* code = new QWidget;
        code->setObjectName(QStringLiteral("prCode"));
        auto* codeColumn = new QVBoxLayout(code);
        codeColumn->setContentsMargins(0, 0, 0, 0);
        codeColumn->setSpacing(0);
        for (qsizetype i = std::max<qsizetype>(0, lines.size() - kDiffLines); i < lines.size(); ++i) {
            const QString& text = lines.at(i);
            auto* label = new QLabel(text);
            label->setFont(monoFont());
            label->setTextFormat(Qt::PlainText);
            const QString background = text.startsWith(QLatin1Char('+')) ? QStringLiteral("#294436") : QStringLiteral("transparent");
            label->setStyleSheet(QStringLiteral("QLabel { color: #BCBEC4; padding: 1px 10px; background: %1; }").arg(background));
            codeColumn->addWidget(label);
        }
        column->addWidget(code);
    }

    auto* body = new QWidget;
    auto* bodyColumn = new QVBoxLayout(body);
    bodyColumn->setContentsMargins(theme::px(10), theme::px(8), theme::px(10), theme::px(8));
    bodyColumn->setSpacing(theme::px(4));
    auto* head = new QHBoxLayout;
    auto* author = new QLabel(comment.author);
    author->setObjectName(QStringLiteral("prStrong"));
    head->addWidget(author);
    head->addWidget(makeAgo(comment.createdAt));
    head->addStretch(1);
    bodyColumn->addLayout(head);
    auto* text = new QLabel;
    text->setObjectName(QStringLiteral("prCommentBody"));
    setMarkdownText(text, comment.body);
    bodyColumn->addWidget(text);
    column->addWidget(body);
    return card;
}

QLabel* PrsView::makeAgo(const QString& isoTime)
{
    auto* label = new QLabel(agoText(isoTime));
    label->setObjectName(QStringLiteral("prAgo"));
    label->setProperty("time", isoTime);
    return label;
}

void PrsView::selectPullRequest(const QString& prId)
{
    if (!findIn(d->open, prId))
        return;
    if (prId != d->selectedId)
        d->detailTab = DetailTab::Summary;
    d->selectedId = prId;
    rebuildLists();
    rebuildDetail();
}

void PrsView::setReviewSession(review::ReviewSession* session)
{
    d->files->setReviewSession(session);
}

void PrsView::addByUrl(const QString& url)
{
    const QString trimmed = url.trimmed();
    if (!d->backend || trimmed.isEmpty() || d->workspaceId.isEmpty())
        return;
    const QString space = d->workspaceId;
    QPointer<PrsView> self(this);
    d->backend->addPullRequest(space, trimmed, [self, space](bool ok, const PullRequest& pr, const QString& error) {
        if (!self || self->d->workspaceId != space)
            return;
        if (!ok) {
            emit self->statusMessage(self->errorText(error));
            return;
        }
        self->applyChange(pr);
        self->selectPullRequest(pr.id);
    });
}

void PrsView::askAddPullRequest()
{
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Add PR"));
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(tr("PR URL or owner/repo#number")));
    auto* input = new QLineEdit;
    layout->addWidget(input);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QPointer<PrsView> self(this);
    connect(dialog, &QDialog::accepted, dialog, [self, input] {
        if (self)
            self->addByUrl(input->text());
    });
    dialog->open();
    input->setFocus();
}

void PrsView::findAgentPullRequests()
{
    if (!d->backend || d->workspaceId.isEmpty() || !d->backend->supportsPullRequests())
        return;
    const QString space = d->workspaceId;
    d->find->setEnabled(false);
    QPointer<PrsView> self(this);
    d->backend->discoverPullRequests(space, [self, space](bool ok, const QList<protocol::PullRequestCandidate>& candidates,
                                                          const QString& error) {
        if (!self)
            return;
        self->d->find->setEnabled(true);
        if (self->d->workspaceId != space)
            return;
        if (!ok) {
            self->d->syncCode = QStringLiteral("discover_failed");
            self->d->syncMessage = self->errorText(error);
            self->updateNotice();
            return;
        }
        if (candidates.isEmpty()) {
            emit self->statusMessage(tr("No new PRs in the agents' worktrees"));
            return;
        }
        self->askCandidates(candidates);
    });
}

void PrsView::askCandidates(const QList<protocol::PullRequestCandidate>& candidates)
{
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("PRs in the agents' worktrees"));
    auto* layout = new QVBoxLayout(dialog);
    QList<QCheckBox*> boxes;
    for (const protocol::PullRequestCandidate& candidate : candidates) {
        auto* box = new QCheckBox(QStringLiteral("%1#%2 %3").arg(candidate.repo).arg(candidate.number).arg(candidate.title));
        box->setChecked(true);
        boxes.append(box);
        layout->addWidget(box);
        auto* detail = new QLabel(QStringLiteral("%1 · %2").arg(candidate.agentName, candidate.headRef));
        detail->setObjectName(QStringLiteral("prsMuted"));
        detail->setContentsMargins(theme::px(22), 0, 0, theme::px(6));
        layout->addWidget(detail);
    }
    auto* footer = dialogFooter(dialog, QString());
    layout->addWidget(footer);
    auto* confirm = footer->findChild<QPushButton*>(QStringLiteral("primary"));
    const auto updateConfirm = [boxes, confirm] {
        int checked = 0;
        for (const QCheckBox* box : boxes)
            checked += box->isChecked() ? 1 : 0;
        confirm->setText(tr("Add (%1)").arg(checked));
        confirm->setEnabled(checked > 0);
    };
    for (QCheckBox* box : boxes)
        connect(box, &QCheckBox::toggled, dialog, [updateConfirm] { updateConfirm(); });
    updateConfirm();

    const QString space = d->workspaceId;
    QPointer<PrsView> self(this);
    connect(dialog, &QDialog::accepted, dialog, [self, space, candidates, boxes] {
        if (!self || !self->d->backend || self->d->workspaceId != space)
            return;
        for (int i = 0; i < boxes.size(); ++i) {
            if (!boxes.at(i)->isChecked())
                continue;
            self->d->backend->addPullRequest(
                space, candidates.at(i).url,
                [self, space](bool ok, const PullRequest& pr, const QString& error) {
                    if (!self || self->d->workspaceId != space)
                        return;
                    if (!ok) {
                        emit self->statusMessage(self->errorText(error));
                        return;
                    }
                    self->applyChange(pr);
                },
                candidates.at(i).terminalId);
        }
    });
    applyDialogFrame(dialog, DialogSizing::Content);
    dialog->open();
}

void PrsView::markSeen(const QString& prId)
{
    if (!d->backend)
        return;
    QPointer<PrsView> self(this);
    d->backend->markPullRequestSeen(prId, [self](bool ok, const PullRequest& pr, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(self->errorText(error));
            return;
        }
        self->applyChange(pr);
    });
}

void PrsView::stopTracking(const QString& prId)
{
    if (!d->backend)
        return;
    QPointer<PrsView> self(this);
    d->backend->removePullRequest(prId, [self, prId](bool ok, const QString&, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(self->errorText(error));
            return;
        }
        self->eraseFromLists(prId);
    });
}

void PrsView::reopen(const QString& prId)
{
    if (!d->backend)
        return;
    QPointer<PrsView> self(this);
    d->backend->reopenPullRequest(prId, [self](bool ok, const PullRequest& pr, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(self->errorText(error));
            return;
        }
        self->applyChange(pr);
    });
}

QString PrsView::agentName(const QString& terminalId) const
{
    if (terminalId.isEmpty())
        return {};
    const model::Agent* agent = d->snapshot.findAgent(terminalId);
    if (!agent)
        return terminalId;
    return agent->title.isEmpty() ? agent->paneId : agent->title;
}

QString PrsView::agoText(const QString& isoTime) const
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

QString PrsView::errorText(const QString& error) const
{
    if (error == QStringLiteral("already_tracked"))
        return tr("This PR is already in this space's list.");
    if (error == QStringLiteral("invalid_pr_ref"))
        return tr("Could not read this PR. Use its URL or owner/repo#number.");
    return error;
}

}
