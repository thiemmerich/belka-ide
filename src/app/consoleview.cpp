#include "consoleview.h"

#include "backend/agentbackend.h"
#include "model/modeltypes.h"
#include "perf/perflog.h"
#include "icons.h"
#include "foldertrust.h"
#include "island.h"
#include "app/mcpsetup.h"
#include "messagedialog.h"
#include "terminal/terminalwidget.h"
#include "theme/theme.h"

#include <QAbstractItemView>
#include <QAction>
#include <algorithm>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include "app/menustyle.h"
#include <QPointer>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QStringList>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QTransform>
#include <QVariant>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include <functional>

namespace belka::app {

namespace {

QString defaultShellCommand()
{
#ifdef Q_OS_WIN
    return QStringLiteral("powershell.exe");
#else
    return qEnvironmentVariable("SHELL", QStringLiteral("/bin/bash"));
#endif
}

constexpr int kSidebarWidth = 404;
constexpr int kMinSidebarWidth = 200;
constexpr int kMaxSidebarWidth = 520;
constexpr int kMainMinWidth = 400;
constexpr int kCollapsedWidth = 28;
constexpr int kTreeRowHeight = 26;
constexpr int kTreeGap = 6;
constexpr int kTextGap = 6;
constexpr int kRightGap = 10;
constexpr int kAgentIndent = 28;
constexpr int kAgentGlyphWidth = 14;
constexpr int kAgentTitleGap = 18;
constexpr int kRowRadius = 4;
constexpr int kTabDotSize = 12;
constexpr int kChevronSize = 12;
constexpr int kChevronInset = 8;
constexpr int kChevronHit = 28;
constexpr int kCloseSlot = 22;
constexpr int kCloseIconSize = 14;
constexpr int kRowPadding = 10;
constexpr int kTabStripHeight = 32;
constexpr int kTrustStepMs = 700;
constexpr int kIdRole = Qt::UserRole;
constexpr int kLeadRole = Qt::UserRole + 1;
constexpr int kRestRole = Qt::UserRole + 2;
constexpr int kStatusRole = Qt::UserRole + 4;
constexpr int kCountRole = Qt::UserRole + 6;
constexpr int kChangesRole = Qt::UserRole + 3;
constexpr int kKindRole = Qt::UserRole + 8;
constexpr int kPlainRole = Qt::UserRole + 9;
constexpr int kDeadRole = Qt::UserRole + 10;

enum class RowKind { Space, Agent, Create };

RowKind kindOf(const QVariant& value)
{
    return static_cast<RowKind>(value.toInt());
}

QString sortKey(const QString& label)
{
    QString key;
    for (const QChar c : label.normalized(QString::NormalizationForm_D)) {
        if (c.category() != QChar::Mark_NonSpacing)
            key += c;
    }
    return key.toLower();
}

template <typename Parent>
QTreeWidgetItem* makeSpaceItem(Parent* parent, const QString& id)
{
    auto* item = new QTreeWidgetItem(parent);
    item->setData(0, kIdRole, id);
    item->setData(0, kKindRole, static_cast<int>(RowKind::Space));
    return item;
}

const QColor kIconNeutral(0x9D, 0xA0, 0xA8);
const QColor kSpaceText(0xDF, 0xE1, 0xE5);
const QColor kCloseHover(0xB9, 0x53, 0x4F);
const QColor kIdleSpaceDot(0x3A, 0x3E, 0x46);
const QString kSidebarCollapsedKey = QStringLiteral("console/sidebarCollapsed");
const QString kExpandedPrefix = QStringLiteral("console/expanded/");
const QString kSidebarWidthKey = QStringLiteral("console/sidebarWidth");
const auto kMcpHiddenSpacesKey = "mcpSetup/hiddenSpaces";

QString hex(const QColor& color)
{
    return color.name(QColor::HexRgb);
}

QString consoleStyleSheet()
{
    return QStringLiteral(R"(
        QWidget#console { background: %1; }
        QWidget#sidebar, QWidget#collapsedStrip { background: %2; }
        QWidget#terminalFrame { background: #1E2127; }
        QTreeWidget#consoleTree { background: %2; color: #C8CCD4; border: none; outline: 0; selection-background-color: transparent; selection-color: #C8CCD4; }
        QTreeWidget#consoleTree::branch { image: none; border-image: none; background: transparent; }
        QTreeWidget#consoleTree::branch:selected { background: %5; }
        QTreeWidget#consoleTree QScrollBar:vertical { background: transparent; width: %13px; margin: 0; border: none; }
        QTreeWidget#consoleTree QScrollBar::handle:vertical { background: #45484D; border-radius: 4px; min-height: 24px; }
        QTreeWidget#consoleTree QScrollBar::add-line:vertical, QTreeWidget#consoleTree QScrollBar::sub-line:vertical { height: 0px; border: none; background: transparent; }
        QTreeWidget#consoleTree QScrollBar::add-page:vertical, QTreeWidget#consoleTree QScrollBar::sub-page:vertical { background: transparent; }
        QLabel { color: #C8CCD4; }
        QLabel#islandTitle { color: #DFE1E5; font-size: %9px; font-weight: bold; }
        QWidget#headerSeparator { background: %4; }
        QToolButton#sidebarToggle { background: transparent; border: none; border-radius: 4px; }
        QToolButton#sidebarToggle:hover { background: %6; }
        QToolButton#newSpaceButton { background: transparent; color: #9DA0A8; border: none; border-radius: 4px; padding: 0; }
        QToolButton#newSpaceButton:hover { background: %6; color: #DFE1E5; }
        QWidget#tabStrip { background: %2; border-bottom: 1px solid %4; }
        QTabBar#consoleTabs { background: transparent; border: none; }
        QTabBar#consoleTabs QToolButton { background: #2B2D30; border: none; }
        QTabBar#consoleTabs QToolButton:hover { background: #393B40; }
        QTabBar#consoleTabs QToolButton#tabClose, QTabBar#consoleTabs QToolButton#tabClose:hover { background: transparent; }
        QToolButton#tabStripPlus { background: transparent; color: #9DA0A8; border: none; border-radius: 4px;
                                   padding: %14px %15px; margin: %16px 2px; }
        QToolButton#tabStripPlus:hover:enabled { background: %6; color: #DFE1E5; }
        QToolButton#tabStripPlus:disabled { color: #5C616B; }
        QTabBar#consoleTabs::tab { background: transparent; color: #9DA0A8; padding: 0 %15px; margin: %16px 2px;
                                   height: %17px; border: none; border-radius: 4px; }
        QTabBar#consoleTabs::tab:hover:!selected { background: %6; }
        QTabBar#consoleTabs::tab:selected { background: %5; color: #DFE1E5; border-bottom: 2px solid %8; }
        QLabel#blockedBanner, QWidget#trustBanner { background: %7; color: #1E2127; }
        QLabel#blockedBanner { padding: 6px 12px; }
        QLabel#trustBannerText { color: #1E2127; padding: 6px 12px; }
        QPushButton#trustButton { background: #1E2127; color: #DFE1E5; border: none; border-radius: 4px; padding: 3px 12px; margin-right: 6px; }
        QWidget#shellBanner { background: #2B2D30; }
        QLabel#shellBannerText { color: #9DA0A8; padding: 6px 12px; }
        QToolButton#shellBannerClose { background: transparent; color: #9DA0A8; border: none; padding: 2px 8px; }
        QToolButton#shellBannerClose:hover { color: #DFE1E5; }
        QWidget#reviewBar { background: %3; border-top: 1px solid %4; }
        QLabel#reviewLabel { color: #9DA0A8; }
        QPushButton#reviewButton { background: %8; color: %12; border: none; border-radius: 4px; padding: 4px 12px; }
        QPushButton#activityButton { background: #343B47; color: #C8CCD4; border: none; border-radius: 4px; padding: 4px 12px; }
        QPushButton#activityButton:hover { background: #4A5466; }
        QLabel#emptyTitle { color: #DFE1E5; font-size: %10px; font-weight: bold; }
        QLabel#emptyText { color: #9DA0A8; font-size: %11px; }
        QPushButton#createSpaceButton { background: %8; color: %12; border: none; border-radius: 4px; padding: 4px 12px; }
        QPushButton#newTerminalButton, QPushButton#reopenButton, QPushButton#deadResume { background: transparent; color: #C8CCD4;
                                      border: 1px solid #4A5466; border-radius: 4px; padding: 4px 12px; }
        QPushButton#newTerminalButton:hover, QPushButton#reopenButton:hover, QPushButton#deadResume:hover { background: %6; }
    )")
        .arg(hex(theme::chrome), hex(theme::island), hex(theme::islandToolbar), hex(theme::separator),
             theme::css(theme::accentSoft()), hex(theme::hover), hex(theme::statusBlocked), theme::accent().name())
        .arg(theme::px(13))
        .arg(theme::px(16))
        .arg(theme::px(13))
        .arg(theme::accentText().name())
        .arg(theme::px(8))
        .arg(theme::px(2))
        .arg(theme::px(12))
        .arg(theme::px(4))
        .arg(theme::px(23));
}

QString statusName(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working:
        return QCoreApplication::translate("belka::app::ConsoleView", "working");
    case model::AgentStatus::Blocked:
        return QCoreApplication::translate("belka::app::ConsoleView", "blocked");
    case model::AgentStatus::Done:
        return QCoreApplication::translate("belka::app::ConsoleView", "done");
    case model::AgentStatus::Idle:
        return QCoreApplication::translate("belka::app::ConsoleView", "idle");
    case model::AgentStatus::Unknown:
        break;
    }
    return QCoreApplication::translate("belka::app::ConsoleView", "unknown");
}

QString statusGlyph(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working:
    case model::AgentStatus::Blocked:
        return QStringLiteral("●");
    case model::AgentStatus::Done:
    case model::AgentStatus::Idle:
        return QStringLiteral("○");
    case model::AgentStatus::Unknown:
        break;
    }
    return QStringLiteral("·");
}

QColor statusColor(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working:
        return theme::statusWorking;
    case model::AgentStatus::Blocked:
        return theme::statusBlocked;
    case model::AgentStatus::Done:
        return theme::statusDone;
    case model::AgentStatus::Idle:
    case model::AgentStatus::Unknown:
        break;
    }
    return theme::statusIdle;
}

int urgency(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Blocked:
        return 3;
    case model::AgentStatus::Working:
        return 2;
    case model::AgentStatus::Done:
        return 1;
    case model::AgentStatus::Idle:
        return 0;
    case model::AgentStatus::Unknown:
        break;
    }
    return -1;
}

QIcon terminalIcon(bool dead)
{
    return icons::icon(icons::Icon::Terminal, dead ? theme::textDim : kIconNeutral, theme::px(kTabDotSize));
}

