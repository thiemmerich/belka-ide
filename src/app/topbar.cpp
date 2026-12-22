#include "topbar.h"

#include "icons.h"
#include "theme/theme.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QWindow>

#include <array>
#include <functional>
#include <utility>

namespace belka::app {

namespace {

constexpr auto kTextColor = "#C8CCD4";
constexpr auto kTextDim = "#7F8691";
constexpr auto kIconColor = "#9DA0A8";
constexpr auto kIconActive = "#C9CBD1";
constexpr auto kWhite = "#FFFFFF";

constexpr int kBarHeight = 40;
constexpr int kWindowButtonWidth = 46;
constexpr int kLogoSize = 28;

class CallbackFilter : public QObject {
public:
    CallbackFilter(QObject* owner, std::function<bool(QEvent*)> handler)
        : QObject(owner), m_handler(std::move(handler)) {}

protected:
    bool eventFilter(QObject*, QEvent* event) override { return m_handler(event); }

private:
    std::function<bool(QEvent*)> m_handler;
};

QIcon themedIcon(icons::Icon which, const char* color, int size)
{
    return icons::icon(which, QColor(color), size);
}

QIcon serverNoticeIcon(bool busy)
{
    return themedIcon(icons::Icon::Restart, busy ? kTextDim : "#F0C27A", theme::px(13));
}

QString serverNoticeStyle(bool busy)
{
    if (busy) {
        return QStringLiteral(
            "QToolButton#ServerNotice { color: #9DA0A8; background: #2E3036; border: 1px solid #3A3D42;"
            " border-radius: 11px; padding: 3px 10px 3px 8px; }");
    }
    return QStringLiteral(
        "QToolButton#ServerNotice { color: #F0C27A; background: rgba(229, 162, 59, 0.12);"
        " border: 1px solid rgba(229, 162, 59, 0.55); border-radius: 11px; padding: 3px 10px 3px 8px; }"
        "QToolButton#ServerNotice:hover { background: rgba(229, 162, 59, 0.22); }");
}

QIcon dotIcon(const QColor& color)
{
    QPixmap pixmap(10, 10);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(QRectF(1, 1, 8, 8));
    return QIcon(pixmap);
}

QString pillStyle(const char* textColor)
{
    return QStringLiteral(
               "QToolButton { color: %1; background: transparent; border: 1px solid #3C3F45;"
               " border-radius: 10px; padding: 2px 8px; }"
               "QToolButton:hover { background: #393B40; }")
        .arg(QLatin1String(textColor));
}

QToolButton* makeButton(QWidget* parent, const QIcon& icon = {}, const QString& tooltip = {})
{
    auto* button = new QToolButton(parent);
    button->setIcon(icon);
    button->setToolTip(tooltip);
    return button;
}

QToolButton* makeWindowButton(QWidget* parent, const char* objectName, const QIcon& icon, const QString& tooltip)
{
    auto* button = makeButton(parent, icon, tooltip);
    button->setObjectName(QLatin1String(objectName));
    button->setFixedSize(theme::px(kWindowButtonWidth), theme::px(kBarHeight));
    button->setIconSize(QSize(16, 16));
    return button;
}

void updateCounter(QToolButton* button, int count, const QColor& dot, const QString& text)
{
    const bool empty = count == 0;
    button->setText(text);
    button->setIcon(dotIcon(empty ? QColor(kTextDim) : dot));
    button->setStyleSheet(pillStyle(empty ? kTextDim : kTextColor));
}

bool isDragArea(const QWidget* bar, const QPoint& pos)
{
    QWidget* child = bar->childAt(pos);
    return !child || child == bar || qobject_cast<QFrame*>(child);
}

}

struct TopBar::Private {
    QToolButton* appButton = nullptr;
    QLabel* brand = nullptr;
    QToolButton* spaceButton = nullptr;
    QLabel* branchIcon = nullptr;
    QLabel* branchText = nullptr;
    std::array<QToolButton*, 3> counters{};
    QToolButton* maximizeButton = nullptr;
    QToolButton* serverNotice = nullptr;
    bool serverNoticeBusy = false;
};

TopBar::TopBar(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    setObjectName(QStringLiteral("TopBar"));
    setAttribute(Qt::WA_StyledBackground);
    setFixedHeight(theme::px(kBarHeight));
    setFont(theme::uiFont(10));
    setStyleSheet(QStringLiteral(
        "QWidget#TopBar { background: #26282C; border: none; }"
        "QToolButton { background: transparent; border: none; border-radius: 4px; padding: 2px 6px;"
        " color: #C8CCD4; }"
        "QToolButton:hover { background: #393B40; }"
        "QToolButton#WindowButton, QToolButton#CloseButton { border-radius: 0px; padding: 0px; }"
        "QToolButton#CloseButton:hover { background: #E81123; }"));

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 0, 0);
    layout->setSpacing(6);

