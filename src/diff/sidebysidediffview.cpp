#include "diff/sidebysidediffview.h"

#include "theme/theme.h"
#include "diff/chunkminimap.h"
#include "diff/codehighlighter.h"
#include "diff/textdocument.h"
#include "diff/worddiff.h"

#include <QAbstractScrollArea>
#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointF>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSet>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QWheelEvent>

#include <functional>

#include "perf/perflog.h"

namespace belka::diff {

namespace {

const QColor kEditorText("#BCBEC4");
const QColor kGutterNumber("#4B5059");
const QColor kGutterChangedNumber("#A1A6AE");
const QColor kModifiedLine("#233A52");
const QColor kModifiedWord("#2F5585");
const QColor kAddedLine("#294436");
const QColor kRemovedLine("#3C3E42");
const QColor kModifiedEdge("#3B5E8C");
const QColor kAddedEdge("#4B7046");
const QColor kRemovedEdge("#5A5D63");
const QColor kAddedInsertion("#5F8C5A");
const QColor kRemovedInsertion("#7A7D82");

constexpr int kConnectorWidth = 48;
constexpr int kNumberPadding = 16;
constexpr int kCommentBandWidth = 18;
constexpr int kMarkerDotX = 4;
constexpr int kMarkerDotRadius = 3;
constexpr int kMarkerHitWidth = 10;
constexpr int kLeftTextMargin = 8;
constexpr int kTextLeftMargin = 8;
constexpr int kHeaderHeight = 26;
constexpr int kHeaderTextLeftMargin = 12;
constexpr int kLineHeightPercent = 115;

const char kScrollBarStyle[] =
    "QScrollBar:vertical { background: transparent; width: 8px; margin: 0px; border: none; }"
    "QScrollBar::handle:vertical { background: #45484D; border-radius: 4px; min-height: 24px; }"
    "QScrollBar:horizontal { background: transparent; height: 8px; margin: 0px; border: none; }"
    "QScrollBar::handle:horizontal { background: #45484D; border-radius: 4px; min-width: 24px; }"
    "QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; background: none; border: none; }"
    "QScrollBar::add-page, QScrollBar::sub-page { background: none; }";

QColor chunkColor(ChunkKind kind)
{
    switch (kind) {
    case ChunkKind::Modified:
        return kModifiedLine;
    case ChunkKind::Added:
        return kAddedLine;
    case ChunkKind::Removed:
        return kRemovedLine;
    }
    return kModifiedLine;
}

QColor chunkEdgeColor(ChunkKind kind)
{
    switch (kind) {
    case ChunkKind::Modified:
        return kModifiedEdge;
    case ChunkKind::Added:
        return kAddedEdge;
    case ChunkKind::Removed:
        return kRemovedEdge;
    }
    return kModifiedEdge;
}

QColor insertionColor(ChunkKind kind)
{
    return kind == ChunkKind::Added ? kAddedInsertion : kRemovedInsertion;
}

QColor emphasized(const QColor& color, bool current)
{
    return current ? color.lighter(112) : color;
}

QFont editorFont()
{
    if (QFontDatabase::families().contains(QStringLiteral("JetBrains Mono"))) {
        QFont font(QStringLiteral("JetBrains Mono"), 10);
        font.setStyleHint(QFont::Monospace);
        return font;
    }
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSize(10);
    return font;
}

QString paddedText(QStringList lines, int rows)
{
    while (lines.size() < rows) {
        lines.append(QString());
    }
    return lines.join(QLatin1Char('\n'));
}

QTextEdit::ExtraSelection wordSelection(const QTextBlock& block, const Range& range)
{
    QTextEdit::ExtraSelection selection;
    selection.format.setBackground(kModifiedWord);
    const int textLength = block.length() - 1;
    const int start = qBound(0, range.start, textLength);
    const int end = qBound(start, range.start + range.length, textLength);
    selection.cursor = QTextCursor(block);
    selection.cursor.setPosition(block.position() + start);
    selection.cursor.setPosition(block.position() + end, QTextCursor::KeepAnchor);
    return selection;
}

class DiffEditor : public QTextEdit {
public:
    explicit DiffEditor(QWidget* parent) : QTextEdit(parent)
    {
        setReadOnly(true);
        setLineWrapMode(NoWrap);
        setFrameShape(NoFrame);
        QPalette pal = palette();
        pal.setColor(QPalette::Base, theme::island);
        pal.setColor(QPalette::Text, kEditorText);
        setPalette(pal);
        setStyleSheet(QString::fromLatin1(kScrollBarStyle));
    }

