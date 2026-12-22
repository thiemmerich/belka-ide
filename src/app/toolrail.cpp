#include "toolrail.h"

#include "icons.h"
#include "theme/theme.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace belka::app {

namespace {

constexpr int kRailWidth = 48;
constexpr int kButtonSize = 40;
constexpr int kMargin = 4;
constexpr int kSpacing = 6;
constexpr int kIconSize = 24;
constexpr int kBadgeHeight = 16;
constexpr int kBadgeInset = 2;
constexpr int kBadgePadding = 8;
constexpr qreal kDotInset = 8;
constexpr qreal kDotRadius = 4;

const QColor kIconIdle{0x9D, 0xA0, 0xA8};
const QColor kIconActive{0xFF, 0xFF, 0xFF};
const QColor kBadgeText{0x1E, 0x1F, 0x22};

icons::Icon iconFor(ToolRail::Tool tool)
{
    switch (tool) {
    case ToolRail::Tool::Console: return icons::Icon::Terminal;
    case ToolRail::Tool::Git: return icons::Icon::GitCompare;
    case ToolRail::Tool::PullRequests: return icons::Icon::PullRequest;
    case ToolRail::Tool::Issues: return icons::Icon::Issue;
    case ToolRail::Tool::Activity: return icons::Icon::List;
    case ToolRail::Tool::Board: return icons::Icon::Board;
    case ToolRail::Tool::Settings: return icons::Icon::Settings;
    }
    return icons::Icon::Terminal;
}

QString labelFor(ToolRail::Tool tool)
{
    switch (tool) {
    case ToolRail::Tool::Console: return QCoreApplication::translate("belka::app::ToolRail", "Spaces and terminals");
    case ToolRail::Tool::Git: return QCoreApplication::translate("belka::app::ToolRail", "Git");
    case ToolRail::Tool::PullRequests: return QCoreApplication::translate("belka::app::ToolRail", "Pull requests");
    case ToolRail::Tool::Issues: return QCoreApplication::translate("belka::app::ToolRail", "Issues");
    case ToolRail::Tool::Activity: return QCoreApplication::translate("belka::app::ToolRail", "Activity");
    case ToolRail::Tool::Board: return QCoreApplication::translate("belka::app::ToolRail", "Board");
    case ToolRail::Tool::Settings: return QCoreApplication::translate("belka::app::ToolRail", "Settings");
    }
    return {};
}

void applyIcon(QToolButton* button, ToolRail::Tool tool)
{
    button->setIcon(icons::icon(iconFor(tool), button->isChecked() ? kIconActive : kIconIdle, theme::px(kIconSize)));
}

class ToolButton : public QToolButton {
public:
    explicit ToolButton(QWidget* parent) : QToolButton(parent) {}

    void setBadge(int count, const QColor& color)
    {
        count_ = count;
        badgeColor_ = color;
        badgeFollowsAccent_ = color == theme::accent();
        update();
    }

    void refreshAccentBadge()
    {
        if (badgeFollowsAccent_)
            setBadge(count_, theme::accent());
    }

    void setDot(bool visible, const QColor& color)
    {
        dotVisible_ = visible;
        dotColor_ = color;
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QToolButton::paintEvent(event);
        if (dotVisible_) {
            QPainter dot(this);
            dot.setRenderHint(QPainter::Antialiasing);
            dot.setPen(Qt::NoPen);
            dot.setBrush(dotColor_);
            dot.drawEllipse(QPointF(width() - kDotInset, kDotInset), kDotRadius, kDotRadius);
        }
        if (count_ <= 0)
            return;

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QFont font = painter.font();
        font.setPixelSize(theme::px(11));
        font.setBold(true);
        painter.setFont(font);

        const QString text = count_ > 99 ? QStringLiteral("99+") : QString::number(count_);
        const int width = std::max(kBadgeHeight, QFontMetrics(font).horizontalAdvance(text) + kBadgePadding);
        const QRect rect(this->width() - kBadgeInset - width, kBadgeInset, width, kBadgeHeight);

        painter.setPen(Qt::NoPen);
        painter.setBrush(badgeColor_);
        painter.drawRoundedRect(rect, kBadgeHeight / 2.0, kBadgeHeight / 2.0);
        painter.setPen(kBadgeText);
        painter.drawText(rect, Qt::AlignCenter, text);
    }

private:
    int count_ = 0;
    QColor badgeColor_;
    bool badgeFollowsAccent_ = false;
    bool dotVisible_ = false;
    QColor dotColor_;
};

}

