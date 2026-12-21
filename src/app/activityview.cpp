#include "activityview.h"

#include "agentinstructions.h"
#include "app/markdown.h"
#include "backend/agentbackend.h"
#include "island.h"
#include "theme/theme.h"

#include <QButtonGroup>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QStyle>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>

namespace belka::app {

namespace {

constexpr int kLeftWidth = 260;
constexpr int kUndoMs = 10000;
constexpr int kToastMs = 6000;
constexpr int kDotSize = 8;
constexpr int kCircleSize = 14;
constexpr const char* kUserAuthor = "user";
QString needsServerText()
{
    return QCoreApplication::translate("belka::app::ActivityView", "Activity needs the Belka server.");
}

QString emptyText()
{
    return QCoreApplication::translate("belka::app::ActivityView", "No activity in progress.");
}

QString blockedText()
{
    return QCoreApplication::translate("belka::app::ActivityView", "Waiting for your answer in the terminal.");
}

QString noCurrentText()
{
    return QCoreApplication::translate("belka::app::ActivityView", "no activity");
}

class InteractiveFrame : public QFrame {
public:
    using QFrame::QFrame;

    std::function<void()> onClick;
    std::function<void(bool)> onHover;

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton)
            event->accept();
        else
            QFrame::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (onClick && event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
            onClick();
        else
            QFrame::mouseReleaseEvent(event);
    }

    void enterEvent(QEnterEvent* event) override
    {
        if (onHover)
            onHover(true);
        QFrame::enterEvent(event);
    }

    void leaveEvent(QEvent* event) override
    {
        if (onHover)
            onHover(false);
        QFrame::leaveEvent(event);
    }
};

struct CardView {
    QFrame* frame = nullptr;
    QLabel* dot = nullptr;
    QLabel* name = nullptr;
    QLabel* state = nullptr;
    QLabel* meta = nullptr;
    QLabel* blocked = nullptr;
    QPushButton* terminal = nullptr;
    QPushButton* review = nullptr;
    QVBoxLayout* rows = nullptr;
    QLabel* empty = nullptr;
    QFrame* prompt = nullptr;
    QLabel* promptHint = nullptr;
    QPushButton* sendPrompt = nullptr;
    QPushButton* copyPrompt = nullptr;
    QLineEdit* add = nullptr;
};

QString activityStyleSheet()
{
    return QStringLiteral(R"(
        #activityView QLabel { color: #C8CCD4; background: transparent; }
        QFrame#activityIslandHead { background: transparent; border-bottom: 1px solid #393B40; }
        QLabel#activityHeadTitle { color: #DFE1E5; font-weight: bold; font-size: 13px; }
        QLabel#activityMuted { color: #7F8691; font-size: 12px; }
        QLabel#activityName { color: #DFE1E5; font-weight: bold; }
        QLabel#activityEmpty { color: #7F8691; font-style: italic; font-size: 12px; padding: 4px 14px 12px 14px; }
        QLabel#activityPromptText { color: #7F8691; font-size: 12px; }
        QLabel#activityPromptHint { color: #E5A23B; font-size: 12px; }
        QPushButton#activityPromptSend { background: %1; color: %2; border: none; border-radius: 4px; padding: 4px 10px; font-weight: bold; }
        QPushButton#activityPromptSend:disabled { background: #343B47; color: #7F8691; }
        QPushButton#activityPromptCopy { background: #343B47; color: #C8CCD4; border: none; border-radius: 4px; padding: 4px 10px; }
        QPushButton#activityPromptCopy:hover { background: #4A5466; }
        QLabel#activityBlocked { color: #E5A23B; font-size: 12px; padding: 8px 14px; border-bottom: 1px solid #393B40; }
        QLabel#activityState { font-size: 11.5px; border-radius: 9px; padding: 1px 8px; }
        QLabel#activityState[tone="working"] { background: rgba(53, 116, 240, 46); color: #8DB7F0; }
        QLabel#activityState[tone="blocked"] { background: rgba(229, 162, 59, 46); color: #E5A23B; }
        QLabel#activityState[tone="done"] { background: rgba(115, 189, 121, 46); color: #73BD79; }
        QLabel#activityState[tone="idle"] { background: rgba(138, 145, 156, 46); color: #A3A7AF; }
        QFrame#activityCard { background: #2B2D30; border: 1px solid #393B40; border-radius: 6px; }
        QFrame#activityCard[highlighted="true"] { border: 1px solid %1; }
        QFrame#activityCardHead { background: transparent; border-bottom: 1px solid #393B40; }
        QFrame#activityItem { border-radius: 4px; }
        QFrame#activityItem[hovered="true"] { background: rgba(255, 255, 255, 10); }
        QLabel#activityItemText { color: #B0B5BE; }
        QLabel#activityItemText[current="true"] { color: #FFFFFF; }
        QLabel#activityBy { color: #7F8691; font-size: 11px; border: 1px solid #393B40; border-radius: 8px; padding: 0 6px; }
        QToolButton#activityCircle { border: 1px solid #7F8691; border-radius: 7px; background: transparent; }
        QToolButton#activityCircle[current="true"] { border: 2px solid %1; background: %1; }
        QToolButton#activityCircle:hover { border-color: #C8CCD4; }
        QToolButton#activityDelete { border: none; background: transparent; color: #7F8691; padding: 0 4px; font-size: 14px; }
        QToolButton#activityDelete:hover { color: #C8CCD4; }
        QPushButton#activityTerminal { background: #343B47; color: #C8CCD4; border: none; border-radius: 4px; padding: 4px 10px; }
        QPushButton#activityTerminal:hover { background: #4A5466; }
        QPushButton#activityReview { background: %1; color: %2; border: none; border-radius: 4px; padding: 4px 10px; font-weight: bold; }
        QPushButton#activityReview:disabled { background: #343B47; color: #7F8691; }
        QLineEdit#activityAdd { background: #1E1F22; color: #C8CCD4; border: 1px solid #393B40; border-radius: 4px; padding: 4px 8px; }
        QLineEdit#activityAdd:focus { border-color: %1; }
        QToolButton[chip="true"] { border: 1px solid #393B40; border-radius: 10px; padding: 2px 9px; color: #7F8691;
                                   background: transparent; font-size: 12px; }
        QToolButton[chip="true"]:hover { color: #C8CCD4; }
        QToolButton[chip="true"]:checked { border-color: %1; color: #C8CCD4; }
        QFrame#activityAgentRow { border-radius: 6px; }
        QFrame#activityAgentRow:hover { background: #343B47; }
        QFrame#activityToast { background: #3A3E46; border-radius: 6px; }
        QFrame#activityToast QLabel { color: #C8CCD4; background: transparent; }
        QLabel#activityToastDot { background: #73BD79; border-radius: 4px; }
        QPushButton#activityUndo { color: %1; font-weight: bold; background: transparent; border: none; padding: 0 2px; }
        QScrollArea#activityScroll, QScrollArea#activityScroll > QWidget#qt_scrollarea_viewport,
        #activityCards { background: transparent; border: none; }
        QLabel#activityUnsupported { color: #7F8691; padding: 24px; }
    )")
        .arg(theme::accent().name())
        .arg(theme::accentText().name());
}

QColor statusColor(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working: return theme::statusWorking;
    case model::AgentStatus::Blocked: return theme::statusBlocked;
    case model::AgentStatus::Done: return theme::statusDone;
    case model::AgentStatus::Idle:
    case model::AgentStatus::Unknown: return theme::statusIdle;
    }
    return theme::statusIdle;
}

QString toneOf(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working: return QStringLiteral("working");
    case model::AgentStatus::Blocked: return QStringLiteral("blocked");
    case model::AgentStatus::Done: return QStringLiteral("done");
    case model::AgentStatus::Idle:
    case model::AgentStatus::Unknown: return QStringLiteral("idle");
    }
    return QStringLiteral("idle");
}

QString stateText(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working: return QCoreApplication::translate("belka::app::ActivityView", "working");
    case model::AgentStatus::Blocked: return QCoreApplication::translate("belka::app::ActivityView", "blocked");
    case model::AgentStatus::Done: return QCoreApplication::translate("belka::app::ActivityView", "done");
    case model::AgentStatus::Idle:
    case model::AgentStatus::Unknown: return QCoreApplication::translate("belka::app::ActivityView", "idle");
    }
    return QCoreApplication::translate("belka::app::ActivityView", "idle");
}

