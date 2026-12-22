#include "noteitem.h"

#include "app/markdown.h"
#include "theme/theme.h"

#include <QAbstractTextDocumentLayout>
#include <QFontMetrics>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QHash>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>

#include <algorithm>
#include <array>

namespace belka::app {

namespace {

constexpr int kInset = 6;
constexpr int kBoxSize = 14;
constexpr int kPadding = 10;
constexpr int kBodyLines = 4;
constexpr int kDragThreshold = 4;
constexpr int kOwnerWidth = 96;
constexpr int kTitleLines = 2;
constexpr int kBodyGap = 6;
constexpr int kFooterGap = 4;
constexpr int kQueueShift = 24;
constexpr int kBadgeSize = 16;
constexpr int kPencilSize = 18;
constexpr int kPencilInset = 6;
constexpr int kPencilReserve = kPencilSize + kPencilInset;
constexpr int kLockSize = 12;
constexpr int kLockGap = 4;

struct NamedColor {
    const char* name;
    QColor color;
};

const std::array<NamedColor, 5>& palette()
{
    static const std::array<NamedColor, 5> colors{{
        {"yellow", QColor(0xE8, 0xD2, 0x7A)},
        {"blue", QColor(0x8D, 0xB7, 0xF0)},
        {"green", QColor(0x9F, 0xD3, 0xA3)},
        {"pink", QColor(0xE9, 0xA6, 0xC0)},
        {"gray", QColor(0xB9, 0xBE, 0xC7)},
    }};
    return colors;
}

const QColor kInk{0x1E, 0x1F, 0x22};
const QColor kInkDim{0x4A, 0x4D, 0x55};

QStringList wrapText(const QString& text, const QFont& font, qreal width, int maxLines)
{
    if (maxLines <= 0 || width <= 0)
        return {};
    QStringList wrapped;
    for (const QString& paragraph : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        QTextLayout layout(paragraph, font);
        layout.beginLayout();
        for (;;) {
            QTextLine line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(width);
            wrapped.append(paragraph.mid(line.textStart(), line.textLength()));
        }
        layout.endLayout();
    }
    if (wrapped.size() <= maxLines)
        return wrapped;
    QStringList visible = wrapped.mid(0, maxLines - 1);
    QStringList rest;
    for (const QString& line : wrapped.mid(maxLines - 1))
        rest.append(line.trimmed());
    visible.append(QFontMetricsF(font).elidedText(rest.join(QLatin1Char(' ')), Qt::ElideRight, width));
    return visible;
}

QFont noteTitleFont()
{
    QFont font = theme::uiFont(10);
    font.setBold(true);
    return font;
}

QFont noteBodyFont()
{
    return theme::uiFont(9);
}

QFont noteTagFont()
{
    return theme::uiFont(8);
}

struct BodyCut {
    bool truncated = false;
    qreal height = 0;
    qreal lineTop = 0;
    qreal lineHeight = 0;
    qreal lineEnd = 0;
};

BodyCut cutBody(QTextDocument* doc, qreal maxHeight)
{
    BodyCut cut;
    doc->documentLayout()->blockBoundingRect(doc->lastBlock());
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        QTextLayout* layout = block.layout();
        for (int i = 0; i < layout->lineCount(); ++i) {
            const QTextLine line = layout->lineAt(i);
            const qreal top = layout->position().y() + line.y();
            const qreal bottom = top + line.height();
            if (bottom > maxHeight) {
                cut.truncated = true;
                return cut;
            }
            cut.height = bottom;
            cut.lineTop = top;
            cut.lineHeight = line.height();
            cut.lineEnd = layout->position().x() + line.x() + line.naturalTextWidth();
        }
    }
    return cut;
}

}

QStringList noteColorNames()
{
    QStringList names;
    for (const NamedColor& entry : palette())
        names.append(QString::fromLatin1(entry.name));
    return names;
}

QColor noteColorFor(const QString& name)
{
    for (const NamedColor& entry : palette()) {
        if (name == QLatin1String(entry.name))
            return entry.color;
    }
    return palette()[0].color;
}