QIcon statusDot(model::AgentStatus status)
{
    QPixmap pixmap(theme::px(kTabDotSize), theme::px(kTabDotSize));
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setFont(theme::monoFont(9));
    painter.setPen(statusColor(status));
    painter.drawText(pixmap.rect(), Qt::AlignCenter, statusGlyph(status));
    return QIcon(pixmap);
}

QString changesText(int changes)
{
    if (changes == 0)
        return QCoreApplication::translate("belka::app::ConsoleView", "0 changes");
    return QCoreApplication::translate("belka::app::ConsoleView", "%n change(s)", nullptr, changes);
}

QString filesText(int files)
{
    if (files == 0)
        return QCoreApplication::translate("belka::app::ConsoleView", "0 changed files");
    return QCoreApplication::translate("belka::app::ConsoleView", "%n changed file(s)", nullptr, files);
}

QString elided(const QFontMetrics& metrics, const QString& text, int width)
{
    return metrics.elidedText(text, Qt::ElideRight, qMax(0, width));
}

QSettings sidebarSettings()
{
    return QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
}

QStringList mcpHiddenSpaces()
{
    return sidebarSettings().value(QLatin1String(kMcpHiddenSpacesKey)).toStringList();
}

void hideMcpSetup(const QString& spaceId)
{
    QStringList hidden = mcpHiddenSpaces();
    if (hidden.contains(spaceId))
        return;
    hidden.append(spaceId);
    QSettings settings = sidebarSettings();
    settings.setValue(QLatin1String(kMcpHiddenSpacesKey), hidden);
}

QWidget* styledWidget(const QString& name)
{
    auto* widget = new QWidget;
    widget->setObjectName(name);
    widget->setAttribute(Qt::WA_StyledBackground);
    return widget;
}

constexpr int kToggleIconBase = 16;
constexpr int kToggleBase = 24;
constexpr int kTabIconBase = 16;
const char* const kToggleIconProperty = "belkaIcon";

void sizeToggleButton(QToolButton* button)
{
    const auto which = static_cast<icons::Icon>(button->property(kToggleIconProperty).toInt());
    button->setIcon(icons::icon(which, kIconNeutral, theme::px(kToggleIconBase)));
    button->setIconSize(QSize(theme::px(kToggleIconBase), theme::px(kToggleIconBase)));
    button->setFixedSize(theme::px(kToggleBase), theme::px(kToggleBase));
}

QToolButton* toggleButton(icons::Icon which, const QString& tooltip)
{
    auto* button = new QToolButton;
    button->setObjectName(QStringLiteral("sidebarToggle"));
    button->setProperty(kToggleIconProperty, static_cast<int>(which));
    sizeToggleButton(button);
    button->setToolTip(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

QToolButton* newSpaceButton()
{
    auto* button = new QToolButton;
    button->setObjectName(QStringLiteral("newSpaceButton"));
    button->setText(QStringLiteral("+"));
    button->setToolTip(QCoreApplication::translate("belka::app::ConsoleView", "New space"));
    button->setFont(theme::monoFont(14));
    button->setFixedSize(theme::px(kToggleBase), theme::px(kToggleBase));
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

QPixmap chevronPixmap(bool collapsed)
{
    QPixmap pixmap = icons::icon(icons::Icon::ChevronDown, kIconNeutral, theme::px(kChevronSize))
                         .pixmap(theme::px(kChevronSize), theme::px(kChevronSize));
    if (collapsed)
        pixmap = pixmap.transformed(QTransform().rotate(-90), Qt::SmoothTransformation);
    return pixmap;
}

QWidget* framed(QWidget* content)
{
    auto* frame = styledWidget(QStringLiteral("terminalFrame"));
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(8, 6, 8, 6);
    layout->setSpacing(0);
    layout->addWidget(content);
    return frame;
}

QWidget* makeTerminal(const QString& program, const QStringList& arguments, const QString& cwd)
{
    auto* terminal = new terminal::TerminalWidget;
    terminal->setFont(theme::monoFont(10));
    {
        const perf::Span span(QStringLiteral("terminal.open.client.start"), program);
        terminal->start(program, arguments, cwd);
    }
    return framed(terminal);
}

QWidget* makePlaceholder(const QString& text)
{
    auto* label = new QLabel(text);
    label->setAlignment(Qt::AlignCenter);
    return framed(label);
}

int gapBefore(const QModelIndex& index)
{
    return !index.parent().isValid() && index.row() > 0 ? theme::px(kTreeGap) : 0;
}

QString fitted(const QFontMetrics& metrics, const QString& text, int width)
{
    return width > 0 ? elided(metrics, text, width) : QString();
}

int drawRight(QPainter* painter, const QRect& rect, int right, const QFontMetrics& metrics, const QString& text,
              const QColor& color, int gap)
{
    const int width = metrics.horizontalAdvance(text);
    painter->setPen(color);
    painter->drawText(QRect(right - width, rect.top(), width, rect.height()), Qt::AlignRight | Qt::AlignVCenter, text);
    return right - width - gap;
}

QRect closeSlot(const QRect& row)
{
    return QRect(row.right() - theme::px(kRowPadding) - theme::px(kCloseSlot) + 1, row.top(), theme::px(kCloseSlot), row.height());
}

class ConsoleTree : public QTreeWidget {
public:
    explicit ConsoleTree(QWidget* parent = nullptr) : QTreeWidget(parent) {}

    bool closable = false;
    QPersistentModelIndex closeHover;
    std::function<void(QTreeWidgetItem*)> onToggle;
    std::function<void(QTreeWidgetItem*)> onRename;
    std::function<void(QTreeWidgetItem*)> onClose;

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && event->position().x() < theme::px(kChevronHit) && onToggle) {
            QTreeWidgetItem* item = itemAt(event->position().toPoint());
            if (item && !item->parent()) {
                onToggle(item);
                event->accept();
                return;
            }
        }
        if (event->button() == Qt::LeftButton && onClose && overCloseIcon(event->position().toPoint())) {
            onClose(itemAt(event->position().toPoint()));
            event->accept();
            return;
        }
        QTreeWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        const QPersistentModelIndex hovered = overCloseIcon(pos) ? QPersistentModelIndex(indexAt(pos))
                                                                 : QPersistentModelIndex();
        if (hovered != closeHover) {
            closeHover = hovered;
            viewport()->update();
        }
        QTreeWidget::mouseMoveEvent(event);
    }

    void leaveEvent(QEvent* event) override
    {
        if (closeHover.isValid()) {
            closeHover = QPersistentModelIndex();
            viewport()->update();
        }
        QTreeWidget::leaveEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_F2 && onRename && currentItem()) {
            onRename(currentItem());
            event->accept();
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }

private:
    bool overCloseIcon(const QPoint& pos) const
    {
        const QModelIndex index = indexAt(pos);
        if (!closable || !index.isValid() || kindOf(index.data(kKindRole)) != RowKind::Space)
            return false;
        const QRect row = visualRect(index).adjusted(0, gapBefore(index), 0, 0);
        return closeSlot(row).contains(pos);
    }
};

class TreeRowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const override
    {
        return {kSidebarWidth, theme::px(kTreeRowHeight) + gapBefore(index)};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const QRect rect = option.rect.adjusted(0, gapBefore(index), 0, 0);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const RowKind kind = kindOf(index.data(kKindRole));
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        if (kind == RowKind::Create) {
            paintCreate(painter, rect, option);
            painter->restore();
            return;
        }
        if (selected || option.state.testFlag(QStyle::State_MouseOver)) {
            painter->setBrush(selected ? theme::accentSoft() : theme::hover);
            painter->drawRoundedRect(QRectF(0, rect.top(), rect.right() + 1, rect.height()), kRowRadius, kRowRadius);
        }
        switch (kind) {
        case RowKind::Space:
            paintSpace(painter, rect, option, index);
            break;
        case RowKind::Agent:
            paintAgent(painter, rect, index);
            break;
        case RowKind::Create:
            break;
        }
        painter->restore();
    }

private:
    static void paintChevron(QPainter* painter, const QRect& rect, const QStyleOptionViewItem& option)
    {
        painter->drawPixmap(theme::px(kChevronInset), rect.top() + (rect.height() - theme::px(kChevronSize)) / 2,
                            chevronPixmap(!option.state.testFlag(QStyle::State_Open)));
    }

    static void paintCreate(QPainter* painter, const QRect& rect, const QStyleOptionViewItem& option)
    {
        const QColor accent(0x8D, 0xB7, 0xF0);
        if (option.state.testFlag(QStyle::State_MouseOver)) {
            painter->setBrush(QColor(0x35, 0x74, 0xF0, 26));
            painter->drawRoundedRect(QRectF(0, rect.top(), rect.right() + 1, rect.height()), kRowRadius, kRowRadius);
        }
        const int box = 14;
        const QRect frame(theme::px(kChevronInset) + theme::px(kAgentIndent), rect.top() + (rect.height() - box) / 2, box, box);
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(accent, 1, Qt::DashLine));
        painter->drawRoundedRect(QRectF(frame).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
        painter->setPen(accent);
        painter->setFont(theme::uiFont(10));
        painter->drawText(frame, Qt::AlignCenter, QStringLiteral("+"));
        const int left = frame.right() + 1 + theme::px(kTextGap);
        painter->drawText(QRect(left, rect.top(), rect.right() - theme::px(kRowPadding) - left, rect.height()),
                          Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("belka::app::ConsoleView", "Create agent"));
    }

    static void paintSpace(QPainter* painter, const QRect& rect, const QStyleOptionViewItem& option,
                           const QModelIndex& index)
    {
        const QFont regular = theme::uiFont(10);
        QFont semibold = regular;
        semibold.setWeight(QFont::DemiBold);
        const QFontMetrics metrics(regular);
        const int status = index.data(kStatusRole).toInt();
        const bool idle = status < 0;
        const QFontMetrics nameMetrics(semibold);
        painter->setFont(regular);
        if (index.model()->hasChildren(index))
            paintChevron(painter, rect, option);

        const bool closable = canClose(option, index);
        const int padRight = rect.right() - theme::px(kRowPadding) - (closable ? theme::px(kCloseSlot) : 0);
        const int dotLeft = theme::px(kChevronInset) + theme::px(kChevronSize) + theme::px(kTextGap);
        const int nameLeft = dotLeft + theme::px(kTabDotSize) + theme::px(kTextGap);
        if (idle) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(kIdleSpaceDot);
            painter->drawEllipse(QRect(dotLeft, rect.top(), theme::px(kTabDotSize), rect.height()).center(), 4, 4);
        } else {
            const auto state = static_cast<model::AgentStatus>(status);
            painter->setPen(statusColor(state));
            painter->drawText(QRect(dotLeft, rect.top(), theme::px(kTabDotSize), rect.height()), Qt::AlignCenter,
                              statusGlyph(state));
        }

        const bool revealed = option.state.testFlag(QStyle::State_Selected)
            || option.state.testFlag(QStyle::State_MouseOver);
        if (closable && revealed)
            paintClose(painter, rect, option, index);

        const QString name = index.data(kLeadRole).toString();
        const int avail = padRight - nameLeft;
        const int nameWidth = qMin(nameMetrics.horizontalAdvance(name), avail * 6 / 10);
        int budget = avail - nameWidth;
        int right = padRight;
        const QString changes = index.data(kChangesRole).toString();
        const int changesWidth = metrics.horizontalAdvance(changes);
        if (!changes.isEmpty() && changesWidth + theme::px(kRightGap) <= budget) {
            right = drawRight(painter, rect, right, metrics, changes, theme::textDim, theme::px(kRightGap));
            budget -= changesWidth + theme::px(kRightGap);
        }
        const QString branch = index.data(kRestRole).toString();
        if (!branch.isEmpty() && budget > theme::px(kRightGap))
            right = drawRight(painter, rect, right, metrics, elided(metrics, branch, budget - theme::px(kRightGap)),
                              theme::textDim, theme::px(kRightGap));

        painter->setFont(semibold);
        painter->setPen(kSpaceText);
        painter->drawText(QRect(nameLeft, rect.top(), right - nameLeft, rect.height()),
                          Qt::AlignLeft | Qt::AlignVCenter, elided(nameMetrics, name, right - nameLeft));
    }

    static bool canClose(const QStyleOptionViewItem& option, const QModelIndex& index)
    {
        const auto* tree = dynamic_cast<const ConsoleTree*>(option.widget);
        return tree && tree->closable && kindOf(index.data(kKindRole)) == RowKind::Space;
    }

    static void paintClose(QPainter* painter, const QRect& rect, const QStyleOptionViewItem& option,
                           const QModelIndex& index)
    {
        const auto* tree = dynamic_cast<const ConsoleTree*>(option.widget);
        const bool hovered = tree->closeHover == QPersistentModelIndex(index);
        const QRect slot = closeSlot(rect);
        const QRect iconRect(slot.center().x() - theme::px(kCloseIconSize) / 2, slot.center().y() - theme::px(kCloseIconSize) / 2,
                             theme::px(kCloseIconSize), theme::px(kCloseIconSize));
        icons::icon(icons::Icon::Trash, hovered ? kCloseHover : theme::textDim, theme::px(kCloseIconSize))
            .paint(painter, iconRect);
    }

    static void paintAgent(QPainter* painter, const QRect& rect, const QModelIndex& index)
    {
        const auto status = static_cast<model::AgentStatus>(index.data(kStatusRole).toInt());
        const bool dead = index.data(kDeadRole).toBool();
        const QFont font = theme::uiFont(10);
        const QFontMetrics metrics(font);
        painter->setFont(font);
        const int glyphLeft = theme::px(kChevronInset) + theme::px(kAgentIndent);
        if (index.data(kPlainRole).toBool()) {
            const int iconLeft = glyphLeft + (theme::px(kAgentGlyphWidth) - theme::px(kTabDotSize)) / 2;
            const int iconTop = rect.top() + (rect.height() - theme::px(kTabDotSize)) / 2;
            painter->drawPixmap(iconLeft, iconTop, terminalIcon(dead).pixmap(theme::px(kTabDotSize), theme::px(kTabDotSize)));
        } else {
            painter->setPen(dead ? theme::textDim : statusColor(status));
            painter->drawText(QRect(glyphLeft, rect.top(), theme::px(kAgentGlyphWidth), rect.height()), Qt::AlignCenter,
                              statusGlyph(status));
        }

        const int titleLeft = glyphLeft + theme::px(kAgentTitleGap);
        const int budget = (rect.right() - theme::px(kRowPadding) - titleLeft) * 6 / 10;
        const QString rawChanges = index.data(kChangesRole).toString();
        const QString state = fitted(metrics, index.data(kRestRole).toString(), budget);
        const int stateUsed = state.isEmpty() ? 0 : metrics.horizontalAdvance(state) + theme::px(kRightGap);
        const QString separator = QStringLiteral(" · ");
        const int separatorWidth = !state.isEmpty() && !rawChanges.isEmpty() ? metrics.horizontalAdvance(separator) : 0;
        const QString changes = fitted(metrics, rawChanges, budget - stateUsed - separatorWidth);
        const QColor stateColor = dead ? theme::textDim
                                       : status == model::AgentStatus::Blocked ? theme::statusBlocked
                                                                               : theme::statusWorking;
        int right = rect.right() - theme::px(kRowPadding);
        if (!changes.isEmpty())
            right = drawRight(painter, rect, right, metrics, changes, theme::textDim, 0);
        if (!state.isEmpty() && !changes.isEmpty())
            right = drawRight(painter, rect, right, metrics, separator, theme::textDim, 0);
        if (!state.isEmpty())
            right = drawRight(painter, rect, right, metrics, state, stateColor, theme::px(kRightGap));
        painter->setPen(dead ? theme::textDim : theme::text);
        painter->drawText(QRect(titleLeft, rect.top(), right - titleLeft, rect.height()),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          elided(metrics, index.data(kLeadRole).toString(), right - titleLeft));
    }
};