QString dotStyle(const QColor& color)
{
    return QStringLiteral("background: %1; border-radius: %2px;").arg(color.name()).arg(kDotSize / 2);
}

void repolish(QWidget* widget)
{
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

void setActivityText(QLabel* label, const QString& text)
{
    const auto doc = markdown::toDocument(text, label->font(), -1);
    QTextBlockFormat noTopMargin;
    noTopMargin.setTopMargin(0);
    QTextCursor(doc->firstBlock()).mergeBlockFormat(noTopMargin);
    QTextBlockFormat noBottomMargin;
    noBottomMargin.setBottomMargin(0);
    QTextCursor(doc->lastBlock()).mergeBlockFormat(noBottomMargin);

    const QString html = doc->toHtml();
    label->setTextFormat(Qt::RichText);
    label->setOpenExternalLinks(true);
    label->setTextInteractionFlags(html.contains(QLatin1String("<a "))
                                       ? Qt::TextBrowserInteraction
                                       : Qt::NoTextInteraction);
    label->setText(html);
}

void setTone(QLabel* label, const QString& tone)
{
    label->setProperty("tone", tone);
    repolish(label);
}

void clearLayout(QLayout* layout)
{
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget())
            widget->deleteLater();
        delete item;
    }
}

void takeAll(QLayout* layout)
{
    while (QLayoutItem* item = layout->takeAt(0))
        delete item;
}

QToolButton* makeChip(const QString& text, const QString& objectName, QWidget* parent)
{
    auto* chip = new QToolButton(parent);
    chip->setText(text);
    chip->setObjectName(objectName);
    chip->setProperty("chip", true);
    chip->setCheckable(true);
    return chip;
}

