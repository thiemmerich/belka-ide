#include "diff/unifieddiffview.h"

#include "theme/theme.h"
#include "diff/chunkminimap.h"
#include "diff/codehighlighter.h"
#include "diff/textdocument.h"
#include "diff/worddiff.h"

#include <QColor>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSet>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>

#include <functional>

#include "perf/perflog.h"

namespace belka::diff {

namespace {

const QColor kEditorText("#BCBEC4");
const QColor kGutterNumber("#4B5059");
const QColor kGutterChangedNumber("#A1A6AE");
const QColor kModifiedWord("#2F5585");
const QColor kAddedLine("#294436");
const QColor kRemovedLine("#3C3E42");
const QColor kAddedMark("#73BD79");
const QColor kModifiedEdge("#3B5E8C");
const QColor kAddedEdge("#4B7046");
const QColor kRemovedEdge("#5A5D63");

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

QColor emphasized(const QColor& color, bool current)
{
    return current ? color.lighter(112) : color;
}

constexpr int kNumberPadding = 16;
constexpr int kPrefixWidth = 14;
constexpr int kCommentBandWidth = 18;
constexpr int kMarkerDotX = 4;
constexpr int kMarkerDotRadius = 3;
constexpr int kMarkerHitWidth = 10;
constexpr int kLineHeightPercent = 115;

const char kScrollBarStyle[] =
    "QScrollBar:vertical { background: transparent; width: 8px; margin: 0px; border: none; }"
    "QScrollBar::handle:vertical { background: #45484D; border-radius: 4px; min-height: 24px; }"
    "QScrollBar:horizontal { background: transparent; height: 8px; margin: 0px; border: none; }"
    "QScrollBar::handle:horizontal { background: #45484D; border-radius: 4px; min-width: 24px; }"
    "QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; background: none; border: none; }"
    "QScrollBar::add-page, QScrollBar::sub-page { background: none; }";

enum class RowKind { Context, Removed, Added };

struct Row {
    RowKind kind = RowKind::Context;
    int leftLine = -1;
    int rightLine = -1;
    QString text;
};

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

    void setLineFills(QHash<int, QColor> fills)
    {
        lineFills = std::move(fills);
        viewport()->update();
    }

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

    int lineAtY(int y) const { return cursorForPosition(QPoint(0, y)).blockNumber(); }

    int documentYOfLine(double line) const
    {
        if (line <= 0) {
            return 0;
        }
        const QTextBlock block = document()->findBlockByNumber(static_cast<int>(line));
        if (!block.isValid()) {
            return qRound(document()->documentLayout()->documentSize().height());
        }
        return qRound(document()->documentLayout()->blockBoundingRect(block).top());
    }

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

private:
    QRectF blockRect(const QTextBlock& block) const
    {
        return document()->documentLayout()->blockBoundingRect(block).translated(0, -verticalScrollBar()->value());
    }

    qreal linePitch() const { return QFontMetricsF(font()).lineSpacing() * kLineHeightPercent / 100.0; }

    qreal leading() const { return linePitch() - QFontMetricsF(font()).lineSpacing(); }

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

void paintRegionMarks(QPainter& painter, const QWidget* overlay, const DiffEditor* editor, int first, int size,
                      ChunkKind kind, bool current)
{
    if (size <= 0 || editor->isHidden()) {
        return;
    }
    const QRect area(overlay->mapFromGlobal(editor->viewport()->mapToGlobal(QPoint(0, 0))), editor->viewport()->size());
    const int top = area.top() + editor->lineTop(first);
    const int bottom = area.top() + editor->lineTop(first + size);
    const QColor edge = emphasized(chunkEdgeColor(kind), current);
    painter.save();
    painter.setClipRect(area);
    painter.fillRect(area.left(), top, area.width(), 1, edge);
    painter.fillRect(area.left(), bottom - 1, area.width(), 1, edge);
    painter.restore();
}

class UnifiedGutter : public QWidget {
public:
    UnifiedGutter(DiffEditor* editor, const QList<Row>* rows, QWidget* parent)
        : QWidget(parent), editor(editor), rows(rows)
    {
        setMouseTracking(true);
        updateLayout(1);
    }

    std::function<void(int)> onAddComment;
    std::function<void(bool, int, QPoint)> onMarkerClick;

    void setMarkedLines(QSet<int> left, QSet<int> right)
    {
        leftMarked = std::move(left);
        rightMarked = std::move(right);
        update();
    }