void paintLockIcon(QPainter& painter, const QRectF& rect, const QColor& color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal width = rect.width();
    const qreal stroke = std::max<qreal>(1.5, width * 0.12);
    const qreal bodyTop = rect.top() + rect.height() * 0.45;
    const qreal shackleSize = width * 0.6;
    const QRectF shackle(rect.left() + (width - shackleSize) / 2 + stroke / 2, rect.top() + stroke / 2,
                         shackleSize - stroke, shackleSize - stroke);

    QPainterPath path;
    path.moveTo(shackle.left(), bodyTop);
    path.lineTo(shackle.left(), shackle.center().y());
    path.arcTo(shackle, 180, -180);
    path.lineTo(shackle.right(), bodyTop);
    painter.setPen(QPen(color, stroke, Qt::SolidLine, Qt::RoundCap));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);

    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(QRectF(rect.left(), bodyTop, width, rect.bottom() - bodyTop), 1.5, 1.5);
    painter.restore();
}

NoteItem::NoteItem(const protocol::Note& note, QWidget* parent) : QWidget(parent), m_note(note)
{
    setFixedSize(kWidth, kHeight);
    setObjectName(QStringLiteral("note-%1").arg(note.id));
    setCursor(Qt::OpenHandCursor);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
}

NoteItem::~NoteItem() = default;

void NoteItem::setNote(const protocol::Note& note)
{
    m_note = note;
    update();
}

void NoteItem::setOwner(const QString& text, const QColor& dot)
{
    m_ownerText = text;
    m_ownerDot = dot;
    update();
}

void NoteItem::setSelected(bool selected)
{
    m_selected = selected;
    update();
}

int NoteItem::leftShift() const
{
    return m_note.queuePosition > 0 ? kQueueShift : 0;
}

QRect NoteItem::checkRect() const
{
    return QRect(kInset + kPadding + leftShift(), kInset + kPadding, kBoxSize, kBoxSize);
}

QRect NoteItem::checkHitRect() const
{
    return checkRect().adjusted(-6, -6, 6, 6);
}

void NoteItem::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);

    const qreal bodyWidth = kWidth - 2 * kInset;
    const qreal bodyHeight = kHeight - 2 * kInset;
    painter.setTransform(cardTransform());

    const QRectF body(0, 0, bodyWidth, bodyHeight);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 70));
    painter.drawRoundedRect(body.translated(2, 3), 4, 4);

    painter.setBrush(noteColorFor(m_note.color));
    painter.drawRoundedRect(body, 4, 4);

    if (m_selected) {
        QPen ring(theme::accent());
        ring.setWidth(2);
        painter.setPen(ring);
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(body.adjusted(-1, -1, 1, 1), 5, 5);
        painter.setPen(Qt::NoPen);
    }

    if (m_note.queuePosition > 0) {
        painter.save();
        painter.resetTransform();
        const QRectF badge(0, 0, kBadgeSize, kBadgeSize);
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme::accent());
        painter.drawEllipse(badge);
        QFont badgeFont = theme::uiFont(9);
        badgeFont.setBold(true);
        painter.setFont(badgeFont);
        painter.setPen(Qt::white);
        painter.drawText(badge, Qt::AlignCenter, QString::number(m_note.queuePosition));
        painter.restore();
    }

    const QRectF box(kPadding + leftShift(), kPadding, kBoxSize, kBoxSize);
    painter.setPen(QPen(kInkDim, 1.4));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(box, 2, 2);

    const qreal textLeft = box.right() + kPadding;
    const qreal textWidth = bodyWidth - textLeft - kPadding - kPencilReserve;

    QFont titleFont = theme::uiFont(10);
    titleFont.setBold(true);
    painter.setFont(titleFont);
    painter.setPen(kInk);
    const QFontMetricsF titleMetrics(titleFont);
    qreal y = kPadding;
    for (const QString& line : wrapText(m_note.title, titleFont, textWidth, kTitleLines)) {
        painter.drawText(QRectF(textLeft, y, textWidth, titleMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter, line);
        y += titleMetrics.lineSpacing();
    }

    QFont tagFont = theme::uiFont(8);
    const QFontMetrics tagMetrics(tagFont);
    const qreal footerY = bodyHeight - kPadding - tagMetrics.height();

    drawBody(painter);

    if (m_hovered || hasFocus()) {
        const QRectF pencil = pencilRect();
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 36));
        painter.drawRoundedRect(pencil, 4, 4);
        QPen stroke(kInk, 1.5, Qt::SolidLine, Qt::RoundCap);
        painter.setPen(stroke);
        const qreal x = pencil.left();
        const qreal y = pencil.top();
        painter.drawLine(QPointF(x + 5, y + 13), QPointF(x + 13, y + 5));
        painter.drawLine(QPointF(x + 4, y + 14), QPointF(x + 6, y + 12));
    }

    painter.setFont(tagFont);
    const QString tags = m_note.tags.isEmpty() ? QString()
                                               : QStringLiteral("#") + m_note.tags.join(QStringLiteral("  #"));
    const qreal halfWidth = bodyWidth / 2.0 - kPadding;
    const qreal lockShift = m_note.locked ? kLockSize + kLockGap : 0;
    if (m_note.locked) {
        const qreal lockTop = footerY + (tagMetrics.height() - kLockSize) / 2.0;
        paintLockIcon(painter, QRectF(kPadding, lockTop, kLockSize, kLockSize), kInk);
    }
    painter.drawText(QRectF(kPadding + lockShift, footerY, halfWidth - lockShift, tagMetrics.height()),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     tagMetrics.elidedText(tags, Qt::ElideRight, qRound(halfWidth - lockShift)));

    if (!m_ownerText.isEmpty()) {
        const qreal ownerRight = bodyWidth - kPadding;
        const QString owner = tagMetrics.elidedText(m_ownerText, Qt::ElideRight, kOwnerWidth);
        const qreal ownerLeft = ownerRight - tagMetrics.horizontalAdvance(owner);
        painter.drawText(QRectF(ownerLeft, footerY, ownerRight - ownerLeft, tagMetrics.height()),
                         Qt::AlignRight | Qt::AlignVCenter, owner);
        if (m_ownerDot.isValid()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(m_ownerDot);
            painter.drawEllipse(QPointF(ownerLeft - 6, footerY + tagMetrics.height() / 2.0), 3.5, 3.5);
        }
    }
}