QString activityCountText(int count)
{
    if (count == 0)
        return QCoreApplication::translate("belka::app::ActivityView", "0 activities");
    return QCoreApplication::translate("belka::app::ActivityView", "%n activity(ies)", nullptr, count);
}

QString agentCountText(int count)
{
    if (count == 0)
        return QCoreApplication::translate("belka::app::ActivityView", "0 agents");
    return QCoreApplication::translate("belka::app::ActivityView", "%n agent(s)", nullptr, count);
}

QString agentName(const model::Agent& agent)
{
    if (!agent.title.isEmpty())
        return agent.title;
    return agent.agent.isEmpty() ? agent.paneId : agent.agent;
}

QString agentLabel(const model::Snapshot& snapshot, const QString& paneId)
{
    const model::Agent* agent = snapshot.findAgent(paneId);
    return agent ? agentName(*agent) : paneId;
}

QString shortPath(const QString& path)
{
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    const int from = std::max(0, static_cast<int>(parts.size()) - 2);
    return parts.mid(from).join(QLatin1Char('/'));
}

QString changedText(int files)
{
    if (files <= 0)
        return QCoreApplication::translate("belka::app::ActivityView", "no changes");
    return QCoreApplication::translate("belka::app::ActivityView", "%n file(s) changed", nullptr, files);
}

QDateTime createdAt(const protocol::Activity& activity)
{
    return QDateTime::fromString(activity.createdAt, Qt::ISODate);
}

bool olderFirst(const protocol::Activity& a, const protocol::Activity& b)
{
    const QDateTime when = createdAt(a);
    const QDateTime other = createdAt(b);
    if (when != other)
        return when < other;
    return a.id < b.id;
}

QDateTime oldestOf(const QList<protocol::Activity>& items)
{
    QDateTime oldest;
    for (const protocol::Activity& item : items) {
        const QDateTime when = createdAt(item);
        if (when.isValid() && (!oldest.isValid() || when < oldest))
            oldest = when;
    }
    return oldest;
}

bool agentBefore(const QDateTime& a, const QDateTime& b)
{
    if (!a.isValid() || !b.isValid())
        return a.isValid() && !b.isValid();
    return a < b;
}

QString relativeText(const QDateTime& when)
{
    if (!when.isValid())
        return {};
    const qint64 seconds = when.secsTo(QDateTime::currentDateTime());
    if (seconds < 60)
        return QCoreApplication::translate("belka::app::ActivityView", "now");
    if (seconds < 3600)
        return QCoreApplication::translate("belka::app::ActivityView", "%1 min ago").arg(seconds / 60);
    if (seconds < 86400)
        return QCoreApplication::translate("belka::app::ActivityView", "%1 h ago").arg(seconds / 3600);
    return QCoreApplication::translate("belka::app::ActivityView", "%1 d ago").arg(seconds / 86400);
}

QString currentText(const QList<protocol::Activity>& items)
{
    for (const protocol::Activity& item : items) {
        if (item.current)
            return item.text;
    }
    return noCurrentText();
}

QSet<QString> paneSet(const model::Snapshot& snapshot, const QString& workspaceId)
{
    QSet<QString> panes;
    for (const model::Agent& agent : snapshot.agentsIn(workspaceId))
        panes.insert(agent.paneId);
    return panes;
}

void fillCard(CardView& card, const model::Agent& agent, const QList<protocol::Activity>& items,
              const WorktreeState* worktree)
{
    card.dot->setStyleSheet(dotStyle(statusColor(agent.status)));
    card.name->setText(agentName(agent));
    card.state->setText(stateText(agent.status));
    setTone(card.state, toneOf(agent.status));

    QStringList meta;
    int changed = 0;
    if (worktree) {
        if (!worktree->path.isEmpty())
            meta << shortPath(worktree->path);
        if (!worktree->branch.isEmpty())
            meta << worktree->branch;
        changed = worktree->changedFiles;
        meta << changedText(changed);
    }
    card.meta->setText(meta.join(QStringLiteral(" · ")));
    card.meta->setVisible(!meta.isEmpty());

    card.review->setText(changed > 0 ? QCoreApplication::translate("belka::app::ActivityView", "Review (%1)").arg(changed) : QCoreApplication::translate("belka::app::ActivityView", "Review"));
    card.review->setEnabled(changed > 0);
    card.blocked->setVisible(agent.status == model::AgentStatus::Blocked);

    clearLayout(card.rows);
    card.empty->setVisible(items.isEmpty());

    const bool blocked = agent.status == model::AgentStatus::Blocked;
    card.prompt->setVisible(items.isEmpty());
    card.sendPrompt->setEnabled(!blocked);
    card.promptHint->setVisible(blocked);
}

void setHighlighted(QFrame* frame, bool on)
{
    frame->setProperty("highlighted", on);
    frame->style()->unpolish(frame);
    frame->style()->polish(frame);
}

constexpr int kHighlightMs = 1500;

}

struct ActivityView::Private {
    backend::AgentBackend* backend = nullptr;
    model::Snapshot snapshot;
    QString workspaceId;
    QList<protocol::Activity> activities;
    QHash<QString, WorktreeState> worktrees;
    bool supported = true;
    bool active = false;
    bool attention = false;
    bool onlyWithActivity = false;
    QString undoToken;
    QString pendingToast;
    int pendingToastCount = 0;