    void setWheelRedirect(QAbstractScrollArea* target) { wheelRedirect = target; }

    void setLineFills(QHash<int, QColor> fills)
    {
        lineFills = std::move(fills);
        viewport()->update();
    }

    void setTextRightMargin(int pixels) { setViewportMargins(0, 0, pixels, 0); }

    int lineTop(int line) const
    {
        const QTextBlock block = document()->findBlockByNumber(line);
        if (block.isValid()) {
            return qRound(blockRect(block).top() - leading());
        }
        const QTextBlock last = document()->findBlockByNumber(document()->blockCount() - 1);
        return qRound(blockRect(last).bottom());
    }

    int lineHeight() const { return qRound(linePitch()); }

    int firstVisibleLine() const { return lineAtY(0); }

    double lineAtDocumentY(int y) const
    {
        QAbstractTextDocumentLayout* layout = document()->documentLayout();
        const QTextBlock block = document()->findBlock(layout->hitTest(QPointF(0, y), Qt::FuzzyHit));
        if (!block.isValid()) {
            return document()->blockCount();
        }
        const qreal top = blockTop(block);
        const qreal span = blockEnd(block) - top;
        const double fraction = span > 0 ? qBound(0.0, (y - top) / span, 1.0) : 0.0;
        return block.blockNumber() + fraction;
    }

    int documentYOfLine(double line) const
    {
        QAbstractTextDocumentLayout* layout = document()->documentLayout();
        if (line <= 0) {
            return 0;
        }
        const int index = static_cast<int>(line);
        const QTextBlock block = document()->findBlockByNumber(index);
        if (!block.isValid()) {
            return qRound(layout->documentSize().height());
        }
        const qreal top = blockTop(block);
        return qRound(top + (line - index) * (blockEnd(block) - top));
    }

    int lineAtY(int y) const { return cursorForPosition(QPoint(0, y)).blockNumber(); }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QPainter painter(viewport());
        for (auto it = lineFills.cbegin(); it != lineFills.cend(); ++it) {
            const QRect band(0, lineTop(it.key()), viewport()->width(), lineTop(it.key() + 1) - lineTop(it.key()));
            if (band.intersects(event->rect())) {
                painter.fillRect(band, it.value());
            }
        }
        painter.end();
        QTextEdit::paintEvent(event);
    }

    void wheelEvent(QWheelEvent* event) override
    {
        if (wheelRedirect) {
            QCoreApplication::sendEvent(wheelRedirect->viewport(), event);
            return;
        }
        QTextEdit::wheelEvent(event);
    }

private:
    QRectF blockRect(const QTextBlock& block) const
    {
        return document()->documentLayout()->blockBoundingRect(block).translated(0, -verticalScrollBar()->value());
    }

    qreal linePitch() const { return QFontMetricsF(font()).lineSpacing() * kLineHeightPercent / 100.0; }

    qreal leading() const { return linePitch() - QFontMetricsF(font()).lineSpacing(); }

    qreal blockTop(const QTextBlock& block) const
    {
        return document()->documentLayout()->blockBoundingRect(block).top();
    }

    qreal blockEnd(const QTextBlock& block) const
    {
        const QTextBlock next = block.next();
        return next.isValid() ? blockTop(next) : document()->documentLayout()->blockBoundingRect(block).bottom();
    }