namespace {

void applyButtonStyle(QToolButton* button)
{
    button->setStyleSheet(QStringLiteral(
        "QToolButton { border: none; border-radius: 6px; background: transparent; }"
        "QToolButton:hover:!checked { background: #393B40; }"
        "QToolButton:checked { background: %1; }")
                              .arg(theme::accent().name()));
}

}

struct ToolRail::Private {
    Tool current = Tool::Console;
    std::array<ToolButton*, 7> buttons{};
    QButtonGroup group;
};

ToolRail::ToolRail(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    setFixedWidth(theme::px(kRailWidth));
    setObjectName(QStringLiteral("toolRail"));
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(QStringLiteral("#toolRail { background: #26282C; border: none; }"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(theme::px(kMargin), theme::px(kMargin), theme::px(kMargin), theme::px(kMargin));
    layout->setSpacing(theme::px(kSpacing));

    const std::array<Tool, 7> tools{Tool::Console, Tool::Git, Tool::PullRequests, Tool::Issues, Tool::Activity, Tool::Board, Tool::Settings};
    for (const Tool tool : tools) {
        const int index = static_cast<int>(tool);
        if (tool == Tool::Settings) {
            layout->addStretch(1);
        }
        auto* button = new ToolButton(this);
        button->setCheckable(true);
        button->setToolTip(labelFor(tool));
        button->setFixedSize(theme::px(kButtonSize), theme::px(kButtonSize));
        button->setIconSize(QSize(theme::px(kIconSize), theme::px(kIconSize)));
        applyButtonStyle(button);
        d->buttons[index] = button;
        d->group.addButton(button, index);
        layout->addWidget(button);
        applyIcon(button, tool);

        connect(button, &QToolButton::toggled, this, [button, tool] { applyIcon(button, tool); });
        connect(button, &QToolButton::clicked, this, [this, tool] {
            d->current = tool;
            emit toolSelected(tool);
        });
    }
    d->group.setExclusive(true);

    setCurrent(Tool::Console);

    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged, this, [this, layout] {
        setFixedWidth(theme::px(kRailWidth));
        layout->setContentsMargins(theme::px(kMargin), theme::px(kMargin), theme::px(kMargin), theme::px(kMargin));
        layout->setSpacing(theme::px(kSpacing));
        for (std::size_t i = 0; i < d->buttons.size(); ++i) {
            ToolButton* button = d->buttons[i];
            button->setFixedSize(theme::px(kButtonSize), theme::px(kButtonSize));
            button->setIconSize(QSize(theme::px(kIconSize), theme::px(kIconSize)));
            applyIcon(button, static_cast<Tool>(i));
            button->update();
        }
    });
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this, [this] {
        for (ToolButton* button : d->buttons) {
            applyButtonStyle(button);
            button->refreshAccentBadge();
        }
    });
}

ToolRail::~ToolRail() = default;

void ToolRail::setCurrent(Tool tool)
{
    d->current = tool;
    d->buttons[static_cast<int>(tool)]->setChecked(true);
}

ToolRail::Tool ToolRail::current() const { return d->current; }

void ToolRail::setBadge(Tool tool, int count, const QColor& color)
{
    d->buttons[static_cast<int>(tool)]->setBadge(count, color);
}

void ToolRail::setDot(Tool tool, bool visible, const QColor& color)
{
    d->buttons[static_cast<int>(tool)]->setDot(visible, color);
}

}