    QLabel* unsupported = nullptr;
    QWidget* content = nullptr;
    QLabel* leftSub = nullptr;
    QVBoxLayout* agentLayout = nullptr;
    QToolButton* filterAll = nullptr;
    QToolButton* filterActive = nullptr;
    QLabel* spaceTitle = nullptr;
    QLabel* spaceSub = nullptr;
    QScrollArea* cardsScroll = nullptr;
    QVBoxLayout* cardsLayout = nullptr;
    QHash<QString, CardView> cards;
    QFrame* toastCapsule = nullptr;
    QLabel* toastLabel = nullptr;
    QPushButton* undoButton = nullptr;
    QTimer* toastTimer = nullptr;
    QTimer* highlightTimer = nullptr;
    QPointer<QFrame> highlighted;
};

ActivityView::ActivityView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    buildUi();

    d->toastTimer = new QTimer(this);
    d->toastTimer->setSingleShot(true);
    connect(d->toastTimer, &QTimer::timeout, this, [this] { hideToast(); });

    d->highlightTimer = new QTimer(this);
    d->highlightTimer->setSingleShot(true);
    d->highlightTimer->setInterval(kHighlightMs);
    connect(d->highlightTimer, &QTimer::timeout, this, [this] {
        if (d->highlighted)
            setHighlighted(d->highlighted, false);
        d->highlighted.clear();
    });
}

ActivityView::~ActivityView() = default;

void ActivityView::buildUi()
{
    setObjectName(QStringLiteral("activityView"));
    setStyleSheet(activityStyleSheet());
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this,
            [this] { setStyleSheet(activityStyleSheet()); });

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    d->unsupported = new QLabel(needsServerText());
    d->unsupported->setObjectName(QStringLiteral("activityUnsupported"));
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

    auto* leftHead = new QFrame;
    leftHead->setObjectName(QStringLiteral("activityIslandHead"));
    auto* leftHeadLayout = new QHBoxLayout(leftHead);
    leftHeadLayout->setContentsMargins(14, 10, 14, 10);
    auto* leftTitle = new QLabel(tr("Activity"));
    leftTitle->setObjectName(QStringLiteral("activityHeadTitle"));
    d->leftSub = new QLabel;
    d->leftSub->setObjectName(QStringLiteral("activityMuted"));
    leftHeadLayout->addWidget(leftTitle);
    leftHeadLayout->addStretch(1);
    leftHeadLayout->addWidget(d->leftSub);
    leftLayout->addWidget(leftHead);

    auto* list = new QWidget;
    d->agentLayout = new QVBoxLayout(list);
    d->agentLayout->setContentsMargins(6, 6, 6, 6);
    d->agentLayout->setSpacing(2);
    leftLayout->addWidget(list, 1);

    auto* filterRow = new QHBoxLayout;
    filterRow->setContentsMargins(14, 8, 14, 10);
    filterRow->setSpacing(6);
    d->filterAll = makeChip(tr("All"), QStringLiteral("activityFilterAll"), left);
    d->filterActive = makeChip(tr("With activity"), QStringLiteral("activityFilterActive"), left);
    auto* group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(d->filterAll);
    group->addButton(d->filterActive);
    d->filterAll->setChecked(true);
    filterRow->addWidget(d->filterAll);
    filterRow->addWidget(d->filterActive);
    filterRow->addStretch(1);
    leftLayout->addLayout(filterRow);
    connect(d->filterActive, &QToolButton::toggled, this, [this](bool checked) {
        d->onlyWithActivity = checked;
        rebuild();
    });

    auto* leftIsland = new Island(left);
    leftIsland->setFixedWidth(kLeftWidth);
    row->addWidget(leftIsland);

    auto* right = new QWidget;
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);

    auto* rightHead = new QFrame;
    rightHead->setObjectName(QStringLiteral("activityIslandHead"));
    auto* rightHeadLayout = new QHBoxLayout(rightHead);
    rightHeadLayout->setContentsMargins(14, 10, 14, 10);
    d->spaceTitle = new QLabel;
    d->spaceTitle->setObjectName(QStringLiteral("activityHeadTitle"));
    d->spaceSub = new QLabel;
    d->spaceSub->setObjectName(QStringLiteral("activityMuted"));
    rightHeadLayout->addWidget(d->spaceTitle);
    rightHeadLayout->addStretch(1);
    rightHeadLayout->addWidget(d->spaceSub);
    rightLayout->addWidget(rightHead);

    d->cardsScroll = new QScrollArea;
    d->cardsScroll->setObjectName(QStringLiteral("activityScroll"));
    d->cardsScroll->setWidgetResizable(true);
    d->cardsScroll->setFrameShape(QFrame::NoFrame);
    auto* cardsHost = new QWidget;
    cardsHost->setObjectName(QStringLiteral("activityCards"));
    d->cardsLayout = new QVBoxLayout(cardsHost);
    d->cardsLayout->setContentsMargins(14, 14, 14, 14);
    d->cardsLayout->setSpacing(14);
    d->cardsScroll->setWidget(cardsHost);
    rightLayout->addWidget(d->cardsScroll, 1);

    d->toastLabel = new QLabel;
    d->toastLabel->setObjectName(QStringLiteral("activityToastText"));
    auto* toastDot = new QLabel;
    toastDot->setObjectName(QStringLiteral("activityToastDot"));
    toastDot->setFixedSize(kDotSize, kDotSize);
    d->undoButton = new QPushButton(tr("Undo"));
    d->undoButton->setObjectName(QStringLiteral("activityUndo"));
    d->undoButton->setFlat(true);
    connect(d->undoButton, &QPushButton::clicked, this, [this] { undoDone(); });
    d->toastCapsule = new QFrame;
    d->toastCapsule->setObjectName(QStringLiteral("activityToast"));
    auto* toastLayout = new QHBoxLayout(d->toastCapsule);
    toastLayout->setContentsMargins(12, 7, 12, 7);
    toastLayout->setSpacing(10);
    toastLayout->addWidget(toastDot);
    toastLayout->addWidget(d->toastLabel);
    toastLayout->addWidget(d->undoButton);
    auto* toastRow = new QHBoxLayout;
    toastRow->setContentsMargins(0, 0, 0, 12);
    toastRow->addStretch(1);
    toastRow->addWidget(d->toastCapsule);
    toastRow->addStretch(1);
    rightLayout->addLayout(toastRow);
    d->toastCapsule->hide();
    d->undoButton->hide();

    auto* rightIsland = new Island(right);
    row->addWidget(rightIsland, 1);

    root->addWidget(d->content, 1);
    root->addWidget(d->unsupported, 1);
    updateHeaders();
}