    QAbstractScrollArea* wheelRedirect = nullptr;
    QHash<int, QColor> lineFills;
};

class ChunkOverlay : public QWidget {
public:
    explicit ChunkOverlay(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    std::function<void(QPainter&)> paintMarks;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        if (paintMarks) {
            paintMarks(painter);
        }
    }
};

class EventTap : public QObject {
public:
    EventTap(QObject* target, std::function<void(QEvent*)> handler) : QObject(target), handler(std::move(handler))
    {
        target->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject*, QEvent* event) override
    {
        handler(event);
        return false;
    }

private:
    std::function<void(QEvent*)> handler;
};

QRect viewportRect(const DiffEditor* editor, const QWidget* overlay)
{
    return QRect(overlay->mapFromGlobal(editor->viewport()->mapToGlobal(QPoint(0, 0))), editor->viewport()->size());
}

QWidget* makePane(QWidget* parent, QWidget* editor, QWidget* minimap)
{
    auto* pane = new QWidget(parent);
    auto* row = new QHBoxLayout(pane);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addWidget(editor, 1);
    row->addWidget(minimap);
    return pane;
}

void paintRangeMarks(QPainter& painter, const QWidget* overlay, const DiffEditor* editor, int start, int count,
                     ChunkKind kind, bool current)
{
    if (editor->isHidden()) {
        return;
    }
    const QRect area = viewportRect(editor, overlay);
    const int top = area.top() + editor->lineTop(start);
    painter.save();
    painter.setClipRect(area);
    if (count == 0) {
        painter.fillRect(area.left(), top, area.width(), 1, emphasized(insertionColor(kind), current));
    } else {
        const int bottom = area.top() + editor->lineTop(start + count);
        const QColor edge = emphasized(chunkEdgeColor(kind), current);
        painter.fillRect(area.left(), top, area.width(), 1, edge);
        painter.fillRect(area.left(), bottom - 1, area.width(), 1, edge);
    }
    painter.restore();
}

class SideHeader : public QWidget {
public:
    explicit SideHeader(QWidget* parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("diffHeader"));
        applyFont();
        connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged, this,
                [this] { applyFont(); });
    }

    void applyFont()
    {
        setFont(theme::uiFont());
        setFixedHeight(theme::px(kHeaderHeight));
        update();
    }

    void setText(const QString& value)
    {
        text = value;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), theme::island);
        painter.setPen(theme::text);
        painter.drawText(rect().adjusted(theme::px(kHeaderTextLeftMargin), 0, -theme::px(kTextLeftMargin), 0),
                         Qt::AlignLeft | Qt::AlignVCenter, text);
        painter.setPen(theme::separator);
        painter.drawLine(0, height() - 1, width(), height() - 1);
    }

private:
    QString text;
};

class LineGutter : public QWidget {
public:
    LineGutter(DiffEditor* editor, bool withCommentBand, bool codeOnRight, QWidget* parent)
        : QWidget(parent), editor(editor), commentBand(withCommentBand ? kCommentBandWidth : 0),
          codeOnRight(codeOnRight)
    {
        setMouseTracking(withCommentBand);
    }

    std::function<void(int)> onAddComment;
    std::function<void(int, QPoint)> onMarkerClick;

    void setLineCount(int count)
    {
        lineCount = count;
        applyWidth();
        update();
    }

    void setChangedLines(QList<bool> changed)
    {
        changedLines = std::move(changed);
        update();
    }