class DoubleClickWatcher : public QObject {
public:
    DoubleClickWatcher(QWidget* target, std::function<void(const QPoint&)> onDoubleClick)
        : QObject(target), m_onDoubleClick(std::move(onDoubleClick))
    {
        target->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::MouseButtonDblClick)
            m_onDoubleClick(static_cast<QMouseEvent*>(event)->position().toPoint());
        return QObject::eventFilter(watched, event);
    }

private:
    std::function<void(const QPoint&)> m_onDoubleClick;
};

class SplitterHandle : public QSplitterHandle {
public:
    SplitterHandle(Qt::Orientation orientation, QSplitter* parent) : QSplitterHandle(orientation, parent)
    {
        setCursor(Qt::SplitHCursor);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (!m_hovered)
            return;
        QPainter painter(this);
        painter.fillRect(QRect((width() - 2) / 2, 0, 2, height()), theme::accent());
    }

    void enterEvent(QEnterEvent*) override
    {
        m_hovered = true;
        update();
    }

    void leaveEvent(QEvent*) override
    {
        m_hovered = false;
        update();
    }

private:
    bool m_hovered = false;
};

class ColumnSplitter : public QSplitter {
public:
    using QSplitter::QSplitter;

    void setAfterResize(std::function<void()> afterResize)
    {
        m_afterResize = std::move(afterResize);
    }

protected:
    QSplitterHandle* createHandle() override
    {
        return new SplitterHandle(orientation(), this);
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QSplitter::resizeEvent(event);
        if (m_afterResize)
            m_afterResize();
    }

private:
    std::function<void()> m_afterResize;
};

class TabCloseButton : public QToolButton {
public:
    explicit TabCloseButton(QWidget* parent) : QToolButton(parent)
    {
        setObjectName(QStringLiteral("tabClose"));
        setCursor(Qt::PointingHandCursor);
        setAutoRaise(true);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(QCoreApplication::translate("belka::app::ConsoleView", "Close terminal"));
        restyle(false);
    }

    void restyle(bool hovered)
    {
        const int size = theme::px(kCloseIconSize);
        setIconSize(QSize(size, size));
        setIcon(icons::icon(icons::Icon::WindowClose, hovered ? kCloseHover : theme::textDim, size));
    }

protected:
    void enterEvent(QEnterEvent* event) override
    {
        restyle(true);
        QToolButton::enterEvent(event);
    }

    void leaveEvent(QEvent* event) override
    {
        restyle(false);
        QToolButton::leaveEvent(event);
    }
};

}

struct ConsoleView::Private {
    explicit Private(ConsoleView* owner) : q(owner) {}

    ConsoleView* q;
    bool attachEnabled = true;
    std::function<QStringList(const QString&)> attachCommand;
    bool sidebarCollapsed = false;
    bool columnsPending = true;
    int sidebarWidth = kSidebarWidth;
    model::Snapshot snapshot;
    QHash<QString, int> changeCounts;
    QHash<QString, int> activityCounts;
    QHash<QString, QString> branches;
    QHash<QString, QString> worktreePaths;
    QHash<QString, bool> expandedBySpace;
    QString structure;
    QString workspaceId;
    QString paneId;

    QWidget* sidebar = nullptr;
    QWidget* collapsedStrip = nullptr;
    QWidget* leftPane = nullptr;
    QWidget* leftIsland = nullptr;
    ColumnSplitter* columns = nullptr;
    QToolButton* newSpace = nullptr;
    ConsoleTree* tree = nullptr;
    QTabBar* tabs = nullptr;
    QToolButton* plusButton = nullptr;
    QLabel* blockedBanner = nullptr;
    QWidget* trustBanner = nullptr;
    QPushButton* trustButton = nullptr;
    QString trustPane;
    QSet<QString> trustInProgress;
    QWidget* shellBanner = nullptr;
    QToolButton* shellBannerClose = nullptr;
    bool shellNoticeDismissed = false;
    QStackedWidget* views = nullptr;
    QWidget* reviewBar = nullptr;
    QLabel* reviewLabel = nullptr;
    QPushButton* reviewButton = nullptr;
    QPushButton* activityButton = nullptr;
    QWidget* mcpBar = nullptr;
    QLabel* mcpText = nullptr;
    QPushButton* mcpSend = nullptr;
    QPushButton* mcpCopy = nullptr;
    QPushButton* mcpLater = nullptr;
    QWidget* tabStrip = nullptr;
    backend::AgentBackend* agentBackend = nullptr;
    QWidget* noTerminals = nullptr;
    QWidget* noSpaces = nullptr;
    QHash<QString, QWidget*> deadViews;
    QHash<QString, QWidget*> agentViews;
    QHash<QString, QWidget*> shellViews;
    QString pendingWorkspace;

    const model::Workspace* workspace(const QString& id) const
    {
        for (const model::Workspace& ws : snapshot.workspaces) {
            if (ws.id == id)
                return &ws;
        }
        return nullptr;
    }

    bool hasWorkspace(const QString& id) const { return workspace(id) != nullptr; }

    bool plain() const { return agentBackend && agentBackend->supportsPlainTerminals(); }

    const model::Agent* agent(const QString& pane) const
    {
        for (const model::Agent& a : snapshot.agents) {
            if (a.paneId == pane)
                return &a;
        }
        return nullptr;
    }

    bool paneIn(const QString& pane, const QString& ws) const
    {
        const model::Agent* a = agent(pane);
        return a && a->workspaceId == ws;
    }

    QList<model::Agent> panesOf(const QString& ws) const
    {
        QList<model::Agent> result;
        for (const model::Agent& a : snapshot.agents) {
            if (a.workspaceId == ws)
                result.append(a);
        }
        return result;
    }