void ActivityView::setBackend(backend::AgentBackend* agentBackend)
{
    if (d->backend)
        disconnect(d->backend, nullptr, this, nullptr);
    d->backend = agentBackend;
    if (!d->backend)
        return;
    connectBackend();
    setUnsupported(!d->backend->supportsActivities());
    loadActivities();
}

void ActivityView::connectBackend()
{
    connect(d->backend, &backend::AgentBackend::activityChanged, this,
            [this](const protocol::Activity& activity) { upsertActivity(activity); });
    connect(d->backend, &backend::AgentBackend::activityRemoved, this,
            [this](const QString& activityId, const QString&, const QString& text, const QString& byTerminalId) {
                removeActivity(activityId);
                if (byTerminalId.isEmpty())
                    return;
                const QString message = tr("%1 completed: %2").arg(agentLabel(d->snapshot, byTerminalId), text);
                emit agentActivityDone(message);
                if (d->active) {
                    showToast(message, false);
                } else {
                    d->pendingToast = message;
                    ++d->pendingToastCount;
                }
                markAttention();
            });
}

void ActivityView::loadActivities()
{
    if (!d->backend || d->workspaceId.isEmpty() || !d->backend->supportsActivities())
        return;
    const QString space = d->workspaceId;
    QPointer<ActivityView> self(this);
    d->backend->listActivities(space, [self, space](bool ok, const QList<protocol::Activity>& activities,
                                                    const QString& error) {
        if (!self || self->d->workspaceId != space)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        self->applyActivities(activities);
    });
}

void ActivityView::applyActivities(const QList<protocol::Activity>& activities)
{
    d->activities.clear();
    for (const protocol::Activity& activity : activities) {
        if (activity.spaceId == d->workspaceId)
            d->activities.append(activity);
    }
    rebuild();
    updateCount();
    if (d->active)
        emit statusMessage(activityCountText(d->activities.size()));
}

void ActivityView::upsertActivity(const protocol::Activity& activity)
{
    if (activity.spaceId != d->workspaceId)
        return;
    const auto it = std::find_if(d->activities.begin(), d->activities.end(),
                                 [&activity](const protocol::Activity& item) { return item.id == activity.id; });
    if (it != d->activities.end())
        *it = activity;
    else
        d->activities.append(activity);
    rebuild();
    updateCount();
}

void ActivityView::removeActivity(const QString& activityId)
{
    const int before = d->activities.size();
    d->activities.erase(std::remove_if(d->activities.begin(), d->activities.end(),
                                       [&activityId](const protocol::Activity& item) { return item.id == activityId; }),
                        d->activities.end());
    if (d->activities.size() == before)
        return;
    rebuild();
    updateCount();
}

void ActivityView::setUnsupported(bool unsupported)
{
    d->supported = !unsupported;
    d->content->setVisible(!unsupported);
    d->unsupported->setVisible(unsupported);
    if (unsupported) {
        d->activities.clear();
        hideToast();
    }
    rebuild();
    updateCount();
}

void ActivityView::setSnapshot(const model::Snapshot& snapshot)
{
    const QSet<QString> before = paneSet(d->snapshot, d->workspaceId);
    d->snapshot = snapshot;
    if (paneSet(d->snapshot, d->workspaceId) != before)
        loadActivities();
    rebuild();
}