    void setMarkedLines(QSet<int> lines)
    {
        markedLines = std::move(lines);
        update();
    }

protected:
    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::FontChange) {
            applyWidth();
        }
        QWidget::changeEvent(event);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), theme::island);
        painter.setFont(font());
        const int lh = editor->lineHeight();
        const int textRight = width() - commentBand - 8;
        for (int line = editor->firstVisibleLine(); line < lineCount; ++line) {
            const int top = editor->lineTop(line);
            if (top > height()) {
                break;
            }
            if (top + lh < 0) {
                continue;
            }
            painter.setPen(line < changedLines.size() && changedLines.at(line) ? kGutterChangedNumber : kGutterNumber);
            painter.drawText(QRect(0, top, textRight, lh), Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(line + 1));
            if (markedLines.contains(line)) {
                painter.save();
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme::accent());
                painter.drawEllipse(QPointF(kMarkerDotX, top + lh / 2.0), kMarkerDotRadius, kMarkerDotRadius);
                painter.restore();
            }
        }
        const int separatorX = codeOnRight ? width() - 1 : 0;
        painter.setPen(theme::separator);
        painter.drawLine(separatorX, 0, separatorX, height());
        if (commentBand > 0 && hoveredLine >= 0 && hoveredLine < lineCount) {
            const qreal top = editor->lineTop(hoveredLine);
            const QRectF button(width() - commentBand / 2.0 - 7, top + lh / 2.0 - 7, 14, 14);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::accent());
            painter.drawRoundedRect(button, 3, 3);
            painter.setPen(Qt::white);
            painter.drawText(button, Qt::AlignCenter, QStringLiteral("+"));
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const int line = lineUnder(event->position().toPoint());
        if (line != hoveredLine) {
            hoveredLine = line;
            update();
        }
    }

    void leaveEvent(QEvent*) override
    {
        hoveredLine = -1;
        update();
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        const QPoint point = event->position().toPoint();
        const int marked = markedLineUnder(point);
        if (marked >= 0 && onMarkerClick) {
            onMarkerClick(marked, event->globalPosition().toPoint());
            return;
        }
        const int line = lineUnder(point);
        if (line >= 0 && onAddComment) {
            onAddComment(line);
        }
    }

private:
    int markedLineUnder(const QPoint& point) const
    {
        if (point.x() >= kMarkerHitWidth || lineCount == 0) {
            return -1;
        }
        const int line = editor->lineAtY(point.y());
        if (line < 0 || line >= lineCount || point.y() >= editor->lineTop(lineCount) || !markedLines.contains(line)) {
            return -1;
        }
        return line;
    }

    void applyWidth()
    {
        const int digits = QString::number(qMax(1, lineCount)).size();
        const int numbersWidth = digits * QFontMetrics(font()).horizontalAdvance(QLatin1Char('0')) + kNumberPadding;
        setFixedWidth(numbersWidth + commentBand);
    }

    int lineUnder(const QPoint& point) const
    {
        if (commentBand == 0 || point.x() < width() - commentBand || lineCount == 0) {
            return -1;
        }
        const int line = editor->lineAtY(point.y());
        if (line >= lineCount || point.y() >= editor->lineTop(lineCount)) {
            return -1;
        }
        return line;
    }

    DiffEditor* editor;
    int commentBand;
    bool codeOnRight;
    int lineCount = 0;
    int hoveredLine = -1;
    QList<bool> changedLines;
    QSet<int> markedLines;
};

class ConnectorStrip : public QWidget {
public:
    ConnectorStrip(const DiffEditor* left, const DiffEditor* right, QWidget* parent)
        : QWidget(parent), left(left), right(right)
    {
        setFixedWidth(kConnectorWidth);
    }

    const DiffDocument* document = nullptr;
    int currentChunk = -1;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), theme::island);
        if (!document) {
            return;
        }
        for (int i = 0; i < document->chunks.size(); ++i) {
            if (i != currentChunk) {
                paintChunk(painter, document->chunks.at(i), false);
            }
        }
        if (currentChunk >= 0 && currentChunk < document->chunks.size()) {
            paintChunk(painter, document->chunks.at(currentChunk), true);
        }
    }

private:
    void paintChunk(QPainter& painter, const Chunk& chunk, bool current) const
    {
        const qreal w = width();
        const qreal lt = left->lineTop(chunk.leftStart);
        const qreal lb = left->lineTop(chunk.leftStart + chunk.leftCount);
        const qreal rt = right->lineTop(chunk.rightStart);
        const qreal rb = right->lineTop(chunk.rightStart + chunk.rightCount);

        QPainterPath upper;
        upper.moveTo(0, lt);
        upper.cubicTo(w / 2, lt, w / 2, rt, w, rt);
        QPainterPath lower;
        lower.moveTo(w, rb);
        lower.cubicTo(w / 2, rb, w / 2, lb, 0, lb);
        QPainterPath band = upper;
        band.lineTo(w, rb);
        band.cubicTo(w / 2, rb, w / 2, lb, 0, lb);
        band.closeSubpath();

        painter.setPen(Qt::NoPen);
        painter.setBrush(emphasized(chunkColor(chunk.kind), current));
        painter.drawPath(band);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(emphasized(chunkEdgeColor(chunk.kind), current), 1));
        painter.drawPath(upper);
        painter.drawPath(lower);
    }

    const DiffEditor* left;
    const DiffEditor* right;
};

}