QRectF NoteItem::pencilRect() const
{
    const qreal bodyWidth = kWidth - 2 * kInset;
    return QRectF(bodyWidth - kPencilInset - kPencilSize, kPencilInset, kPencilSize, kPencilSize);
}

bool NoteItem::pencilHit(const QPoint& pos) const
{
    return pencilRect().contains(cardTransform().inverted().map(QPointF(pos)));
}

void NoteItem::enterEvent(QEnterEvent*)
{
    m_hovered = true;
    update();
}

void NoteItem::leaveEvent(QEvent*)
{
    m_hovered = false;
    update();
}

void NoteItem::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    update();
}

void NoteItem::focusOutEvent(QFocusEvent* event)
{
    QWidget::focusOutEvent(event);
    update();
}

QTransform NoteItem::cardTransform() const
{
    const qreal bodyWidth = kWidth - 2 * kInset;
    const qreal bodyHeight = kHeight - 2 * kInset;
    const int seed = static_cast<int>(qHash(m_note.id) % 31) - 15;
    const qreal tilt = m_note.queuePosition > 0 ? 0.0 : seed / 10.0;

    QTransform transform;
    transform.translate(width() / 2.0, height() / 2.0);
    transform.rotate(tilt);
    transform.translate(-bodyWidth / 2.0, -bodyHeight / 2.0);
    return transform;
}

QRectF NoteItem::bodyArea() const
{
    const qreal bodyWidth = kWidth - 2 * kInset;
    const qreal bodyHeight = kHeight - 2 * kInset;
    const qreal textLeft = kPadding + leftShift() + kBoxSize + kPadding;
    const qreal titleWidth = bodyWidth - textLeft - kPadding - kPencilReserve;
    const QFontMetricsF titleMetrics(noteTitleFont());
    const qsizetype titleLines = wrapText(m_note.title, noteTitleFont(), titleWidth, kTitleLines).size();
    const qreal bodyTop = kPadding + titleLines * titleMetrics.lineSpacing() + kBodyGap;
    const qreal footerY = bodyHeight - kPadding - QFontMetrics(noteTagFont()).height();
    return QRectF(kPadding, bodyTop, bodyWidth - 2 * kPadding, footerY - kFooterGap - bodyTop);
}

QTextDocument* NoteItem::bodyDocument()
{
    const QFont font = noteBodyFont();
    const qreal width = bodyArea().width();
    if (!m_bodyDocument || m_bodyDocumentText != m_note.body || m_bodyDocumentFont != font
        || m_bodyDocumentWidth != width) {
        m_bodyDocument = markdown::toDocument(m_note.body, font, width, markdown::Style{kInk, QColor(0, 0, 0, 20)});
        m_bodyDocumentText = m_note.body;
        m_bodyDocumentFont = font;
        m_bodyDocumentWidth = width;
    }
    return m_bodyDocument.get();
}