void ActivityView::setAgentsChanged(const model::Snapshot& snapshot, const QSet<QString>& paneIds)
{
    bool drawn = false;
    for (const QString& paneId : paneIds) {
        const model::Agent* before = d->snapshot.findAgent(paneId);
        const model::Agent* after = snapshot.findAgent(paneId);
        if (!before || !after || before->status != after->status || before->alive != after->alive)
            drawn = true;
    }
    d->snapshot = snapshot;
    if (drawn)
        rebuild();
}

void ActivityView::setWorktrees(const QHash<QString, WorktreeState>& worktrees)
{
    d->worktrees = worktrees;
    rebuild();
}

void ActivityView::selectSpace(const QString& workspaceId)
{
    if (workspaceId == d->workspaceId)
        return;
    d->workspaceId = workspaceId;
    d->activities.clear();
    rebuild();
    updateCount();
    loadActivities();
}

void ActivityView::setActive(bool active)
{
    d->active = active;
    if (!active)
        return;
    if (!d->supported)
        emit statusMessage(needsServerText());
    if (d->pendingToastCount > 0) {
        const int others = d->pendingToastCount - 1;
        showToast(others > 0 ? QStringLiteral("%1 (+%2)").arg(d->pendingToast).arg(others) : d->pendingToast, false);
        d->pendingToast.clear();
        d->pendingToastCount = 0;
    }
    if (d->attention) {
        d->attention = false;
        emit attentionChanged(false);
    }
    loadActivities();
}

bool ActivityView::hasAttention() const
{
    return d->attention;
}

void ActivityView::markAttention()
{
    if (d->active || d->attention)
        return;
    d->attention = true;
    emit attentionChanged(true);
}

void ActivityView::updateCount()
{
    emit countChanged(d->supported ? d->activities.size() : 0);
    QHash<QString, int> byAgent;
    if (d->supported) {
        for (const protocol::Activity& activity : std::as_const(d->activities))
            ++byAgent[activity.terminalId];
    }
    emit agentCountsChanged(byAgent);
}

void ActivityView::focusAgent(const QString& paneId)
{
    const auto card = d->cards.constFind(paneId);
    if (card == d->cards.constEnd())
        return;
    QFrame* frame = card.value().frame;
    if (d->highlighted)
        setHighlighted(d->highlighted, false);
    d->cardsScroll->ensureWidgetVisible(frame);
    setHighlighted(frame, true);
    d->highlighted = frame;
    d->highlightTimer->start();
}

void ActivityView::rebuild()
{
    QList<model::Agent> agents = d->snapshot.agentsIn(d->workspaceId);
    QHash<QString, QList<protocol::Activity>> itemsByAgent;
    for (const protocol::Activity& activity : std::as_const(d->activities))
        itemsByAgent[activity.terminalId].append(activity);
    for (QList<protocol::Activity>& items : itemsByAgent)
        std::sort(items.begin(), items.end(), olderFirst);

    std::stable_sort(agents.begin(), agents.end(), [&itemsByAgent](const model::Agent& a, const model::Agent& b) {
        return agentBefore(oldestOf(itemsByAgent.value(a.paneId)), oldestOf(itemsByAgent.value(b.paneId)));
    });

    QSet<QString> present;
    for (const model::Agent& agent : agents)
        present.insert(agent.paneId);
    for (auto it = d->cards.begin(); it != d->cards.end();) {
        if (present.contains(it.key())) {
            ++it;
            continue;
        }
        it.value().frame->deleteLater();
        it = d->cards.erase(it);
    }

    takeAll(d->cardsLayout);
    clearLayout(d->agentLayout);
    QWidget* listHost = d->agentLayout->parentWidget();
    for (const model::Agent& agent : agents) {
        ensureCard(agent.paneId);
        const QList<protocol::Activity> items = itemsByAgent.value(agent.paneId);
        const auto worktree = d->worktrees.constFind(agent.paneId);
        CardView& card = d->cards[agent.paneId];
        fillCard(card, agent, items, worktree == d->worktrees.constEnd() ? nullptr : &worktree.value());
        QWidget* body = card.rows->parentWidget();
        for (const protocol::Activity& item : items)
            card.rows->addWidget(makeRow(item, body));
        card.frame->setVisible(!d->onlyWithActivity || !items.isEmpty());
        d->cardsLayout->addWidget(card.frame);
        d->agentLayout->addWidget(makeAgentRow(agent, items, listHost));
    }
    d->cardsLayout->addStretch(1);
    d->agentLayout->addStretch(1);
    updateHeaders();
}