struct SideBySideDiffView::Private {
    DiffDocument document;
    int currentChunk = -1;
    DiffEditor* leftEditor = nullptr;
    DiffEditor* rightEditor = nullptr;
    LineGutter* leftGutter = nullptr;
    LineGutter* rightGutter = nullptr;
    ConnectorStrip* strip = nullptr;
    SideHeader* leftHeader = nullptr;
    SideHeader* leftFiller = nullptr;
    SideHeader* middleHeader = nullptr;
    SideHeader* rightFiller = nullptr;
    SideHeader* rightHeader = nullptr;
    bool leftShown = true;
    bool rightShown = true;
    ChunkOverlay* overlay = nullptr;
    QWidget* leftPane = nullptr;
    QWidget* rightPane = nullptr;
    ChunkMinimap* leftMinimap = nullptr;
    ChunkMinimap* rightMinimap = nullptr;

    double mapLine(double line, bool fromLeft) const;
    void applyHighlights();
    void refresh();
    void setMinimapMarks();
    void updateMinimapViewport();
    void scrollToLine(DiffEditor* editor, double line);
};

void SideBySideDiffView::Private::applyHighlights()
{
    QList<QTextEdit::ExtraSelection> leftSelections;
    QList<QTextEdit::ExtraSelection> rightSelections;
    QHash<int, QColor> leftFills;
    QHash<int, QColor> rightFills;

    const int leftSize = document.leftLines.size();
    const int rightSize = document.rightLines.size();
    for (int c = 0; c < document.chunks.size(); ++c) {
        const Chunk& chunk = document.chunks.at(c);
        const QColor fill = emphasized(chunkColor(chunk.kind), c == currentChunk);
        for (int i = 0; i < chunk.leftCount && chunk.leftStart + i < leftSize; ++i) {
            leftFills.insert(chunk.leftStart + i, fill);
        }
        for (int i = 0; i < chunk.rightCount && chunk.rightStart + i < rightSize; ++i) {
            rightFills.insert(chunk.rightStart + i, fill);
        }
        if (chunk.kind != ChunkKind::Modified) {
            continue;
        }
        const ChunkWordDiff words = chunkWordDiff(document.leftLines.mid(chunk.leftStart, chunk.leftCount),
                                                  document.rightLines.mid(chunk.rightStart, chunk.rightCount));
        for (const LineRange& range : words.oldRanges) {
            const QTextBlock block = leftEditor->document()->findBlockByNumber(chunk.leftStart + range.line);
            if (block.isValid())
                leftSelections.append(wordSelection(block, Range{range.start, range.length}));
        }
        for (const LineRange& range : words.newRanges) {
            const QTextBlock block = rightEditor->document()->findBlockByNumber(chunk.rightStart + range.line);
            if (block.isValid())
                rightSelections.append(wordSelection(block, Range{range.start, range.length}));
        }
    }

    leftEditor->setLineFills(std::move(leftFills));
    rightEditor->setLineFills(std::move(rightFills));
    leftEditor->setExtraSelections(leftSelections);
    rightEditor->setExtraSelections(rightSelections);
}