    void updateLayout(int maxLineNumber)
    {
        maxLine = maxLineNumber;
        const int digits = QString::number(qMax(1, maxLineNumber)).size();
        numberWidth = digits * QFontMetrics(font()).horizontalAdvance(QLatin1Char('0')) + kNumberPadding;
        setFixedWidth(2 * numberWidth + kPrefixWidth + kCommentBandWidth);
        update();
    }

protected:
    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::FontChange) {
            updateLayout(maxLine);
        }
        QWidget::changeEvent(event);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), theme::island);
        painter.setFont(font());
        const int lh = editor->lineHeight();
        const int count = static_cast<int>(rows->size());
        for (int line = editor->firstVisibleLine(); line < count; ++line) {
            const int top = editor->lineTop(line);
            if (top > height()) {
                break;
            }
            if (top + lh < 0) {
                continue;
            }
            const Row& row = rows->at(line);
            if (row.leftLine >= 0) {
                painter.setPen(row.kind == RowKind::Removed ? kGutterChangedNumber : kGutterNumber);
                painter.drawText(QRect(0, top, numberWidth - 8, lh), Qt::AlignRight | Qt::AlignVCenter,
                                 QString::number(row.leftLine + 1));
            }
            if (row.rightLine >= 0) {
                painter.setPen(row.kind == RowKind::Added ? kGutterChangedNumber : kGutterNumber);
                painter.drawText(QRect(numberWidth, top, numberWidth - 8, lh), Qt::AlignRight | Qt::AlignVCenter,
                                 QString::number(row.rightLine + 1));
            }
            const QRect prefixRect(2 * numberWidth, top, kPrefixWidth, lh);
            if (row.kind == RowKind::Removed) {
                painter.drawText(prefixRect, Qt::AlignCenter, QStringLiteral("-"));
            } else if (row.kind == RowKind::Added) {
                painter.setPen(kAddedMark);
                painter.drawText(prefixRect, Qt::AlignCenter, QStringLiteral("+"));
            }
            if (row.leftLine >= 0 && leftMarked.contains(row.leftLine)) {
                drawMarker(painter, kMarkerDotX, top, lh);
            }
            if (row.rightLine >= 0 && rightMarked.contains(row.rightLine)) {
                drawMarker(painter, numberWidth + kMarkerDotX, top, lh);
            }
        }
        painter.setPen(theme::separator);
        painter.drawLine(width() - 1, 0, width() - 1, height());
        if (hoveredLine >= 0 && hoveredLine < count) {
            const qreal top = editor->lineTop(hoveredLine);
            const QRectF button(width() - kCommentBandWidth / 2.0 - 7, top + lh / 2.0 - 7, 14, 14);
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
        const int line = commentableLineUnder(event->position().toPoint());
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
        if (markerClickAt(point, event->globalPosition().toPoint())) {
            return;
        }
        const int line = commentableLineUnder(point);
        if (line >= 0 && onAddComment) {
            onAddComment(rows->at(line).rightLine);
        }
    }

private:
    void drawMarker(QPainter& painter, int x, int top, int lh) const
    {
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme::accent());
        painter.drawEllipse(QPointF(x, top + lh / 2.0), kMarkerDotRadius, kMarkerDotRadius);
        painter.restore();
    }

    bool markerClickAt(const QPoint& point, const QPoint& globalPos) const
    {
        const int count = static_cast<int>(rows->size());
        if (!onMarkerClick || count == 0 || point.y() >= editor->lineTop(count)) {
            return false;
        }
        const int line = editor->lineAtY(point.y());
        if (line < 0 || line >= count) {
            return false;
        }
        const Row& row = rows->at(line);
        if (point.x() < kMarkerHitWidth && row.leftLine >= 0 && leftMarked.contains(row.leftLine)) {
            onMarkerClick(false, row.leftLine, globalPos);
            return true;
        }
        if (point.x() >= numberWidth && point.x() < numberWidth + kMarkerHitWidth && row.rightLine >= 0
            && rightMarked.contains(row.rightLine)) {
            onMarkerClick(true, row.rightLine, globalPos);
            return true;
        }
        return false;
    }

    int commentableLineUnder(const QPoint& point) const
    {
        const int count = static_cast<int>(rows->size());
        if (point.x() < width() - kCommentBandWidth || count == 0) {
            return -1;
        }
        const int line = editor->lineAtY(point.y());
        if (line < 0 || line >= count || point.y() >= editor->lineTop(count)) {
            return -1;
        }
        return rows->at(line).rightLine >= 0 ? line : -1;
    }

    DiffEditor* editor;
    const QList<Row>* rows;
    int numberWidth = 0;
    int maxLine = 1;
    int hoveredLine = -1;
    QSet<int> leftMarked;
    QSet<int> rightMarked;
};

}

