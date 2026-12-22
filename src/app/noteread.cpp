#include "noteread.h"

#include "app/markdown.h"
#include "app/noteitem.h"
#include "app/splashscreen.h"
#include "theme/theme.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QUrl>
#include <QVBoxLayout>

namespace belka::app {

namespace {

class LockBadge : public QWidget {
public:
    explicit LockBadge(QWidget* parent) : QWidget(parent) { setFixedSize(theme::px(16), theme::px(16)); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        paintLockIcon(painter, QRectF(rect()), QColor(0x1E, 0x1F, 0x22));
    }
};

}

NoteReadView::NoteReadView(QWidget* parent) : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    hide();

    m_card = new QFrame(this);
    m_card->setObjectName(QStringLiteral("noteReadCard"));
    m_card->setAttribute(Qt::WA_NoMousePropagation);
    auto* cardLayout = new QVBoxLayout(m_card);
    cardLayout->setContentsMargins(0, 0, 0, 0);
    cardLayout->setSpacing(0);

    m_scroll = new QScrollArea;
    m_scroll->setObjectName(QStringLiteral("noteReadScroll"));
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    cardLayout->addWidget(m_scroll);

    auto* content = new QWidget;
    content->setObjectName(QStringLiteral("noteReadContent"));
    m_scroll->setWidget(content);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(theme::px(20), theme::px(20), theme::px(20), theme::px(20));
    contentLayout->setSpacing(theme::px(12));

    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("noteReadTitle"));
    m_title->setTextFormat(Qt::PlainText);
    m_title->setWordWrap(true);
    m_title->setFont(theme::uiFont(13));
    m_title->setAlignment(Qt::AlignLeft | Qt::AlignTop);

    m_lock = new LockBadge(content);
    m_lock->setObjectName(QStringLiteral("noteReadLock"));
    m_lock->setToolTip(tr("Locked for agents"));
    m_lock->hide();

    auto* titleRow = new QHBoxLayout;
    titleRow->setSpacing(theme::px(8));
    titleRow->addWidget(m_title, 1);
    titleRow->addWidget(m_lock, 0, Qt::AlignTop);
    contentLayout->addLayout(titleRow);

    m_body = new QLabel;
    m_body->setObjectName(QStringLiteral("noteReadBody"));
    m_body->setWordWrap(true);
    m_body->setTextFormat(Qt::RichText);
    m_body->setTextInteractionFlags(Qt::TextBrowserInteraction);
    m_body->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    connect(m_body, &QLabel::linkActivated, this, [](const QString& link) {
        markdown::openLink(QUrl(link));
    });
    contentLayout->addWidget(m_body);
    contentLayout->addStretch(1);

    auto* footer = new QFrame;
    footer->setObjectName(QStringLiteral("noteReadFooter"));
    auto* footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(theme::px(12), theme::px(10), theme::px(12), theme::px(10));
    footerLayout->setSpacing(theme::px(8));
    footerLayout->addStretch(1);

    auto* close = new QPushButton(tr("Close"));
    close->setObjectName(QStringLiteral("noteReadClose"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QPushButton::clicked, this, &QWidget::hide);

    auto* done = new QPushButton(tr("Complete"));
    done->setObjectName(QStringLiteral("noteReadDone"));
    done->setCursor(Qt::PointingHandCursor);
    connect(done, &QPushButton::clicked, this, [this] {
        const QString id = m_noteId;
        hide();
        emit doneRequested(id);
    });

    auto* edit = new QPushButton(tr("Edit"));
    edit->setObjectName(QStringLiteral("noteReadEdit"));
    edit->setCursor(Qt::PointingHandCursor);
    connect(edit, &QPushButton::clicked, this, [this] {
        const QString id = m_noteId;
        hide();
        emit editRequested(id);
    });

    footerLayout->addWidget(close);
    footerLayout->addWidget(done);
    footerLayout->addWidget(edit);
    m_footer = footer;
    cardLayout->addWidget(footer);

    applyStyleSheet();
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this,
            [this] { applyStyleSheet(); });
}

void NoteReadView::applyStyleSheet()
{
    setStyleSheet(QStringLiteral(
        "QLabel { background: transparent; }"
        "#noteReadScroll, #noteReadContent { background: transparent; }"
        "#noteReadTitle { font-weight: bold; color: #1E1F22; }"
        "#noteReadBody { color: #1E1F22; }"
        "#noteReadFooter { background: #2B2D30; border-bottom-left-radius: 8px; border-bottom-right-radius: 8px; }"
        "QPushButton { border-radius: 4px; padding: 6px 14px; font-weight: bold; }"
        "#noteReadEdit { background: %1; color: %3; border: none; }"
        "#noteReadEdit:hover { background: %2; }"
        "#noteReadDone { background: #73BD79; color: #15261A; border: none; }"
        "#noteReadDone:hover { background: #8CCB92; }"
        "#noteReadClose { background: transparent; color: #C8CCD4; border: 1px solid #6B717C; }"
        "#noteReadClose:hover { border-color: #C8CCD4; }")
                      .arg(theme::accent().name(), theme::accentHover().name(), theme::accentText().name()));
}

void NoteReadView::showNote(const protocol::Note& note)
{
    updateNote(note);
    m_scroll->verticalScrollBar()->setValue(0);
    m_scroll->horizontalScrollBar()->setValue(0);
    show();
    raise();
    setFocus(Qt::OtherFocusReason);
}

void NoteReadView::updateNote(const protocol::Note& note)
{
    m_noteId = note.id;
    m_title->setText(note.title.isEmpty() ? tr("(no title)") : note.title);
    m_lock->setVisible(note.locked);
    const markdown::Style inkOnNote{QColor(0x1E, 0x1F, 0x22), QColor(0, 0, 0, 20)};
    m_body->setText(markdown::toHtml(note.body, theme::uiFont(11), inkOnNote));
    m_card->setStyleSheet(QStringLiteral("#noteReadCard { background: %1; border-radius: 8px; }")
                              .arg(noteColorFor(note.color).name()));
    layoutCard();
}

QString NoteReadView::noteId() const
{
    return m_noteId;
}

void NoteReadView::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    painter.fillRect(event->rect(), QColor(0, 0, 0, 120));
}

void NoteReadView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (isVisible())
        layoutCard();
}

void NoteReadView::mousePressEvent(QMouseEvent* event)
{
    hide();
    event->accept();
}

void NoteReadView::mouseDoubleClickEvent(QMouseEvent* event)
{
    event->accept();
}

void NoteReadView::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape) {
        hide();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void NoteReadView::layoutCard()
{
    const int margin = theme::px(24);
    const int cardWidth = qMin(SplashScreen::kWidth, width() - 2 * margin);
    const int cardHeight = qMin(SplashScreen::kHeight, height() - 2 * margin);
    const int lockWidth = m_lock->isHidden() ? 0 : m_lock->width() + theme::px(8);
    const int textWidth = cardWidth - 2 * theme::px(20) - theme::px(10) - lockWidth;
    const int contentHeight = 2 * theme::px(20) + m_title->heightForWidth(textWidth) + theme::px(12)
                              + m_body->heightForWidth(textWidth);
    const int scrollHeight = qMax(0, cardHeight - m_footer->sizeHint().height());

    m_scroll->widget()->setFixedHeight(qMax(contentHeight, scrollHeight));
    m_scroll->setFixedHeight(scrollHeight);
    m_card->setFixedSize(cardWidth, cardHeight);
    m_card->move((width() - cardWidth) / 2, (height() - cardHeight) / 2);
}

}