void SideBySideDiffView::Private::refresh()
{
    leftShown = !document.leftLines.isEmpty() || document.rightLines.isEmpty();
    rightShown = !document.rightLines.isEmpty() || document.leftLines.isEmpty();

    const int rows = qMax(document.leftLines.size(), document.rightLines.size());
    QTextBlockFormat format;
    format.setLeftMargin(kTextLeftMargin);
    format.setLineHeight(kLineHeightPercent, QTextBlockFormat::ProportionalHeight);
    const Language language = languageForFile(document.rightTitle);
    const QString leftText = paddedText(document.leftLines, rows);
    const QString rightText = paddedText(document.rightLines, rows);
    setDocumentText(leftEditor->document(), leftText, format);
    setDocumentText(rightEditor->document(), rightText, format);
    applySyntaxFormats(leftEditor->document(), leftText, language);
    applySyntaxFormats(rightEditor->document(), rightText, language);
    leftGutter->setLineCount(document.leftLines.size());
    rightGutter->setLineCount(document.rightLines.size());

    QList<bool> leftChanged(document.leftLines.size(), false);
    QList<bool> rightChanged(document.rightLines.size(), false);
    for (const Chunk& chunk : document.chunks) {
        for (int i = 0; i < chunk.leftCount && chunk.leftStart + i < leftChanged.size(); ++i) {
            leftChanged[chunk.leftStart + i] = true;
        }
        for (int i = 0; i < chunk.rightCount && chunk.rightStart + i < rightChanged.size(); ++i) {
            rightChanged[chunk.rightStart + i] = true;
        }
    }
    leftGutter->setChangedLines(leftChanged);
    rightGutter->setChangedLines(rightChanged);

    applyHighlights();
    strip->document = &document;
    strip->currentChunk = currentChunk;

    leftHeader->setText(document.leftTitle);
    rightHeader->setText(tr("Current version"));
    leftHeader->setVisible(leftShown);
    leftFiller->setVisible(leftShown);
    rightHeader->setVisible(rightShown);
    rightFiller->setVisible(rightShown);
    middleHeader->setVisible(leftShown && rightShown);

    leftEditor->setVisible(leftShown);
    leftPane->setVisible(leftShown);
    leftGutter->setVisible(leftShown);
    strip->setVisible(leftShown && rightShown);
    rightEditor->setVisible(rightShown);
    rightPane->setVisible(rightShown);
    rightGutter->setVisible(rightShown);
    leftEditor->setWheelRedirect(rightShown ? rightEditor : nullptr);
    leftEditor->setVerticalScrollBarPolicy(rightShown ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);

    leftEditor->verticalScrollBar()->setValue(0);
    rightEditor->verticalScrollBar()->setValue(0);
    setMinimapMarks();
    updateMinimapViewport();
    strip->update();
    overlay->update();
}

double SideBySideDiffView::Private::mapLine(double line, bool fromLeft) const
{
    struct Anchor {
        int from;
        int to;
    };
    auto anchor = [fromLeft](int leftValue, int rightValue) {
        return fromLeft ? Anchor{leftValue, rightValue} : Anchor{rightValue, leftValue};
    };
    QList<Anchor> anchors;
    anchors.append(anchor(0, 0));
    for (const Chunk& chunk : document.chunks) {
        anchors.append(anchor(chunk.leftStart, chunk.rightStart));
        anchors.append(anchor(chunk.leftStart + chunk.leftCount, chunk.rightStart + chunk.rightCount));
    }
    anchors.append(anchor(static_cast<int>(document.leftLines.size()), static_cast<int>(document.rightLines.size())));

    for (qsizetype i = 0; i + 1 < anchors.size(); ++i) {
        const Anchor& a = anchors.at(i);
        const Anchor& b = anchors.at(i + 1);
        if (line < a.from || line > b.from) {
            continue;
        }
        if (b.from == a.from) {
            return b.to;
        }
        const double t = (line - a.from) / (b.from - a.from);
        return a.to + t * (b.to - a.to);
    }
    const int targetSize = static_cast<int>(fromLeft ? document.rightLines.size() : document.leftLines.size());
    return line <= 0 ? 0 : static_cast<double>(targetSize);
}

void SideBySideDiffView::Private::setMinimapMarks()
{
    QList<MinimapMark> leftMarks;
    QList<MinimapMark> rightMarks;
    for (int c = 0; c < document.chunks.size(); ++c) {
        const Chunk& chunk = document.chunks.at(c);
        const bool current = c == currentChunk;
        if (chunk.leftCount > 0) {
            leftMarks.append({chunk.leftStart, chunk.leftCount, chunk.kind, current});
        }
        if (chunk.rightCount > 0) {
            rightMarks.append({chunk.rightStart, chunk.rightCount, chunk.kind, current});
        }
    }
    leftMinimap->setTotalLines(leftEditor->document()->blockCount());
    leftMinimap->setMarks(std::move(leftMarks));
    rightMinimap->setTotalLines(rightEditor->document()->blockCount());
    rightMinimap->setMarks(std::move(rightMarks));
}