struct UnifiedDiffView::Private {
    DiffDocument document;
    QList<Row> rows;
    QList<int> chunkFirstRow;
    int currentChunk = -1;
    DiffEditor* editor = nullptr;
    UnifiedGutter* gutter = nullptr;
    ChunkOverlay* overlay = nullptr;
    ChunkMinimap* minimap = nullptr;

    void buildRows();
    void applyHighlights();
    void refresh();
    void setMinimapMarks();
    void updateMinimapViewport();
    void scrollToLine(double line);
};

void UnifiedDiffView::Private::buildRows()
{
    rows.clear();
    chunkFirstRow.clear();
    int left = 0;
    int right = 0;
    auto addContext = [&] {
        rows.append({RowKind::Context, left, right, document.rightLines.value(right)});
        ++left;
        ++right;
    };
    for (const Chunk& chunk : document.chunks) {
        while (right < chunk.rightStart && right < document.rightLines.size()) {
            addContext();
        }
        chunkFirstRow.append(static_cast<int>(rows.size()));
        for (int i = 0; i < chunk.leftCount; ++i) {
            rows.append({RowKind::Removed, chunk.leftStart + i, -1, document.leftLines.value(chunk.leftStart + i)});
        }
        for (int i = 0; i < chunk.rightCount; ++i) {
            rows.append({RowKind::Added, -1, chunk.rightStart + i, document.rightLines.value(chunk.rightStart + i)});
        }
        left = chunk.leftStart + chunk.leftCount;
        right = chunk.rightStart + chunk.rightCount;
    }
    while (right < document.rightLines.size()) {
        addContext();
    }
}

void UnifiedDiffView::Private::applyHighlights()
{
    QTextDocument* doc = editor->document();
    QList<QTextEdit::ExtraSelection> selections;
    QHash<int, QColor> fills;

    for (int c = 0; c < document.chunks.size(); ++c) {
        const Chunk& chunk = document.chunks.at(c);
        const int first = chunkFirstRow.at(c);
        const int size = chunk.leftCount + chunk.rightCount;
        for (int i = first; i < first + size; ++i) {
            const QColor base = rows.at(i).kind == RowKind::Removed ? kRemovedLine : kAddedLine;
            fills.insert(i, emphasized(base, c == currentChunk));
        }
    }
    editor->setLineFills(std::move(fills));

    for (int c = 0; c < document.chunks.size(); ++c) {
        const Chunk& chunk = document.chunks.at(c);
        if (chunk.kind != ChunkKind::Modified) {
            continue;
        }
        const int first = chunkFirstRow.at(c);
        const ChunkWordDiff words = chunkWordDiff(document.leftLines.mid(chunk.leftStart, chunk.leftCount),
                                                  document.rightLines.mid(chunk.rightStart, chunk.rightCount));
        for (const LineRange& range : words.oldRanges) {
            selections.append(wordSelection(doc->findBlockByNumber(first + range.line), Range{range.start, range.length}));
        }
        for (const LineRange& range : words.newRanges) {
            selections.append(wordSelection(doc->findBlockByNumber(first + chunk.leftCount + range.line),
                                            Range{range.start, range.length}));
        }
    }

    editor->setExtraSelections(selections);
}

void UnifiedDiffView::Private::refresh()
{
    QStringList texts;
    for (const Row& row : rows) {
        texts.append(row.text);
    }
    QTextBlockFormat format;
    format.setLineHeight(kLineHeightPercent, QTextBlockFormat::ProportionalHeight);
    const QString text = texts.join(QLatin1Char('\n'));
    setDocumentText(editor->document(), text, format);
    applySyntaxFormats(editor->document(), text, languageForFile(document.rightTitle));
    gutter->updateLayout(static_cast<int>(qMax(document.leftLines.size(), document.rightLines.size())));
    applyHighlights();
    editor->verticalScrollBar()->setValue(0);
    setMinimapMarks();
    updateMinimapViewport();
    overlay->update();
}

void UnifiedDiffView::Private::setMinimapMarks()
{
    QList<MinimapMark> marks;
    for (int c = 0; c < document.chunks.size(); ++c) {
        const Chunk& chunk = document.chunks.at(c);
        const int size = chunk.leftCount + chunk.rightCount;
        if (size > 0) {
            marks.append({chunkFirstRow.at(c), size, chunk.kind, c == currentChunk});
        }
    }
    minimap->setTotalLines(editor->document()->blockCount());
    minimap->setMarks(std::move(marks));
}