    QString firstPaneOf(const QString& ws) const
    {
        for (const model::Agent& a : snapshot.agents) {
            if (a.workspaceId == ws)
                return a.paneId;
        }
        return {};
    }

    QString paneAfterSnapshot(const QString& ws) const
    {
        const QString first = firstPaneOf(ws);
        if (paneId.isEmpty()) {
            const bool keepEmpty = ws == workspaceId && (!plain() || first.isEmpty());
            return keepEmpty ? QString() : first;
        }
        return paneIn(paneId, ws) ? paneId : first;
    }

    QString firstCwdOf(const QString& ws) const
    {
        for (const model::Agent& a : snapshot.agents) {
            if (a.workspaceId == ws)
                return a.cwd;
        }
        return {};
    }

    QString pickWorkspace() const
    {
        for (const model::Workspace& ws : snapshot.workspaces) {
            if (ws.focused)
                return ws.id;
        }
        return snapshot.workspaces.isEmpty() ? QString() : snapshot.workspaces.first().id;
    }

    QStringList spaceOrderInTree() const
    {
        QStringList order;
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
            order << tree->topLevelItem(i)->data(0, kIdRole).toString();
        return order;
    }

    QString neighborSpace(const QStringList& order, const QString& gone) const
    {
        const int at = order.indexOf(gone);
        if (at < 0)
            return pickWorkspace();
        for (int i = at - 1; i >= 0; --i) {
            if (hasWorkspace(order.at(i)))
                return order.at(i);
        }
        for (int i = at + 1; i < order.size(); ++i) {
            if (hasWorkspace(order.at(i)))
                return order.at(i);
        }
        return pickWorkspace();
    }

    QSet<QString> blockedPanes() const
    {
        QSet<QString> panes;
        for (const model::Agent& a : snapshot.agents) {
            if (a.status == model::AgentStatus::Blocked)
                panes.insert(a.paneId);
        }
        return panes;
    }

    void expandNewlyBlocked(const QSet<QString>& blockedBefore)
    {
        for (const model::Agent& a : snapshot.agents) {
            if (a.status == model::AgentStatus::Blocked && !blockedBefore.contains(a.paneId))
                setExpandedState(a.workspaceId, true);
        }
    }

    bool expandedFor(const QString& ws)
    {
        if (!expandedBySpace.contains(ws)) {
            QSettings settings = sidebarSettings();
            const QVariant saved = settings.value(kExpandedPrefix + ws);
            if (!saved.isValid())
                return !panesOf(ws).isEmpty();
            expandedBySpace.insert(ws, saved.toBool());
        }
        return expandedBySpace.value(ws);
    }

    void setExpandedState(const QString& ws, bool open)
    {
        expandedBySpace.insert(ws, open);
        QSettings settings = sidebarSettings();
        settings.setValue(kExpandedPrefix + ws, open);
    }

    void moveTo(const QString& ws, const QString& pane)
    {
        const QString previousWorkspace = workspaceId;
        const QString previousPane = paneId;
        workspaceId = ws;
        paneId = pane;
        refresh();
        if (workspaceId != previousWorkspace)
            emit q->currentWorkspaceChanged(workspaceId);
        if (paneId != previousPane)
            emit q->currentAgentChanged(paneId);
    }

    void refresh()
    {
        syncTree();
        rebuildTabs();
        showCurrent();
    }

    void applyFonts()
    {
        q->setFont(theme::uiFont());
        q->setStyleSheet(consoleStyleSheet());
        tree->setFont(theme::uiFont());
        tabs->setFont(theme::monoFont(10));
        refreshCloseButtons();
        plusButton->setFont(theme::monoFont(10));
        reviewLabel->setFont(theme::monoFont(10));
        reviewButton->setFont(theme::monoFont(10));
        activityButton->setFont(theme::monoFont(10));
        newSpace->setFont(theme::monoFont(14));
        for (terminal::TerminalWidget* term : q->findChildren<terminal::TerminalWidget*>())
            term->setFont(theme::monoFont(10));
        applyMetrics();
        applyColumns();
        refresh();
        tree->doItemsLayout();
        tree->viewport()->update();
    }

    void applyMetrics()
    {
        collapsedStrip->setFixedWidth(theme::px(kCollapsedWidth));
        tabs->setFixedHeight(theme::px(kTabStripHeight) - 1);
        tabs->setIconSize(QSize(theme::px(kTabIconBase), theme::px(kTabIconBase)));
        tabStrip->setFixedHeight(theme::px(kTabStripHeight));
        newSpace->setFixedSize(theme::px(kToggleBase), theme::px(kToggleBase));
        for (QToolButton* toggle : q->findChildren<QToolButton*>(QStringLiteral("sidebarToggle")))
            sizeToggleButton(toggle);
    }

    void applySidebarState()
    {
        sidebar->setVisible(!sidebarCollapsed);
        collapsedStrip->setVisible(sidebarCollapsed);
        applyColumns();
    }

    void applyColumns()
    {
        const int leftMax = sidebarCollapsed ? theme::px(kCollapsedWidth) : theme::px(kMaxSidebarWidth);
        const int leftMin = sidebarCollapsed ? theme::px(kCollapsedWidth) : theme::px(kMinSidebarWidth);
        leftIsland->setMinimumWidth(leftMin);
        leftIsland->setMaximumWidth(leftMax);
        columns->handle(1)->setAttribute(Qt::WA_TransparentForMouseEvents, sidebarCollapsed);
        placeColumns();
    }

    void placeColumns()
    {
        const int total = columns->width() - columns->handleWidth();
        columnsPending = total < theme::px(kMinSidebarWidth) + kMainMinWidth;
        if (columnsPending)
            return;
        const int leftSize = sidebarCollapsed ? theme::px(kCollapsedWidth) : sidebarWidth;
        columns->setSizes({leftSize, total - leftSize});
    }

    static QString structureKeyOf(const model::Snapshot& state)
    {
        QStringList parts;
        for (const model::Workspace& ws : state.workspaces)
            parts << ws.id << ws.label;
        parts << QStringLiteral("|");
        for (const model::Agent& a : state.agents)
            parts << a.paneId << a.workspaceId << a.title;
        return parts.join(QLatin1Char('\n'));
    }

    void syncTree()
    {
        const QSignalBlocker blocker(tree);
        const QString key = structureKeyOf(snapshot);
        if (key != structure) {
            structure = key;
            rebuildTree();
        }
        refreshItems();
        selectCurrent();
    }

    void rebuildTree()
    {
        tree->clear();
        QHash<QString, QTreeWidgetItem*> spaceItems;
        std::vector<const model::Workspace*> sorted;
        for (const model::Workspace& ws : snapshot.workspaces)
            sorted.push_back(&ws);
        std::stable_sort(sorted.begin(), sorted.end(), [](const model::Workspace* a, const model::Workspace* b) {
            return sortKey(a->label) < sortKey(b->label);
        });
        for (const model::Workspace* ws : sorted) {
            QTreeWidgetItem* space = makeSpaceItem(tree, ws->id);
            spaceItems.insert(ws->id, space);
            if (panesOf(ws->id).isEmpty())
                addCreateRow(space, ws->id);
        }
        for (const model::Agent& a : snapshot.agents) {
            QTreeWidgetItem* space = spaceItems.value(a.workspaceId, nullptr);
            if (!space)
                continue;
            auto* item = new QTreeWidgetItem(space);
            item->setData(0, kIdRole, a.paneId);
            item->setData(0, kKindRole, static_cast<int>(RowKind::Agent));
        }
    }

    void addCreateRow(QTreeWidgetItem* space, const QString& ws)
    {
        auto* item = new QTreeWidgetItem(space);
        item->setText(0, QCoreApplication::translate("belka::app::ConsoleView", "Create agent"));
        item->setData(0, kIdRole, ws);
        item->setData(0, kKindRole, static_cast<int>(RowKind::Create));
    }