void NoteItem::drawBody(QPainter& painter)
{
    const QRectF area = bodyArea();
    QTextDocument* doc = bodyDocument();
    const BodyCut cut = cutBody(doc, area.height());

    painter.save();
    painter.translate(area.topLeft());
    const qreal visibleHeight = cut.truncated ? cut.height : area.height();
    painter.setClipRect(QRectF(QPointF(0, 0), QSizeF(area.width(), visibleHeight)));
    QAbstractTextDocumentLayout::PaintContext context;
    context.palette.setColor(QPalette::Text, kInkDim);
    context.clip = QRectF(QPointF(0, 0), area.size());
    doc->documentLayout()->draw(&painter, context);

    if (cut.truncated) {
        const QString dots = QStringLiteral("...");
        const QFont font = noteBodyFont();
        const qreal dotsWidth = QFontMetricsF(font).horizontalAdvance(dots);
        const qreal x = std::min(cut.lineEnd, area.width() - dotsWidth);
        const QRectF dotsRect(x, cut.lineTop, dotsWidth, cut.lineHeight);
        painter.fillRect(dotsRect, noteColorFor(m_note.color));
        painter.setFont(font);
        painter.setPen(kInkDim);
        painter.drawText(dotsRect, Qt::AlignLeft | Qt::AlignVCenter, dots);
    }
    painter.restore();
}

QString NoteItem::linkAt(const QPoint& pos)
{
    const QRectF area = bodyArea();
    const QPointF local = cardTransform().inverted().map(QPointF(pos)) - area.topLeft();
    if (!QRectF(QPointF(0, 0), area.size()).contains(local))
        return {};
    QTextDocument* doc = bodyDocument();
    if (local.y() > cutBody(doc, area.height()).height)
        return {};
    return doc->documentLayout()->anchorAt(local);
}

QPoint NoteItem::clampedTarget(const QPoint& target) const
{
    const QWidget* area = parentWidget();
    if (!area)
        return target;
    const int maxX = std::max(0, area->width() - width());
    const int maxY = std::max(0, area->height() - height());
    return QPoint(std::clamp(target.x(), 0, maxX), std::clamp(target.y(), 0, maxY));
}

void NoteItem::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    m_pressedOnBox = checkHitRect().contains(event->pos());
    m_pressedOnPencil = pencilHit(event->pos());
    m_pressGlobal = event->globalPosition().toPoint();
    m_startPos = pos();
    m_dragging = false;
    event->accept();
}

void NoteItem::mouseMoveEvent(QMouseEvent* event)
{
    if (!(event->buttons() & Qt::LeftButton)) {
        const bool pointing = checkHitRect().contains(event->pos()) || pencilHit(event->pos())
                          || !linkAt(event->pos()).isEmpty();
        setCursor(pointing ? Qt::PointingHandCursor : Qt::OpenHandCursor);
        return;
    }
    if (m_pressedOnBox || m_pressedOnPencil)
        return;
    if (!m_dragging) {
        if ((event->globalPosition().toPoint() - m_pressGlobal).manhattanLength() < kDragThreshold)
            return;
        m_dragging = true;
        setCursor(Qt::ClosedHandCursor);
        emit dragStarted(m_note.id);
        m_startPos = pos();
    }
    raise();
    move(clampedTarget(m_startPos + event->globalPosition().toPoint() - m_pressGlobal));
    event->accept();
}

void NoteItem::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    if (m_ignoreRelease) {
        m_ignoreRelease = false;
        event->accept();
        return;
    }
    const bool pointing = checkHitRect().contains(event->pos()) || pencilHit(event->pos())
                          || !linkAt(event->pos()).isEmpty();
    setCursor(pointing ? Qt::PointingHandCursor : Qt::OpenHandCursor);
    const bool wasDragging = m_dragging;
    const bool pressedOnBox = m_pressedOnBox;
    const bool pressedOnPencil = m_pressedOnPencil;
    m_pressedOnBox = false;
    m_pressedOnPencil = false;
    m_dragging = false;
    if (pressedOnBox) {
        if (checkHitRect().contains(event->pos()))
            emit doneRequested(m_note.id);
    } else if (pressedOnPencil) {
        if (pencilHit(event->pos()))
            emit editRequested(m_note.id);
    } else if (wasDragging) {
        emit dragFinished(m_note.id, pos());
    } else if (const QString link = linkAt(event->pos()); !link.isEmpty()) {
        markdown::openLink(QUrl(link));
    } else {
        emit readRequested(m_note.id);
    }
    event->accept();
}

void NoteItem::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
        m_ignoreRelease = true;
    event->accept();
}

}