    d->appButton = makeButton(this, QIcon(icons::logoClassico(theme::px(kLogoSize))), tr("About Belka IDE"));
    d->appButton->setIconSize(QSize(theme::px(kLogoSize), theme::px(kLogoSize)));
    connect(d->appButton, &QToolButton::clicked, this, &TopBar::aboutRequested);
    layout->addWidget(d->appButton, 0, Qt::AlignVCenter);

    d->brand = new QLabel(QStringLiteral(
                              "<b style='color:#DFE1E5'>Belka</b><span style='color:#9DA0A8'> IDE</span>"),
                          this);
    d->brand->setTextFormat(Qt::RichText);
    d->brand->setFont(theme::uiFont(11));
    d->brand->setContentsMargins(2, 0, 0, 0);
    d->brand->setCursor(Qt::PointingHandCursor);
    d->brand->installEventFilter(new CallbackFilter(d->brand, [this](QEvent* event) {
        if (event->type() == QEvent::MouseButtonPress) {
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease) {
            emit aboutRequested();
            return true;
        }
        return false;
    }));
    layout->addWidget(d->brand, 0, Qt::AlignVCenter);

    auto* separator = new QFrame(this);
    separator->setFixedSize(1, 18);
    separator->setStyleSheet(QStringLiteral("background: #3C3F45;"));
    layout->addWidget(separator, 0, Qt::AlignVCenter);

    d->spaceButton = makeButton(this, themedIcon(icons::Icon::ChevronDown, kIconColor, theme::px(12)));
    d->spaceButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    d->spaceButton->setLayoutDirection(Qt::RightToLeft);
    d->spaceButton->setIconSize(QSize(theme::px(12), theme::px(12)));
    QFont spaceFont = d->spaceButton->font();
    spaceFont.setBold(true);
    d->spaceButton->setFont(spaceFont);
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged, this, [this] {
        setFont(theme::uiFont(10));
        setFixedHeight(theme::px(kBarHeight));
        d->brand->setFont(theme::uiFont(11));
        QFont boldSpaceFont = theme::uiFont(10);
        boldSpaceFont.setBold(true);
        d->spaceButton->setFont(boldSpaceFont);
        d->appButton->setIcon(QIcon(icons::logoClassico(theme::px(kLogoSize))));
        d->appButton->setIconSize(QSize(theme::px(kLogoSize), theme::px(kLogoSize)));
        d->spaceButton->setIcon(themedIcon(icons::Icon::ChevronDown, kIconColor, theme::px(12)));
        d->spaceButton->setIconSize(QSize(theme::px(12), theme::px(12)));
        d->branchIcon->setPixmap(themedIcon(icons::Icon::Branch, kIconColor, theme::px(14)).pixmap(theme::px(14), theme::px(14)));
        d->serverNotice->setIcon(serverNoticeIcon(d->serverNoticeBusy));
        d->serverNotice->setIconSize(QSize(theme::px(13), theme::px(13)));
        for (QToolButton* counter : d->counters)
            counter->setIconSize(QSize(theme::px(10), theme::px(10)));
        for (QToolButton* button : findChildren<QToolButton*>()) {
            if (button->objectName() == QLatin1String("WindowButton") || button->objectName() == QLatin1String("CloseButton"))
                button->setFixedSize(theme::px(kWindowButtonWidth), theme::px(kBarHeight));
        }
    });
    connect(d->spaceButton, &QToolButton::clicked, this, [this] {
        emit spaceMenuRequested(d->spaceButton->mapToGlobal(QPoint(0, d->spaceButton->height())));
    });
    layout->addWidget(d->spaceButton, 0, Qt::AlignVCenter);

    d->branchIcon = new QLabel(this);
    d->branchIcon->setPixmap(themedIcon(icons::Icon::Branch, kIconColor, theme::px(14)).pixmap(theme::px(14), theme::px(14)));
    layout->addWidget(d->branchIcon, 0, Qt::AlignVCenter);

    d->branchText = new QLabel(this);
    d->branchText->setStyleSheet(QStringLiteral("color: #9DA0A8;"));
    layout->addWidget(d->branchText, 0, Qt::AlignVCenter);

    d->serverNotice = makeButton(this);
    d->serverNotice->setObjectName(QStringLiteral("ServerNotice"));
    d->serverNotice->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    d->serverNotice->setIconSize(QSize(theme::px(13), theme::px(13)));
    d->serverNotice->setVisible(false);
    connect(d->serverNotice, &QToolButton::clicked, this, [this] {
        if (!d->serverNoticeBusy)
            emit serverNoticeClicked();
    });
    layout->addWidget(d->serverNotice, 0, Qt::AlignVCenter);

    layout->addStretch(1);

    for (int status = 0; status < 3; ++status) {
        QToolButton* counter = makeButton(this);
        counter->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        counter->setIconSize(QSize(theme::px(10), theme::px(10)));
        connect(counter, &QToolButton::clicked, this, [this, status] { emit counterClicked(status); });
        layout->addWidget(counter, 0, Qt::AlignVCenter);
        d->counters[status] = counter;
    }

    auto* minimize = makeWindowButton(this, "WindowButton",
                                      themedIcon(icons::Icon::WindowMinimize, kIconActive, 16),
                                      tr("Minimize"));
    connect(minimize, &QToolButton::clicked, this, &TopBar::minimizeRequested);
    layout->addWidget(minimize, 0, Qt::AlignVCenter);

    d->maximizeButton = makeWindowButton(this, "WindowButton",
                                         themedIcon(icons::Icon::WindowMaximize, kIconActive, 16),
                                         tr("Maximize"));
    connect(d->maximizeButton, &QToolButton::clicked, this, &TopBar::maximizeToggled);
    layout->addWidget(d->maximizeButton, 0, Qt::AlignVCenter);

    auto* close = makeWindowButton(this, "CloseButton", themedIcon(icons::Icon::WindowClose, kIconActive, 16),
                                   tr("Close"));
    connect(close, &QToolButton::clicked, this, &TopBar::closeRequested);
    const QIcon closeNormal = themedIcon(icons::Icon::WindowClose, kIconActive, 16);
    const QIcon closeHover = themedIcon(icons::Icon::WindowClose, kWhite, 16);
    close->installEventFilter(new CallbackFilter(close, [close, closeNormal, closeHover](QEvent* event) {
        if (event->type() == QEvent::Enter) {
            close->setIcon(closeHover);
        } else if (event->type() == QEvent::Leave) {
            close->setIcon(closeNormal);
        }
        return false;
    }));
    layout->addWidget(close, 0, Qt::AlignVCenter);

    setBranch(QString());
    setCounts(0, 0, 0);
}