    void refreshItems()
    {
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem* top = tree->topLevelItem(i);
            applyItem(top);
            const QString id = top->data(0, kIdRole).toString();
            const bool open = expandedFor(id);
            if (top->isExpanded() != open)
                top->setExpanded(open);
            for (int j = 0; j < top->childCount(); ++j)
                applyItem(top->child(j));
        }
    }

    void applyItem(QTreeWidgetItem* item)
    {
        const QString id = item->data(0, kIdRole).toString();
        switch (kindOf(item->data(0, kKindRole))) {
        case RowKind::Space:
            applySpace(item, id);
            break;
        case RowKind::Agent:
            applyAgent(item, id);
            break;
        case RowKind::Create:
            break;
        }
    }

    void applySpace(QTreeWidgetItem* item, const QString& id)
    {
        const QList<model::Agent> agents = panesOf(id);
        model::AgentStatus urgent = model::AgentStatus::Unknown;
        int rank = -2;
        for (const model::Agent& a : agents) {
            if (urgency(a.status) > rank) {
                rank = urgency(a.status);
                urgent = a.status;
            }
        }
        const QString name = spaceLabel(id);
        const QString branch = branches.value(firstPaneOf(id));
        item->setText(0, name);
        item->setData(0, kLeadRole, name);
        item->setData(0, kRestRole, branch);
        item->setData(0, kChangesRole, sharedChangesText(agents));
        item->setData(0, kStatusRole, agents.isEmpty() ? -1 : static_cast<int>(urgent));
        item->setData(0, kCountRole, static_cast<int>(agents.size()));
        item->setToolTip(0, branch.isEmpty() ? name : name + QStringLiteral(" · ") + branch);
    }

    void applyAgent(QTreeWidgetItem* item, const QString& id)
    {
        const model::Agent* a = agent(id);
        if (!a)
            return;
        const bool waiting = a->status == model::AgentStatus::Working || a->status == model::AgentStatus::Blocked;
        const int changes = changeCounts.value(id);
        const bool ownChanges = !sameCwd(panesOf(a->workspaceId));
        const bool dead = !a->alive;
        QString state;
        if (dead)
            state = QCoreApplication::translate("belka::app::ConsoleView", "stopped");
        else if (waiting)
            state = statusName(a->status);
        item->setText(0, a->title);
        item->setData(0, kLeadRole, a->manager ? QCoreApplication::translate("belka::app::ConsoleView", "%1 · manager").arg(a->title) : a->title);
        item->setData(0, kRestRole, state);
        item->setData(0, kDeadRole, dead);
        item->setData(0, kPlainRole, plain() && a->agent.isEmpty());
        item->setData(0, kChangesRole, ownChanges && changes > 0 ? changesText(changes) : QString());
        item->setData(0, kStatusRole, static_cast<int>(a->status));
        item->setToolTip(0, a->title);
    }

    QString sharedChangesText(const QList<model::Agent>& agents) const
    {
        if (agents.isEmpty() || !sameCwd(agents))
            return {};
        const int changes = changeCounts.value(agents.first().paneId);
        return changes > 0 ? changesText(changes) : QString();
    }

    static bool sameCwd(const QList<model::Agent>& agents)
    {
        for (const model::Agent& a : agents) {
            if (a.cwd != agents.first().cwd)
                return false;
        }
        return true;
    }

    QString spaceLabel(const QString& ws) const
    {
        const model::Workspace* found = workspace(ws);
        return found ? found->label : ws;
    }

    QTreeWidgetItem* findItem(const QString& id) const
    {
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem* top = tree->topLevelItem(i);
            if (top->data(0, kIdRole).toString() == id)
                return top;
            for (int j = 0; j < top->childCount(); ++j) {
                if (top->child(j)->data(0, kIdRole).toString() == id)
                    return top->child(j);
            }
        }
        return nullptr;
    }

    void selectCurrent()
    {
        QTreeWidgetItem* target = paneId.isEmpty() ? findItem(workspaceId) : findItem(paneId);
        if (target)
            tree->setCurrentItem(target);
        else
            tree->clearSelection();
    }

    void chooseItem(QTreeWidgetItem* item)
    {
        const QString id = item->data(0, kIdRole).toString();
        switch (kindOf(item->data(0, kKindRole))) {
        case RowKind::Space:
            if (id == workspaceId)
                break;
            setExpandedState(id, true);
            q->selectWorkspace(id);
            break;
        case RowKind::Agent:
            q->selectAgent(id);
            focusAgentTerminal(id);
            break;
        case RowKind::Create:
            emit q->newAgentRequested(id);
            break;
        }
    }

    terminal::TerminalWidget* agentTerminal(const QString& pane) const
    {
        QWidget* view = agentViews.value(pane, nullptr);
        return view ? view->findChild<terminal::TerminalWidget*>() : nullptr;
    }

    TrustStep trustStep(const QString& pane) const
    {
        const model::Agent* a = agent(pane);
        terminal::TerminalWidget* term = agentTerminal(pane);
        if (!a || !term || a->blockedReason != QLatin1String("trust"))
            return TrustStep::None;
        return nextTrustStep(term->screenText());
    }

    void pressTrustEnter(const QString& pane)
    {
        agentTerminal(pane)->pressEnter();
        QTimer::singleShot(kTrustStepMs, q, [this, pane] { trustInProgress.remove(pane); });
    }

    void confirmFolderTrust(const QString& pane)
    {
        const TrustStep step = trustStep(pane);
        if (step == TrustStep::None || trustInProgress.contains(pane))
            return;
        trustInProgress.insert(pane);
        if (step == TrustStep::Confirm) {
            pressTrustEnter(pane);
            return;
        }
        if (step == TrustStep::MoveDown)
            agentTerminal(pane)->pressDown();
        else
            agentTerminal(pane)->typeText(QStringLiteral("1"));
        const TrustStep expected = step == TrustStep::MoveDown ? TrustStep::Confirm : TrustStep::TypeOne;
        QTimer::singleShot(kTrustStepMs, q, [this, pane, expected] {
            if (trustStep(pane) == expected)
                pressTrustEnter(pane);
            else
                trustInProgress.remove(pane);
        });
    }

    void focusAgentTerminal(const QString& pane)
    {
        QWidget* view = agentViews.value(pane, nullptr);
        if (!view)
            return;
        if (auto* term = view->findChild<terminal::TerminalWidget*>())
            term->setFocus();
    }

    void toggleItem(QTreeWidgetItem* item)
    {
        const bool open = !item->isExpanded();
        recordExpanded(item, open);
        item->setExpanded(open);
    }

    void recordExpanded(QTreeWidgetItem* item, bool open)
    {
        switch (kindOf(item->data(0, kKindRole))) {
        case RowKind::Space:
            if (!item->parent())
                setExpandedState(item->data(0, kIdRole).toString(), open);
            break;
        case RowKind::Agent:
        case RowKind::Create:
            break;
        }
    }

    void requestRename(bool space, const QString& id)
    {
        if (space)
            emit q->renameSpaceRequested(id);
        else
            emit q->renameAgentRequested(id);
    }

    void showMenu(const QPoint& pos)
    {
        QTreeWidgetItem* item = tree->itemAt(pos);
        if (!item || kindOf(item->data(0, kKindRole)) == RowKind::Create)
            return;
        const bool space = kindOf(item->data(0, kKindRole)) == RowKind::Space;
        const QString id = item->data(0, kIdRole).toString();
        auto* menu = new QMenu(tree);
        applyMenuStyle(menu);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        QAction* rename = menu->addAction(space ? QCoreApplication::translate("belka::app::ConsoleView", "Rename space") : QCoreApplication::translate("belka::app::ConsoleView", "Rename agent"));
        QObject::connect(rename, &QAction::triggered, tree, [this, space, id] { requestRename(space, id); });
        if (space && agentBackend && agentBackend->supportsSpaceConfig()) {
            QAction* configure = menu->addAction(QCoreApplication::translate("belka::app::ConsoleView", "Configure space…"));
            QObject::connect(configure, &QAction::triggered, tree, [this, id] { emit q->configureSpaceRequested(id); });
        }
        if (space && agentBackend && agentBackend->supportsSpaceClose()) {
            QAction* close = menu->addAction(QCoreApplication::translate("belka::app::ConsoleView", "Close space…"));
            QObject::connect(close, &QAction::triggered, tree, [this, id] { emit q->closeSpaceRequested(id); });
        }
        if (!space && agentBackend && agentBackend->supportsNotes()) {
            const model::Agent* row = agent(id);
            QAction* permission = menu->addAction(QCoreApplication::translate("belka::app::ConsoleView", "Can write to the General board"));
            permission->setCheckable(true);
            permission->setChecked(row && row->canWriteGeneral);
            QObject::connect(permission, &QAction::triggered, tree,
                             [this, id](bool checked) { setGeneralPermission(id, checked); });
        }
        if (!space && agentBackend && agentBackend->supportsAgentManager()) {
            const model::Agent* row = agent(id);
            const bool manager = row && row->manager;
            QAction* managerAction = menu->addAction(manager ? QCoreApplication::translate("belka::app::ConsoleView", "Unmark manager")
                                                             : QCoreApplication::translate("belka::app::ConsoleView", "Mark as space manager"));
            QObject::connect(managerAction, &QAction::triggered, tree,
                             [this, id, manager] { setManager(id, !manager); });
        }
        if (!space && agentBackend && agentBackend->supportsAgentManager()) {
            const model::Agent* row = agent(id);
            if (row && !row->agentCommand.isEmpty()) {
                QAction* saved = menu->addAction(QCoreApplication::translate("belka::app::ConsoleView", "Agent command: %1").arg(row->agentCommand));
                saved->setEnabled(false);
                QAction* forget = menu->addAction(QCoreApplication::translate("belka::app::ConsoleView", "Forget agent command"));
                QObject::connect(forget, &QAction::triggered, tree, [this, id] { forgetAgentCommand(id); });
            }
        }
        if (!space && plain()) {
            QAction* close = menu->addAction(QCoreApplication::translate("belka::app::ConsoleView", "Close terminal"));
            QObject::connect(close, &QAction::triggered, tree, [this, id] { closeTerminal(id); });
        }
        menu->popup(tree->viewport()->mapToGlobal(pos));
    }

    void forgetAgentCommand(const QString& pane)
    {
        if (!agentBackend)
            return;
        const QPointer<ConsoleView> owner(q);
        agentBackend->forgetAgentCommand(pane, [owner](bool ok, const QString&, const QString& error) {
            if (!ok && owner)
                showNotice(owner, QCoreApplication::translate("belka::app::ConsoleView", "Agent command"), error, DialogTone::Warning);
        });
    }

    void setManager(const QString& pane, bool manager)
    {
        if (!agentBackend)
            return;
        const QPointer<ConsoleView> owner(q);
        agentBackend->setTerminalManager(pane, manager, [owner](bool ok, const QString&, const QString& error) {
            if (!ok && owner)
                showNotice(owner, QCoreApplication::translate("belka::app::ConsoleView", "Space manager"), error, DialogTone::Warning);
        });
    }

    void setGeneralPermission(const QString& pane, bool canWrite)
    {
        if (!agentBackend)
            return;
        const QPointer<ConsoleView> owner(q);
        agentBackend->setTerminalPermissions(pane, canWrite, [owner](bool ok, const QString&, const QString& error) {
            if (!ok && owner)
                showNotice(owner, QCoreApplication::translate("belka::app::ConsoleView", "General board"), error, DialogTone::Warning);
        });
    }

    struct TabEntry {
        QString key;
        QIcon icon;
        int look = 0;
        QString text;
        bool dim = false;
        bool enabled = true;
        QString tooltip;
    };
    QList<TabEntry> shownTabs;

    QList<TabEntry> tabEntries() const
    {
        constexpr int kNoIcon = -1;
        constexpr int kPlusLook = -2;
        QList<TabEntry> entries;
        for (const model::Agent& a : panesOf(workspaceId)) {
            const bool shell = plain() && a.agent.isEmpty();
            const int look = shell ? 1000 + !a.alive : static_cast<int>(a.status);
            entries.append({a.paneId, shell ? terminalIcon(!a.alive) : statusDot(a.status), look,
                            a.alive ? a.title : QCoreApplication::translate("belka::app::ConsoleView", "%1 · stopped").arg(a.title), !a.alive, true, {}});
        }
        const bool shellEntry = !plain() && !workspaceId.isEmpty();
        if (shellEntry)
            entries.append({QString(), {}, kNoIcon, QCoreApplication::translate("belka::app::ConsoleView", "Local shell"), false, true, {}});
        if (!paneId.isEmpty() || shellEntry)
            entries.append({QStringLiteral("+"), {}, kPlusLook, QCoreApplication::translate("belka::app::ConsoleView", "+ Terminal"), false,
                            !workspaceId.isEmpty(), QCoreApplication::translate("belka::app::ConsoleView", "New terminal in this space")});
        return entries;
    }

    bool tabsMatch(const QList<TabEntry>& entries) const
    {
        if (entries.size() != tabs->count())
            return false;
        for (int i = 0; i < entries.size(); ++i) {
            if (tabs->tabData(i).toString() != entries[i].key)
                return false;
        }
        return true;
    }

    // Qt refreshes the bar on every tab change and scrolls back to the current tab,
    // so only the fields that changed are written.
    void updateTab(int index, const TabEntry& e, const TabEntry& shown)
    {
        if (e.look != shown.look)
            tabs->setTabIcon(index, e.icon);
        if (e.text != shown.text)
            tabs->setTabText(index, e.text);
        if (e.dim != shown.dim)
            tabs->setTabTextColor(index, e.dim ? theme::textDim : QColor());
        if (e.tooltip != shown.tooltip)
            tabs->setTabToolTip(index, e.tooltip);
        if (e.enabled != shown.enabled)
            tabs->setTabEnabled(index, e.enabled);
    }

    bool closableTab(const QString& key) const
    {
        return plain() && !key.isEmpty() && key != QLatin1String("+");
    }

    void syncCloseButton(int index, const QString& key)
    {
        QWidget* current = tabs->tabButton(index, QTabBar::RightSide);
        if (!closableTab(key)) {
            if (current)
                tabs->setTabButton(index, QTabBar::RightSide, nullptr);
            return;
        }
        if (current)
            return;
        auto* button = new TabCloseButton(tabs);
        QObject::connect(button, &QToolButton::clicked, tabs, [this, key] { closeTerminal(key); });
        tabs->setTabButton(index, QTabBar::RightSide, button);
    }

    void refreshCloseButtons()
    {
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* button = dynamic_cast<TabCloseButton*>(tabs->tabButton(i, QTabBar::RightSide)))
                button->restyle(button->underMouse());
        }
    }

    void rebuildTabs()
    {
        const QSignalBlocker blocker(tabs);
        const QList<TabEntry> entries = tabEntries();
        if (tabsMatch(entries)) {
            for (int i = 0; i < entries.size(); ++i)
                updateTab(i, entries[i], shownTabs[i]);
        } else {
            while (tabs->count() > 0)
                tabs->removeTab(0);
            for (const TabEntry& e : entries) {
                const int index = tabs->addTab(e.icon, e.text);
                tabs->setTabData(index, e.key);
                tabs->setTabTextColor(index, e.dim ? theme::textDim : QColor());
                tabs->setTabToolTip(index, e.tooltip);
                tabs->setTabEnabled(index, e.enabled);
            }
        }
        shownTabs = entries;
        for (int i = 0; i < entries.size(); ++i)
            syncCloseButton(i, entries[i].key);

        int target = -1;
        for (int i = 0; i < entries.size(); ++i) {
            if (entries[i].key == paneId) {
                target = i;
                break;
            }
        }
        if (tabs->currentIndex() != target)
            tabs->setCurrentIndex(target);

        const bool plusAsTab = !entries.isEmpty() && entries.last().key == QLatin1String("+");
        plusButton->setVisible(!plusAsTab);
        plusButton->setEnabled(!workspaceId.isEmpty());
        tabs->setVisible(tabs->count() > 0);
    }

    void showCurrent()
    {
        const model::Agent* current = agent(paneId);
        QWidget* view = nullptr;
        if (snapshot.workspaces.isEmpty()) {
            view = noSpacesView();
        } else if (paneId.isEmpty()) {
            if (!plain())
                view = shellView(workspaceId);
            else if (hasWorkspace(workspaceId))
                view = noTerminalsView();
        } else if (current && !current->alive) {
            retireFrom(agentViews, paneId);
            view = deadView(paneId);
            view->findChild<QPushButton*>(QStringLiteral("deadResume"))
                ->setVisible(!current->agentSession.isEmpty());
        } else {
            retireFrom(deadViews, paneId);
            view = agentView(paneId);
        }
        if (view)
            views->setCurrentWidget(view);

        const bool folderTrust = current && current->blockedReason == QLatin1String("trust");
        trustPane = folderTrust ? paneId : QString();
        trustBanner->setVisible(folderTrust);
        blockedBanner->setVisible(current && current->status == model::AgentStatus::Blocked && !folderTrust);

        shellBanner->setVisible(!plain() && paneId.isEmpty() && hasWorkspace(workspaceId) && !shellNoticeDismissed);

        const bool showMcp = current && current->alive && !current->agent.isEmpty() && !current->mcpConnected
                             && !mcpHiddenSpaces().contains(workspaceId);
        mcpBar->setVisible(showMcp);
        const bool install = mcp::installNeeded();
        mcpText->setText(install ? mcp::installNoticeText() + QLatin1Char(' ') + mcp::installCommandText()
                                 : QCoreApplication::translate("belka::app::ConsoleView", "Set up MCP through the agent: not connected to Belka yet."));
        mcpSend->setVisible(!install);
        mcpSend->setEnabled(current && current->status != model::AgentStatus::Blocked);

        const int changes = changeCounts.value(paneId);
        const int activities = activityCounts.value(paneId);
        const bool activitySupported = agentBackend && agentBackend->supportsActivities();
        const bool showReview = current && (changes > 0 || (activitySupported && activities > 0));
        reviewBar->setVisible(showReview);
        if (!showReview)
            return;
        reviewLabel->setVisible(changes > 0);
        reviewButton->setVisible(changes > 0);
        if (changes > 0)
            reviewLabel->setText(QCoreApplication::translate("belka::app::ConsoleView", "%1 in %2").arg(filesText(changes), worktreePaths.value(paneId)));
        activityButton->setVisible(activitySupported);
        activityButton->setText(activities > 0 ? QCoreApplication::translate("belka::app::ConsoleView", "View activities (%1)").arg(activities)
                                               : QCoreApplication::translate("belka::app::ConsoleView", "View activities"));
    }

    QWidget* agentView(const QString& pane)
    {
        if (QWidget* existing = agentViews.value(pane, nullptr))
            return existing;
        if (!agent(pane))
            return nullptr;

        const QStringList command = attachCommand ? attachCommand(pane) : QStringList();
        QWidget* view = attachEnabled && !command.isEmpty()
            ? makeTerminal(command.first(), command.mid(1), QString())
            : makePlaceholder(QCoreApplication::translate("belka::app::ConsoleView", "attach off: %1").arg(pane));
        agentViews.insert(pane, view);
        views->addWidget(view);
        return view;
    }

    QWidget* shellView(const QString& ws)
    {
        if (ws.isEmpty())
            return nullptr;
        if (QWidget* existing = shellViews.value(ws, nullptr))
            return existing;
        if (!hasWorkspace(ws))
            return nullptr;

        QWidget* view = attachEnabled
            ? makeTerminal(defaultShellCommand(), {}, firstCwdOf(ws))
            : makePlaceholder(QCoreApplication::translate("belka::app::ConsoleView", "shell off: %1").arg(ws));
        shellViews.insert(ws, view);
        views->addWidget(view);
        return view;
    }

    QWidget* noSpacesView()
    {
        if (noSpaces)
            return noSpaces;
        noSpaces = new QWidget;
        auto* layout = new QVBoxLayout(noSpaces);
        layout->setContentsMargins(24, 24, 24, 24);
        layout->setSpacing(10);
        auto* title = new QLabel(QCoreApplication::translate("belka::app::ConsoleView", "No space yet"));
        title->setObjectName(QStringLiteral("emptyTitle"));
        title->setAlignment(Qt::AlignCenter);
        auto* hint = new QLabel(QCoreApplication::translate("belka::app::ConsoleView", "A space groups the terminals of a project."));
        hint->setObjectName(QStringLiteral("emptyText"));
        hint->setAlignment(Qt::AlignCenter);
        auto* create = new QPushButton(QCoreApplication::translate("belka::app::ConsoleView", "Create space"));
        create->setObjectName(QStringLiteral("createSpaceButton"));
        create->setCursor(Qt::PointingHandCursor);
        layout->addStretch(1);
        layout->addWidget(title);
        layout->addWidget(hint);
        layout->addWidget(create, 0, Qt::AlignHCenter);
        layout->addStretch(1);
        QObject::connect(create, &QPushButton::clicked, noSpaces, [this] { emit q->newSpaceRequested(); });
        views->addWidget(noSpaces);
        return noSpaces;
    }

    QWidget* noTerminalsView()
    {
        if (noTerminals)
            return noTerminals;
        noTerminals = new QWidget;
        auto* layout = new QVBoxLayout(noTerminals);
        layout->setContentsMargins(24, 24, 24, 24);
        layout->setSpacing(10);
        auto* title = new QLabel(QCoreApplication::translate("belka::app::ConsoleView", "No terminal in this space"));
        title->setObjectName(QStringLiteral("emptyTitle"));
        title->setAlignment(Qt::AlignCenter);
        auto* add = new QPushButton(QCoreApplication::translate("belka::app::ConsoleView", "New terminal"));
        add->setObjectName(QStringLiteral("newTerminalButton"));
        add->setCursor(Qt::PointingHandCursor);
        layout->addStretch(1);
        layout->addWidget(title);
        layout->addWidget(add, 0, Qt::AlignHCenter);
        layout->addStretch(1);
        QObject::connect(add, &QPushButton::clicked, noTerminals, [this] { emit q->newAgentRequested(workspaceId); });
        views->addWidget(noTerminals);
        return noTerminals;
    }

    QWidget* deadView(const QString& pane)
    {
        if (QWidget* existing = deadViews.value(pane, nullptr))
            return existing;
        auto* view = new QWidget;
        auto* layout = new QVBoxLayout(view);
        layout->setContentsMargins(24, 24, 24, 24);
        layout->setSpacing(10);
        auto* title = new QLabel(QCoreApplication::translate("belka::app::ConsoleView", "This terminal stopped."));
        title->setObjectName(QStringLiteral("emptyTitle"));
        title->setAlignment(Qt::AlignCenter);
        auto* message = new QLabel;
        message->setObjectName(QStringLiteral("emptyText"));
        message->setAlignment(Qt::AlignCenter);
        message->setWordWrap(true);
        auto* reopen = new QPushButton(QCoreApplication::translate("belka::app::ConsoleView", "Reopen"));
        reopen->setObjectName(QStringLiteral("reopenButton"));
        reopen->setCursor(Qt::PointingHandCursor);
        auto* resume = new QPushButton(QCoreApplication::translate("belka::app::ConsoleView", "Resume Claude session"));
        resume->setObjectName(QStringLiteral("deadResume"));
        resume->setCursor(Qt::PointingHandCursor);
        layout->addStretch(1);
        layout->addWidget(title);
        layout->addWidget(message);
        layout->addWidget(reopen, 0, Qt::AlignHCenter);
        layout->addWidget(resume, 0, Qt::AlignHCenter);
        layout->addStretch(1);
        const QPointer<QLabel> feedback(message);
        QObject::connect(reopen, &QPushButton::clicked, view,
                         [this, pane, feedback] { reopenTerminal(pane, false, feedback); });
        QObject::connect(resume, &QPushButton::clicked, view,
                         [this, pane, feedback] { reopenTerminal(pane, true, feedback); });
        deadViews.insert(pane, view);
        views->addWidget(view);
        return view;
    }

    void reopenTerminal(const QString& pane, bool resume, const QPointer<QLabel>& feedback)
    {
        if (!agentBackend)
            return;
        if (feedback)
            feedback->clear();
        agentBackend->restartTerminal(pane, resume, [feedback](bool ok, const QString&, const QString& error) {
            if (feedback && !ok)
                feedback->setText(error);
        });
    }

    void closeTerminal(const QString& pane)
    {
        if (!agentBackend)
            return;
        ConfirmRequest request;
        request.title = QCoreApplication::translate("belka::app::ConsoleView", "Close terminal");
        request.text = QCoreApplication::translate("belka::app::ConsoleView", "The process will be stopped.");
        request.confirmText = QCoreApplication::translate("belka::app::ConsoleView", "Close terminal");
        request.tone = DialogTone::Danger;
        if (!askConfirmation(q, request))
            return;
        const QPointer<ConsoleView> owner(q);
        agentBackend->closeTerminal(pane, [owner](bool ok, const QString&, const QString& error) {
            if (!ok && owner)
                showNotice(owner, QCoreApplication::translate("belka::app::ConsoleView", "Close terminal"), error, DialogTone::Warning);
        });
    }

    void retireFrom(QHash<QString, QWidget*>& map, const QString& key)
    {
        if (QWidget* view = map.take(key))
            retire(view);
    }

    void retire(QWidget* view)
    {
        views->removeWidget(view);
        if (auto* term = view->findChild<terminal::TerminalWidget*>())
            term->terminate();
        view->deleteLater();
    }

    void retireVanished(QHash<QString, QWidget*>& map)
    {
        for (auto it = map.begin(); it != map.end();) {
            if (agent(it.key())) {
                ++it;
            } else {
                retire(it.value());
                it = map.erase(it);
            }
        }
    }

    void dropVanishedViews()
    {
        retireVanished(agentViews);
        retireVanished(deadViews);
        for (auto it = shellViews.begin(); it != shellViews.end();) {
            if (hasWorkspace(it.key())) {
                ++it;
            } else {
                retire(it.value());
                it = shellViews.erase(it);
            }
        }
    }
};