void SideBySideDiffView::Private::updateMinimapViewport()
{
    leftMinimap->setVisibleLines(leftEditor->lineAtY(0), leftEditor->lineAtY(leftEditor->viewport()->height()));
    rightMinimap->setVisibleLines(rightEditor->lineAtY(0), rightEditor->lineAtY(rightEditor->viewport()->height()));
}

void SideBySideDiffView::Private::scrollToLine(DiffEditor* editor, double line)
{
    const double half = qMax(1, editor->viewport()->height() / editor->lineHeight()) / 2.0;
    editor->verticalScrollBar()->setValue(editor->documentYOfLine(qMax(0.0, line - half)));
}

SideBySideDiffView::SideBySideDiffView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    d->leftEditor = new DiffEditor(this);
    d->rightEditor = new DiffEditor(this);
    d->leftEditor->setObjectName(QStringLiteral("leftEditor"));
    d->rightEditor->setObjectName(QStringLiteral("rightEditor"));
    d->leftEditor->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d->leftEditor->setTextRightMargin(kLeftTextMargin);
    d->leftEditor->setWheelRedirect(d->rightEditor);
    d->leftGutter = new LineGutter(d->leftEditor, false, false, this);
    d->rightGutter = new LineGutter(d->rightEditor, true, true, this);
    d->strip = new ConnectorStrip(d->leftEditor, d->rightEditor, this);
    d->leftHeader = new SideHeader(this);
    d->leftFiller = new SideHeader(this);
    d->middleHeader = new SideHeader(this);
    d->rightFiller = new SideHeader(this);
    d->rightHeader = new SideHeader(this);
    d->leftGutter->setObjectName(QStringLiteral("leftGutter"));
    d->rightGutter->setObjectName(QStringLiteral("rightGutter"));
    d->strip->setObjectName(QStringLiteral("connectorStrip"));

    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->setRowStretch(1, 1);
    layout->addWidget(d->leftHeader, 0, 0);
    layout->addWidget(d->leftFiller, 0, 1);
    layout->addWidget(d->middleHeader, 0, 2);
    layout->addWidget(d->rightFiller, 0, 3);
    layout->addWidget(d->rightHeader, 0, 4);
    d->leftMinimap = new ChunkMinimap(this);
    d->rightMinimap = new ChunkMinimap(this);
    d->leftMinimap->setObjectName(QStringLiteral("leftMinimap"));
    d->rightMinimap->setObjectName(QStringLiteral("rightMinimap"));
    d->leftPane = makePane(this, d->leftEditor, d->leftMinimap);
    d->rightPane = makePane(this, d->rightEditor, d->rightMinimap);

    layout->addWidget(d->leftPane, 1, 0);
    layout->addWidget(d->leftGutter, 1, 1);
    layout->addWidget(d->strip, 1, 2);
    layout->addWidget(d->rightGutter, 1, 3);
    layout->addWidget(d->rightPane, 1, 4);

    d->overlay = new ChunkOverlay(this);
    d->overlay->setGeometry(rect());
    d->overlay->raise();
    d->overlay->paintMarks = [p = d.get()](QPainter& painter) {
        for (int i = 0; i < p->document.chunks.size(); ++i) {
            const Chunk& chunk = p->document.chunks.at(i);
            const bool current = i == p->currentChunk;
            paintRangeMarks(painter, p->overlay, p->leftEditor, chunk.leftStart, chunk.leftCount, chunk.kind, current);
            paintRangeMarks(painter, p->overlay, p->rightEditor, chunk.rightStart, chunk.rightCount, chunk.kind, current);
        }
    };

    d->rightGutter->onAddComment = [this](int line) { emit addCommentRequested(line); };
    d->leftGutter->onMarkerClick = [this](int line, QPoint globalPos) { emit lineMarkerClicked(false, line, globalPos); };
    d->rightGutter->onMarkerClick = [this](int line, QPoint globalPos) { emit lineMarkerClicked(true, line, globalPos); };

    connect(d->leftEditor->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        d->leftGutter->update();
        d->rightGutter->update();
        d->strip->update();
        d->updateMinimapViewport();
        d->overlay->update();
    });
    connect(d->rightEditor->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        QScrollBar* leftBar = d->leftEditor->verticalScrollBar();
        if (value >= d->rightEditor->verticalScrollBar()->maximum()) {
            leftBar->setValue(leftBar->maximum());
        } else {
            const double leftLine = d->mapLine(d->rightEditor->lineAtDocumentY(value), false);
            leftBar->setValue(d->leftEditor->documentYOfLine(leftLine));
        }
        d->leftGutter->update();
        d->rightGutter->update();
        d->strip->update();
        d->updateMinimapViewport();
        d->overlay->update();
    });

    connect(d->leftMinimap, &ChunkMinimap::lineRequested, this, [this](double line) {
        if (d->rightShown) {
            d->scrollToLine(d->rightEditor, d->mapLine(line, true));
        } else {
            d->scrollToLine(d->leftEditor, line);
        }
    });
    connect(d->rightMinimap, &ChunkMinimap::lineRequested, this,
            [this](double line) { d->scrollToLine(d->rightEditor, line); });

    new EventTap(d->leftEditor, [this](QEvent* event) {
        if (event->type() == QEvent::Resize) {
            d->updateMinimapViewport();
        }
    });
    new EventTap(d->rightEditor, [this](QEvent* event) {
        if (event->type() == QEvent::Resize) {
            d->updateMinimapViewport();
        }
    });

    new EventTap(this, [this](QEvent* event) {
        if (event->type() == QEvent::Resize) {
            d->overlay->setGeometry(rect());
        } else if (event->type() == QEvent::FontChange) {
            d->leftEditor->setFont(font());
            d->rightEditor->setFont(font());
            d->leftGutter->setFont(font());
            d->rightGutter->setFont(font());
            d->strip->update();
            d->overlay->update();
        }
    });
    setFont(editorFont());
}