TopBar::~TopBar() = default;

void TopBar::setSpaceName(const QString& name)
{
    d->spaceButton->setText(name);
}

void TopBar::setBranch(const QString& branch)
{
    const bool shown = !branch.isEmpty();
    d->branchIcon->setVisible(shown);
    d->branchText->setVisible(shown);
    d->branchText->setText(branch);
}

void TopBar::setServerNotice(const QString& text, bool busy)
{
    d->serverNoticeBusy = busy;
    QToolButton* notice = d->serverNotice;
    notice->setText(text);
    notice->setIcon(serverNoticeIcon(busy));
    notice->setStyleSheet(serverNoticeStyle(busy));
    notice->setCursor(busy ? Qt::ArrowCursor : Qt::PointingHandCursor);
    notice->setToolTip(busy ? QString() : tr("Restart the server"));
    notice->setVisible(!text.isEmpty());
}

void TopBar::setCounts(int working, int blocked, int done)
{
    updateCounter(d->counters[0], working, theme::statusWorking, tr("%n working", nullptr, working));
    updateCounter(d->counters[1], blocked, theme::statusBlocked,
                  blocked == 0 ? tr("0 blocked") : tr("%n blocked", nullptr, blocked));
    updateCounter(d->counters[2], done, theme::statusDone,
                  done == 0 ? tr("0 done") : tr("%n done", nullptr, done));
}

void TopBar::setMaximized(bool maximized)
{
    d->maximizeButton->setIcon(
        themedIcon(maximized ? icons::Icon::WindowRestore : icons::Icon::WindowMaximize, kIconActive, 16));
}

void TopBar::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && isDragArea(this, event->position().toPoint())) {
        if (QWindow* handle = window()->windowHandle()) {
            handle->startSystemMove();
        }
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void TopBar::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && isDragArea(this, event->position().toPoint())) {
        emit maximizeToggled();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

}