void UnifiedDiffView::Private::updateMinimapViewport()
{
    minimap->setVisibleLines(editor->lineAtY(0), editor->lineAtY(editor->viewport()->height()));
}

void UnifiedDiffView::Private::scrollToLine(double line)
{
    const double half = qMax(1, editor->viewport()->height() / editor->lineHeight()) / 2.0;
    editor->verticalScrollBar()->setValue(editor->documentYOfLine(qMax(0.0, line - half)));
}

UnifiedDiffView::UnifiedDiffView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    d->editor = new DiffEditor(this);
    d->gutter = new UnifiedGutter(d->editor, &d->rows, this);
    d->minimap = new ChunkMinimap(this);
    d->editor->setObjectName(QStringLiteral("diffEditor"));
    d->gutter->setObjectName(QStringLiteral("lineGutter"));
    d->minimap->setObjectName(QStringLiteral("minimap"));

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(d->gutter);
    layout->addWidget(d->editor, 1);
    layout->addWidget(d->minimap);

    d->overlay = new ChunkOverlay(this);
    d->overlay->setGeometry(rect());
    d->overlay->raise();
    d->overlay->paintMarks = [p = d.get()](QPainter& painter) {
        for (int c = 0; c < p->document.chunks.size(); ++c) {
            const Chunk& chunk = p->document.chunks.at(c);
            paintRegionMarks(painter, p->overlay, p->editor, p->chunkFirstRow.at(c),
                             chunk.leftCount + chunk.rightCount, chunk.kind, c == p->currentChunk);
        }
    };

    d->gutter->onAddComment = [this](int rightLine) { emit addCommentRequested(rightLine); };
    d->gutter->onMarkerClick = [this](bool rightSide, int line, QPoint globalPos) {
        emit lineMarkerClicked(rightSide, line, globalPos);
    };

    connect(d->editor->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        d->gutter->update();
        d->updateMinimapViewport();
        d->overlay->update();
    });
    connect(d->minimap, &ChunkMinimap::lineRequested, this, [this](double line) { d->scrollToLine(line); });
    new EventTap(d->editor, [this](QEvent* event) {
        if (event->type() == QEvent::Resize) {
            d->updateMinimapViewport();
        }
    });

    new EventTap(this, [this](QEvent* event) {
        if (event->type() == QEvent::Resize) {
            d->overlay->setGeometry(rect());
        } else if (event->type() == QEvent::FontChange) {
            d->editor->setFont(font());
            d->gutter->setFont(font());
            d->overlay->update();
        }
    });
    setFont(editorFont());
}

UnifiedDiffView::~UnifiedDiffView() = default;

void UnifiedDiffView::setDocument(const DiffDocument& document)
{
    perf::Span span(QStringLiteral("diff.setDocument.unified"), QStringLiteral("chunks=%1").arg(document.chunks.size()));
    d->document = document;
    d->buildRows();
    d->currentChunk = document.chunks.isEmpty() ? -1 : 0;
    d->gutter->setMarkedLines({}, {});
    d->refresh();
    emit currentChunkChanged(d->currentChunk, chunkCount());
}

void UnifiedDiffView::setLineMarkers(const QList<int>& leftLines, const QList<int>& rightLines)
{
    d->gutter->setMarkedLines(QSet<int>(leftLines.begin(), leftLines.end()),
                              QSet<int>(rightLines.begin(), rightLines.end()));
}

const DiffDocument& UnifiedDiffView::document() const { return d->document; }

int UnifiedDiffView::rowCount() const { return static_cast<int>(d->rows.size()); }

int UnifiedDiffView::chunkCount() const { return static_cast<int>(d->document.chunks.size()); }

int UnifiedDiffView::currentChunk() const { return d->currentChunk; }

void UnifiedDiffView::goToChunk(int index)
{
    if (index < 0 || index >= chunkCount()) {
        return;
    }
    d->currentChunk = index;
    d->applyHighlights();
    d->setMinimapMarks();
    d->overlay->update();
    const int visibleLines = qMax(1, d->editor->viewport()->height() / d->editor->lineHeight());
    d->editor->verticalScrollBar()->setValue(qMax(0, d->chunkFirstRow.at(index) - visibleLines / 3));
    emit currentChunkChanged(index, chunkCount());
}

void UnifiedDiffView::nextChunk() { goToChunk(d->currentChunk + 1); }

void UnifiedDiffView::previousChunk() { goToChunk(d->currentChunk - 1); }

}