void ActivityView::ensureCard(const QString& paneId)
{
    if (d->cards.contains(paneId))
        return;
    QWidget* host = d->cardsScroll->widget();

    CardView card;
    card.frame = new QFrame(host);
    card.frame->setObjectName(QStringLiteral("activityCard"));
    auto* column = new QVBoxLayout(card.frame);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* head = new QFrame(card.frame);
    head->setObjectName(QStringLiteral("activityCardHead"));
    auto* headLayout = new QHBoxLayout(head);
    headLayout->setContentsMargins(14, 10, 14, 10);
    headLayout->setSpacing(10);
    card.dot = new QLabel(head);
    card.dot->setFixedSize(kDotSize, kDotSize);
    card.name = new QLabel(head);
    card.name->setObjectName(QStringLiteral("activityName"));
    card.state = new QLabel(head);
    card.state->setObjectName(QStringLiteral("activityState"));
    card.meta = new QLabel(head);
    card.meta->setObjectName(QStringLiteral("activityMuted"));
    card.terminal = new QPushButton(tr("Terminal"), head);
    card.terminal->setObjectName(QStringLiteral("activityTerminal"));
    card.review = new QPushButton(head);
    card.review->setObjectName(QStringLiteral("activityReview"));
    headLayout->addWidget(card.dot);
    headLayout->addWidget(card.name);
    headLayout->addWidget(card.state);
    headLayout->addWidget(card.meta);
    headLayout->addStretch(1);
    headLayout->addWidget(card.terminal);
    headLayout->addWidget(card.review);
    column->addWidget(head);

    card.blocked = new QLabel(blockedText(), card.frame);
    card.blocked->setObjectName(QStringLiteral("activityBlocked"));
    column->addWidget(card.blocked);

    auto* body = new QWidget(card.frame);
    card.rows = new QVBoxLayout(body);
    card.rows->setContentsMargins(0, 4, 0, 4);
    card.rows->setSpacing(0);
    column->addWidget(body);

    card.empty = new QLabel(emptyText(), card.frame);
    card.empty->setObjectName(QStringLiteral("activityEmpty"));
    column->addWidget(card.empty);

    card.prompt = new QFrame(card.frame);
    auto* promptColumn = new QVBoxLayout(card.prompt);
    promptColumn->setContentsMargins(14, 0, 14, 12);
    promptColumn->setSpacing(6);
    auto* promptRow = new QHBoxLayout;
    promptRow->setSpacing(8);
    auto* promptText = new QLabel(tr("This agent has not recorded any activity yet."), card.prompt);
    promptText->setObjectName(QStringLiteral("activityPromptText"));
    card.sendPrompt = new QPushButton(tr("Send to agent"), card.prompt);
    card.sendPrompt->setObjectName(QStringLiteral("activityPromptSend"));
    card.copyPrompt = new QPushButton(tr("Copy"), card.prompt);
    card.copyPrompt->setObjectName(QStringLiteral("activityPromptCopy"));
    promptRow->addWidget(promptText, 1);
    promptRow->addWidget(card.sendPrompt);
    promptRow->addWidget(card.copyPrompt);
    promptColumn->addLayout(promptRow);
    card.promptHint = new QLabel(tr("Agent waiting for permission: answer in its terminal"), card.prompt);
    card.promptHint->setObjectName(QStringLiteral("activityPromptHint"));
    promptColumn->addWidget(card.promptHint);
    column->addWidget(card.prompt);

    card.add = new QLineEdit(card.frame);
    card.add->setObjectName(QStringLiteral("activityAdd"));
    card.add->setPlaceholderText(tr("+ Add activity"));
    auto* addRow = new QHBoxLayout;
    addRow->setContentsMargins(14, 6, 14, 12);
    addRow->addWidget(card.add);
    column->addLayout(addRow);

    connect(card.terminal, &QPushButton::clicked, this, [this, paneId] { emit terminalRequested(paneId); });
    connect(card.review, &QPushButton::clicked, this, [this, paneId] { emit reviewRequested(paneId); });
    connect(card.sendPrompt, &QPushButton::clicked, this, [this, paneId] { emit activityPromptRequested(paneId); });
    connect(card.copyPrompt, &QPushButton::clicked, this,
            [] { QGuiApplication::clipboard()->setText(agentinstructions::activityPromptText()); });
    connect(card.add, &QLineEdit::returnPressed, this, [this, paneId, field = card.add] {
        const QString text = field->text().trimmed();
        if (text.isEmpty())
            return;
        field->clear();
        createActivity(paneId, text);
    });

    d->cards.insert(paneId, card);
}

QWidget* ActivityView::makeRow(const protocol::Activity& activity, QWidget* parent)
{
    auto* row = new InteractiveFrame(parent);
    row->setObjectName(QStringLiteral("activityItem"));
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(14, 6, 14, 6);
    layout->setSpacing(10);

    auto* circle = new QToolButton(row);
    circle->setObjectName(QStringLiteral("activityCircle"));
    circle->setFixedSize(kCircleSize, kCircleSize);
    circle->setProperty("current", activity.current);
    repolish(circle);

    auto* text = new QLabel(row);
    text->setObjectName(QStringLiteral("activityItemText"));
    text->setWordWrap(true);
    text->setProperty("current", activity.current);
    repolish(text);
    setActivityText(text, activity.text);

    const bool byPerson = activity.author.isEmpty() || activity.author == QLatin1String(kUserAuthor);
    auto* by = new QLabel(byPerson ? tr("person") : tr("agent"), row);
    by->setObjectName(QStringLiteral("activityBy"));

    auto* when = new QLabel(relativeText(createdAt(activity)), row);
    when->setObjectName(QStringLiteral("activityMuted"));

    auto* deleteButton = new QToolButton(row);
    deleteButton->setObjectName(QStringLiteral("activityDelete"));
    deleteButton->setText(QStringLiteral("×"));
    QSizePolicy keepSpace = deleteButton->sizePolicy();
    keepSpace.setRetainSizeWhenHidden(true);
    deleteButton->setSizePolicy(keepSpace);
    deleteButton->hide();

    layout->addWidget(circle, 0, Qt::AlignVCenter);
    layout->addWidget(text, 1);
    layout->addWidget(by);
    layout->addWidget(when);
    layout->addWidget(deleteButton);

    row->onHover = [row, deleteButton](bool hovered) {
        deleteButton->setVisible(hovered);
        row->setProperty("hovered", hovered);
        repolish(row);
    };
    connect(circle, &QToolButton::clicked, this, [this, id = activity.id] { doneActivity(id); });
    connect(deleteButton, &QToolButton::clicked, this, [this, id = activity.id] { deleteActivity(id); });
    return row;
}