ConsoleView::ConsoleView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>(this))
{
    setObjectName(QStringLiteral("console"));
    setFont(theme::uiFont());
    setStyleSheet(consoleStyleSheet());

    d->sidebar = styledWidget(QStringLiteral("sidebar"));
    auto* sideLayout = new QVBoxLayout(d->sidebar);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(0);

    auto* islandHeader = styledWidget(QStringLiteral("consoleHeader"));
    auto* headerLayout = new QHBoxLayout(islandHeader);
    headerLayout->setContentsMargins(12, 8, 6, 8);
    auto* islandTitle = new QLabel(tr("Spaces"));
    islandTitle->setObjectName(QStringLiteral("islandTitle"));
    headerLayout->addWidget(islandTitle);
    headerLayout->addStretch();
    d->newSpace = newSpaceButton();
    headerLayout->addWidget(d->newSpace);
    sideLayout->addWidget(islandHeader);

    auto* separatorHolder = new QWidget;
    auto* separatorLayout = new QHBoxLayout(separatorHolder);
    separatorLayout->setContentsMargins(6, 0, 6, 0);
    separatorLayout->setSpacing(0);
    auto* separator = styledWidget(QStringLiteral("headerSeparator"));
    separator->setFixedHeight(1);
    separatorLayout->addWidget(separator);
    sideLayout->addWidget(separatorHolder);

    d->tree = new ConsoleTree;
    d->tree->setObjectName(QStringLiteral("consoleTree"));
    d->tree->setColumnCount(1);
    d->tree->setHeaderHidden(true);
    d->tree->setRootIsDecorated(false);
    d->tree->setIndentation(16);
    d->tree->setUniformRowHeights(false);
    d->tree->setExpandsOnDoubleClick(false);
    d->tree->setFrameShape(QFrame::NoFrame);
    d->tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d->tree->setSelectionMode(QAbstractItemView::SingleSelection);
    d->tree->setItemDelegate(new TreeRowDelegate(d->tree));
    d->tree->setContextMenuPolicy(Qt::CustomContextMenu);
    sideLayout->addWidget(d->tree, 1);

    d->collapsedStrip = styledWidget(QStringLiteral("collapsedStrip"));
    auto* stripLayout = new QVBoxLayout(d->collapsedStrip);
    stripLayout->setContentsMargins(2, 3, 1, 0);
    stripLayout->setSpacing(0);
    auto* expandButton = toggleButton(icons::Icon::SidebarExpand, tr("Show list (Ctrl+Shift+B)"));
    stripLayout->addWidget(expandButton);
    stripLayout->addStretch();

    auto* main = new QWidget;
    auto* mainLayout = new QVBoxLayout(main);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    d->tabs = new QTabBar;
    d->tabs->setObjectName(QStringLiteral("consoleTabs"));
    d->tabs->setFont(theme::monoFont(10));
    d->tabs->setExpanding(false);
    d->tabs->setUsesScrollButtons(true);
    for (QToolButton* arrow : d->tabs->findChildren<QToolButton*>()) {
        QPalette palette = arrow->palette();
        palette.setColor(QPalette::ButtonText, QColor(0xC8, 0xCC, 0xD4));
        palette.setColor(QPalette::WindowText, QColor(0xC8, 0xCC, 0xD4));
        arrow->setPalette(palette);
    }
    d->tabs->setDrawBase(false);
    d->tabStrip = styledWidget(QStringLiteral("tabStrip"));
    auto* tabStripLayout = new QHBoxLayout(d->tabStrip);
    tabStripLayout->setContentsMargins(0, 0, 0, 0);
    tabStripLayout->setSpacing(0);
    tabStripLayout->addWidget(d->tabs);
    d->plusButton = new QToolButton;
    d->plusButton->setObjectName(QStringLiteral("tabStripPlus"));
    d->plusButton->setFont(theme::monoFont(10));
    d->plusButton->setText(tr("+ Terminal"));
    d->plusButton->setToolTip(tr("New terminal in this space"));
    d->plusButton->setCursor(Qt::PointingHandCursor);
    d->plusButton->setVisible(false);
    tabStripLayout->addWidget(d->plusButton);
    tabStripLayout->addStretch();
    mainLayout->addWidget(d->tabStrip);

    d->blockedBanner = new QLabel(tr("Agent waiting for permission. Answer in its own terminal."));
    d->blockedBanner->setObjectName(QStringLiteral("blockedBanner"));
    d->blockedBanner->setVisible(false);
    mainLayout->addWidget(d->blockedBanner);

    d->trustBanner = new QWidget;
    d->trustBanner->setObjectName(QStringLiteral("trustBanner"));
    auto* trustLayout = new QHBoxLayout(d->trustBanner);
    trustLayout->setContentsMargins(0, 0, 0, 0);
    trustLayout->setSpacing(0);
    auto* trustText = new QLabel(tr("Claude Code is asking whether to trust this folder."));
    trustText->setObjectName(QStringLiteral("trustBannerText"));
    d->trustButton = new QPushButton(tr("Trust"));
    d->trustButton->setObjectName(QStringLiteral("trustButton"));
    trustLayout->addWidget(trustText, 1);
    trustLayout->addWidget(d->trustButton);
    d->trustBanner->setVisible(false);
    mainLayout->addWidget(d->trustBanner);

    d->shellBanner = styledWidget(QStringLiteral("shellBanner"));
    auto* shellBannerLayout = new QHBoxLayout(d->shellBanner);
    shellBannerLayout->setContentsMargins(0, 0, 4, 0);
    shellBannerLayout->setSpacing(0);
    auto* shellBannerText = new QLabel(tr("Local shell: what runs here is not kept on the server and closes with Belka. For an agent, use the +."));
    shellBannerText->setObjectName(QStringLiteral("shellBannerText"));
    d->shellBannerClose = new QToolButton;
    d->shellBannerClose->setObjectName(QStringLiteral("shellBannerClose"));
    d->shellBannerClose->setText(QStringLiteral("x"));
    d->shellBannerClose->setToolTip(tr("Hide until Belka restarts"));
    shellBannerLayout->addWidget(shellBannerText, 1);
    shellBannerLayout->addWidget(d->shellBannerClose);
    d->shellBanner->setVisible(false);
    mainLayout->addWidget(d->shellBanner);

    d->views = new QStackedWidget;
    mainLayout->addWidget(d->views, 1);

    d->reviewBar = new QWidget;
    d->reviewBar->setObjectName(QStringLiteral("reviewBar"));
    auto* reviewLayout = new QHBoxLayout(d->reviewBar);
    reviewLayout->setContentsMargins(12, 6, 12, 6);
    d->reviewLabel = new QLabel;
    d->reviewLabel->setObjectName(QStringLiteral("reviewLabel"));
    d->reviewLabel->setFont(theme::monoFont(10));
    d->reviewButton = new QPushButton(tr("Review changes"));
    d->reviewButton->setObjectName(QStringLiteral("reviewButton"));
    d->reviewButton->setFont(theme::monoFont(10));
    d->activityButton = new QPushButton(tr("View activities"));
    d->activityButton->setObjectName(QStringLiteral("activityButton"));
    d->activityButton->setFont(theme::monoFont(10));
    d->activityButton->setCursor(Qt::PointingHandCursor);
    reviewLayout->addWidget(d->reviewLabel);
    reviewLayout->addStretch();
    reviewLayout->addWidget(d->reviewButton);
    reviewLayout->insertWidget(reviewLayout->indexOf(d->reviewButton), d->activityButton);
    d->reviewBar->setVisible(false);
    mainLayout->addWidget(d->reviewBar);

    d->mcpBar = new QWidget;
    d->mcpBar->setObjectName(QStringLiteral("mcpSetupBar"));
    d->mcpBar->setStyleSheet(QStringLiteral(
        "QWidget#mcpSetupBar { background: #2B2D30; border-top: 1px solid #393B40; }"
        "QLabel { color: #C8CCD4; }"
        "QPushButton { background: #343B47; color: #C8CCD4; border: none; border-radius: 4px; padding: 4px 10px; }"
        "QPushButton:hover { background: #4A5466; }"
        "QPushButton#mcpSetupSend { background: %1; color: %2; font-weight: bold; }"
        "QPushButton#mcpSetupSend:hover { background: %3; }"
        "QPushButton#mcpSetupSend:disabled { background: #343B47; color: #7F8691; }")
        .arg(theme::accent().name(), theme::accentText().name(), theme::accentHover().name()));
    auto* mcpLayout = new QHBoxLayout(d->mcpBar);
    mcpLayout->setContentsMargins(12, 6, 12, 6);
    d->mcpText = new QLabel(tr("Set up MCP through the agent: not connected to Belka yet."));
    d->mcpText->setWordWrap(true);
    d->mcpSend = new QPushButton(tr("Send to agent"));
    d->mcpSend->setObjectName(QStringLiteral("mcpSetupSend"));
    d->mcpSend->setCursor(Qt::PointingHandCursor);
    d->mcpCopy = new QPushButton(tr("Copy"));
    d->mcpCopy->setObjectName(QStringLiteral("mcpSetupCopy"));
    d->mcpCopy->setCursor(Qt::PointingHandCursor);
    d->mcpLater = new QPushButton(tr("Not now"));
    d->mcpLater->setObjectName(QStringLiteral("mcpSetupLater"));
    d->mcpLater->setCursor(Qt::PointingHandCursor);
    mcpLayout->addWidget(d->mcpText, 1);
    mcpLayout->addWidget(d->mcpSend);
    mcpLayout->addWidget(d->mcpCopy);
    mcpLayout->addWidget(d->mcpLater);
    d->mcpBar->setVisible(false);
    mainLayout->addWidget(d->mcpBar);

    d->leftPane = new QWidget;
    auto* leftLayout = new QHBoxLayout(d->leftPane);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftLayout->addWidget(d->sidebar);
    leftLayout->addWidget(d->collapsedStrip);

    d->columns = new ColumnSplitter(Qt::Horizontal);
    d->columns->setObjectName(QStringLiteral("consoleColumns"));
    d->leftIsland = new Island(d->leftPane);
    auto* mainIsland = new Island(main);
    mainIsland->setMinimumWidth(kMainMinWidth);

    d->columns->setHandleWidth(theme::islandGap);
    d->columns->addWidget(d->leftIsland);
    d->columns->addWidget(mainIsland);
    d->columns->setCollapsible(0, false);
    d->columns->setCollapsible(1, false);
    d->columns->setStretchFactor(1, 1);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(theme::islandGap, theme::islandGap, theme::islandGap, theme::islandGap);
    root->setSpacing(0);
    root->addWidget(d->columns);

    d->sidebarWidth = qBound(theme::px(kMinSidebarWidth),
                             sidebarSettings().value(kSidebarWidthKey, kSidebarWidth).toInt(),
                             theme::px(kMaxSidebarWidth));
    d->sidebarCollapsed = sidebarSettings().value(kSidebarCollapsedKey, false).toBool();
    d->applySidebarState();
    d->columns->setAfterResize([p = d.get()] {
        if (p->columnsPending)
            p->placeColumns();
    });

    auto* toggleShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+B")), this);
    toggleShortcut->setContext(Qt::WidgetWithChildrenShortcut);

    d->applyMetrics();
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged, this,
            [this] { d->applyFonts(); });
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this,
            [this] { setStyleSheet(consoleStyleSheet()); });
    connect(d->newSpace, &QToolButton::clicked, this, &ConsoleView::newSpaceRequested);
    connect(d->tree, &QTreeWidget::itemClicked, this,
            [this](QTreeWidgetItem* item, int) { d->chooseItem(item); });
    connect(d->tree, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem* item, int) { d->chooseItem(item); });
    connect(d->tree, &QTreeWidget::itemExpanded, this,
            [this](QTreeWidgetItem* item) { d->recordExpanded(item, true); });
    connect(d->tree, &QTreeWidget::itemCollapsed, this,
            [this](QTreeWidgetItem* item) { d->recordExpanded(item, false); });
    d->tree->onToggle = [p = d.get()](QTreeWidgetItem* item) { p->toggleItem(item); };
    d->tree->onRename = [p = d.get()](QTreeWidgetItem* item) {
        const RowKind kind = kindOf(item->data(0, kKindRole));
        if (kind != RowKind::Create)
            p->requestRename(kind == RowKind::Space, item->data(0, kIdRole).toString());
    };
    d->tree->onClose = [this](QTreeWidgetItem* item) {
        emit closeSpaceRequested(item->data(0, kIdRole).toString());
    };
    connect(d->tree, &QWidget::customContextMenuRequested, this,
            [p = d.get()](const QPoint& pos) { p->showMenu(pos); });
    new DoubleClickWatcher(d->tabs, [p = d.get()](const QPoint& pos) {
        const int index = p->tabs->tabAt(pos);
        if (index < 0)
            return;
        const QString pane = p->tabs->tabData(index).toString();
        if (pane.isEmpty() || pane == QLatin1String("+"))
            return;
        emit p->q->renameAgentRequested(pane);
    });
    connect(d->tabs, &QTabBar::tabBarClicked, this,
            [this](int index) {
                const QString data = d->tabs->tabData(index).toString();
                if (data == QLatin1String("+")) {
                    QTimer::singleShot(0, this, [this] { d->rebuildTabs(); });
                    emit newAgentRequested(d->workspaceId);
                    return;
                }
                selectAgent(data);
            });
    connect(d->plusButton, &QToolButton::clicked, this, [this] { emit newAgentRequested(d->workspaceId); });
    connect(d->reviewButton, &QPushButton::clicked, this, [this] { emit reviewRequested(d->paneId); });
    connect(d->activityButton, &QPushButton::clicked, this, [this] { emit activitiesRequested(d->paneId); });
    connect(d->mcpSend, &QPushButton::clicked, this, [this] { emit mcpPromptRequested(d->paneId); });
    connect(d->mcpCopy, &QPushButton::clicked, this, [this] {
        if (mcp::installNeeded()) {
            QGuiApplication::clipboard()->setText(mcp::installCommandText());
            return;
        }
        const model::Agent* current = d->agent(d->paneId);
        QGuiApplication::clipboard()->setText(
            mcp::agentSetupPromptText(mcp::launcher(), current ? current->agent : QString()));
    });
    connect(d->mcpLater, &QPushButton::clicked, this, [this] {
        hideMcpSetup(d->workspaceId);
        d->mcpBar->setVisible(false);
    });
    connect(d->trustButton, &QPushButton::clicked, this, [this] { d->confirmFolderTrust(d->trustPane); });
    connect(d->shellBannerClose, &QToolButton::clicked, this, [this] {
        d->shellNoticeDismissed = true;
        d->shellBanner->setVisible(false);
    });
    connect(expandButton, &QToolButton::clicked, this, [this] { setSidebarCollapsed(false); });
    connect(toggleShortcut, &QShortcut::activated, this, [this] { setSidebarCollapsed(!d->sidebarCollapsed); });
    connect(d->columns, &QSplitter::splitterMoved, this, [this] {
        if (d->sidebarCollapsed)
            return;
        d->sidebarWidth = d->columns->sizes().first();
        QSettings settings = sidebarSettings();
        settings.setValue(kSidebarWidthKey, d->sidebarWidth);
    });
}