SideBySideDiffView::~SideBySideDiffView() = default;

void SideBySideDiffView::setDocument(const DiffDocument& document)
{
    perf::Span span(QStringLiteral("diff.setDocument.sideBySide"), QStringLiteral("chunks=%1").arg(document.chunks.size()));
    d->document = document;
    d->currentChunk = document.chunks.isEmpty() ? -1 : 0;
    d->leftGutter->setMarkedLines({});
    d->rightGutter->setMarkedLines({});
    d->refresh();
    emit currentChunkChanged(d->currentChunk, static_cast<int>(d->document.chunks.size()));
}

void SideBySideDiffView::setLineMarkers(const QList<int>& leftLines, const QList<int>& rightLines)
{
    d->leftGutter->setMarkedLines(QSet<int>(leftLines.begin(), leftLines.end()));
    d->rightGutter->setMarkedLines(QSet<int>(rightLines.begin(), rightLines.end()));
}

const DiffDocument& SideBySideDiffView::document() const { return d->document; }

int SideBySideDiffView::chunkCount() const { return static_cast<int>(d->document.chunks.size()); }

int SideBySideDiffView::currentChunk() const { return d->currentChunk; }

void SideBySideDiffView::goToChunk(int index)
{
    if (index < 0 || index >= chunkCount()) {
        return;
    }
    d->currentChunk = index;
    d->strip->currentChunk = index;
    d->applyHighlights();
    d->setMinimapMarks();
    d->overlay->update();
    const Chunk& chunk = d->document.chunks.at(index);
    DiffEditor* scroller = d->rightShown ? d->rightEditor : d->leftEditor;
    const int line = d->rightShown ? chunk.rightStart : chunk.leftStart;
    const int visibleLines = qMax(1, scroller->viewport()->height() / scroller->lineHeight());
    const int top = qMax(0, line - visibleLines / 3);
    scroller->verticalScrollBar()->setValue(scroller->documentYOfLine(top));
    d->strip->update();
    emit currentChunkChanged(index, chunkCount());
}

void SideBySideDiffView::nextChunk() { goToChunk(d->currentChunk + 1); }

void SideBySideDiffView::previousChunk() { goToChunk(d->currentChunk - 1); }

}