QWidget* ActivityView::makeAgentRow(const model::Agent& agent, const QList<protocol::Activity>& items, QWidget* parent)
{
    auto* row = new InteractiveFrame(parent);
    row->setObjectName(QStringLiteral("activityAgentRow"));
    row->setVisible(!d->onlyWithActivity || !items.isEmpty());
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(9);

    auto* dot = new QLabel(row);
    dot->setFixedSize(kDotSize, kDotSize);
    dot->setStyleSheet(dotStyle(statusColor(agent.status)));

    auto* column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto* name = new QLabel(agentName(agent), row);
    name->setObjectName(QStringLiteral("activityName"));
    auto* sub = new QLabel(currentText(items), row);
    sub->setObjectName(QStringLiteral("activityMuted"));
    column->addWidget(name);
    column->addWidget(sub);

    auto* count = new QLabel(QString::number(items.size()), row);
    count->setObjectName(QStringLiteral("activityMuted"));

    layout->addWidget(dot, 0, Qt::AlignVCenter);
    layout->addLayout(column, 1);
    layout->addWidget(count);

    const QString paneId = agent.paneId;
    row->onClick = [this, paneId] {
        const auto card = d->cards.constFind(paneId);
        if (card != d->cards.constEnd())
            d->cardsScroll->ensureWidgetVisible(card.value().frame);
    };
    return row;
}

void ActivityView::updateHeaders()
{
    const model::Snapshot& snapshot = d->snapshot;
    d->leftSub->setText(agentCountText(snapshot.agentsIn(d->workspaceId).size()));

    QString title = tr("No space");
    for (const model::Workspace& workspace : snapshot.workspaces) {
        if (workspace.id == d->workspaceId)
            title = workspace.label.isEmpty() ? workspace.id : workspace.label;
    }
    d->spaceTitle->setText(title);

    QSet<QString> owners;
    for (const protocol::Activity& activity : std::as_const(d->activities))
        owners.insert(activity.terminalId);
    d->spaceSub->setText(tr("%1 in %2").arg(activityCountText(d->activities.size()), agentCountText(owners.size())));
}

void ActivityView::showToast(const QString& text, bool withUndo)
{
    d->toastLabel->setText(text);
    d->undoButton->setVisible(withUndo);
    d->toastCapsule->show();
    d->toastTimer->start(withUndo ? kUndoMs : kToastMs);
}

void ActivityView::hideToast()
{
    d->toastTimer->stop();
    d->undoToken.clear();
    d->undoButton->hide();
    d->toastCapsule->hide();
}

void ActivityView::createActivity(const QString& paneId, const QString& text)
{
    if (!d->backend)
        return;
    QPointer<ActivityView> self(this);
    d->backend->createActivity(paneId, text, [self](bool ok, const protocol::Activity& created, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        self->upsertActivity(created);
    });
}

void ActivityView::doneActivity(const QString& activityId)
{
    if (!d->backend)
        return;
    QPointer<ActivityView> self(this);
    d->backend->doneActivity(activityId, [self, activityId](bool ok, const QString& undoToken, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        const auto found = std::find_if(self->d->activities.begin(), self->d->activities.end(),
                                        [&activityId](const protocol::Activity& item) { return item.id == activityId; });
        const QString text = found == self->d->activities.end() ? QString() : found->text;
        self->removeActivity(activityId);
        self->d->undoToken = undoToken;
        self->showToast(tr("Activity completed: %1").arg(text), true);
    });
}

void ActivityView::deleteActivity(const QString& activityId)
{
    if (!d->backend)
        return;
    QPointer<ActivityView> self(this);
    d->backend->deleteActivity(activityId, [self, activityId](bool ok, const QString&, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        self->removeActivity(activityId);
    });
}

void ActivityView::undoDone()
{
    if (d->undoToken.isEmpty() || !d->backend)
        return;
    const QString token = d->undoToken;
    QPointer<ActivityView> self(this);
    d->backend->undoActivity(token, [self](bool ok, const protocol::Activity& restored, const QString& error) {
        if (!self)
            return;
        self->hideToast();
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        self->upsertActivity(restored);
    });
}

}