ConsoleView::~ConsoleView() = default;

void ConsoleView::setAttachEnabled(bool enabled)
{
    d->attachEnabled = enabled;
}

void ConsoleView::setAttachCommand(std::function<QStringList(const QString& paneId)> command)
{
    d->attachCommand = std::move(command);
}

void ConsoleView::setBackend(backend::AgentBackend* agentBackend)
{
    d->agentBackend = agentBackend;
    d->tree->closable = agentBackend && agentBackend->supportsSpaceClose();
    if (agentBackend) {
        d->attachCommand = [agentBackend](const QString& pane) { return agentBackend->attachCommand(pane); };
    }
    d->refresh();
}

void ConsoleView::setSnapshot(const model::Snapshot& snapshot)
{
    const QSet<QString> blockedBefore = d->blockedPanes();
    const QStringList spacesBefore = d->spaceOrderInTree();
    const bool firstSnapshot = d->snapshot.workspaces.isEmpty();
    d->snapshot = snapshot;
    d->dropVanishedViews();
    if (!firstSnapshot)
        d->expandNewlyBlocked(blockedBefore);

    QString ws = d->hasWorkspace(d->workspaceId)
        ? d->workspaceId
        : d->neighborSpace(spacesBefore, d->workspaceId);
    if (d->hasWorkspace(d->pendingWorkspace)) {
        ws = d->pendingWorkspace;
        d->pendingWorkspace.clear();
    }
    d->moveTo(ws, d->paneAfterSnapshot(ws));
}

void ConsoleView::setAgentsChanged(const model::Snapshot& snapshot, const QSet<QString>& paneIds)
{
    if (Private::structureKeyOf(snapshot) != d->structure) {
        setSnapshot(snapshot);
        return;
    }
    const QSet<QString> blockedBefore = d->blockedPanes();
    const bool currentChanged = paneIds.contains(d->paneId);
    d->snapshot = snapshot;
    d->expandNewlyBlocked(blockedBefore);
    {
        const QSignalBlocker blocker(d->tree);
        d->refreshItems();
    }
    d->rebuildTabs();
    if (currentChanged)
        d->showCurrent();
}

void ConsoleView::setAgentStatus(const QString& paneId, model::AgentStatus status)
{
    const QSet<QString> blockedBefore = d->blockedPanes();
    for (model::Agent& a : d->snapshot.agents) {
        if (a.paneId == paneId)
            a.status = status;
    }
    d->expandNewlyBlocked(blockedBefore);
    d->refresh();
}

void ConsoleView::setChangeCounts(const QHash<QString, int>& changedFilesByPane)
{
    d->changeCounts = changedFilesByPane;
    d->refresh();
}

void ConsoleView::setActivityCounts(const QHash<QString, int>& activitiesByPane)
{
    d->activityCounts = activitiesByPane;
    d->refresh();
}

void ConsoleView::setBranches(const QHash<QString, QString>& branchByPane)
{
    d->branches = branchByPane;
    d->refresh();
}

void ConsoleView::setWorktreePaths(const QHash<QString, QString>& worktreeByPane)
{
    d->worktreePaths = worktreeByPane;
    d->refresh();
}

QString ConsoleView::currentWorkspaceId() const
{
    return d->workspaceId;
}

QString ConsoleView::currentPaneId() const
{
    return d->paneId;
}

void ConsoleView::selectWorkspace(const QString& workspaceId)
{
    if (!d->hasWorkspace(workspaceId)) {
        d->pendingWorkspace = workspaceId;
        return;
    }
    d->pendingWorkspace.clear();
    d->moveTo(workspaceId, d->firstPaneOf(workspaceId));
}

void ConsoleView::selectAgent(const QString& paneId)
{
    if (paneId.isEmpty()) {
        d->moveTo(d->workspaceId, QString());
        return;
    }
    if (const model::Agent* a = d->agent(paneId))
        d->moveTo(a->workspaceId, paneId);
}

void ConsoleView::setSidebarCollapsed(bool collapsed)
{
    if (d->sidebarCollapsed == collapsed)
        return;
    d->sidebarCollapsed = collapsed;
    d->applySidebarState();
    QSettings settings = sidebarSettings();
    settings.setValue(kSidebarCollapsedKey, collapsed);
    emit sidebarCollapsedChanged(collapsed);
}

bool ConsoleView::isSidebarCollapsed() const
{
    return d->sidebarCollapsed;
}

}
