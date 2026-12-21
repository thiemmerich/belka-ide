#include "diff/unifieddiffview.h"

#include "diff/chunkminimap.h"

#include <QAbstractTextDocumentLayout>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QSignalSpy>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextEdit>
#include <QTextLayout>
#include <QTest>

using belka::diff::ChunkMinimap;
using belka::diff::Chunk;
using belka::diff::ChunkKind;
using belka::diff::DiffDocument;
using belka::diff::UnifiedDiffView;

class tst_UnifiedDiffView : public QObject {
    Q_OBJECT

private slots:
    void buildsRowsForModifiedAndAdded();
    void buildsRowsForRemoved();
    void navigationStaysWithinBounds();
    void documentWithoutChunks();
    void survivesShowAndGoToChunk();
    void fontChangeWidensNumberGutter();
    void lineHeightIsCompact();
    void lineHeightAndSyntaxSurviveRefresh();
    void addedLinesFillBackgroundWithoutGaps();
    void minimapClickScrollsToLine();
    void chunkPastTheLinesDoesNotCrash();
    void lineMarkerClickEmitsSideAndLine();
    void setDocumentClearsLineMarkers();

private:
    static DiffDocument modifiedAndAdded();
    static DiffDocument twoChunks();
    static DiffDocument addedRunDocument();
};

DiffDocument tst_UnifiedDiffView::addedRunDocument()
{
    DiffDocument doc;
    doc.leftLines = {QStringLiteral("ctx")};
    doc.rightLines = {QStringLiteral("ctx"), QStringLiteral("novo 1"), QStringLiteral("novo 2"),
                      QStringLiteral("novo 3")};
    doc.chunks = {Chunk{1, 0, 1, 3, ChunkKind::Added}};
    return doc;
}

DiffDocument tst_UnifiedDiffView::modifiedAndAdded()
{
    DiffDocument doc;
    doc.leftLines = {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")};
    doc.rightLines = {QStringLiteral("a"), QStringLiteral("B"), QStringLiteral("c"), QStringLiteral("d"),
                      QStringLiteral("e")};
    doc.chunks = {
        Chunk{1, 1, 1, 1, ChunkKind::Modified},
        Chunk{4, 0, 4, 1, ChunkKind::Added},
    };
    return doc;
}

DiffDocument tst_UnifiedDiffView::twoChunks()
{
    DiffDocument doc;
    doc.leftLines = {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")};
    doc.rightLines = {QStringLiteral("a"), QStringLiteral("B"), QStringLiteral("c"), QStringLiteral("D")};
    doc.chunks = {
        Chunk{1, 1, 1, 1, ChunkKind::Modified},
        Chunk{3, 1, 3, 1, ChunkKind::Modified},
    };
    return doc;
}

void tst_UnifiedDiffView::buildsRowsForModifiedAndAdded()
{
    UnifiedDiffView view;
    view.setDocument(modifiedAndAdded());
    QCOMPARE(view.rowCount(), 6);
    QCOMPARE(view.chunkCount(), 2);
}

void tst_UnifiedDiffView::buildsRowsForRemoved()
{
    DiffDocument doc;
    doc.leftLines = {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("z")};
    doc.rightLines = {QStringLiteral("x"), QStringLiteral("z")};
    doc.chunks = {Chunk{1, 1, 1, 0, ChunkKind::Removed}};

    UnifiedDiffView view;
    view.setDocument(doc);
    QCOMPARE(view.rowCount(), 3);
}

void tst_UnifiedDiffView::navigationStaysWithinBounds()
{
    UnifiedDiffView view;
    QSignalSpy spy(&view, &UnifiedDiffView::currentChunkChanged);
    view.setDocument(twoChunks());

    QCOMPARE(view.currentChunk(), 0);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst(), (QVariantList{0, 2}));

    view.nextChunk();
    QCOMPARE(view.currentChunk(), 1);

    view.nextChunk();
    QCOMPARE(view.currentChunk(), 1);

    view.previousChunk();
    QCOMPARE(view.currentChunk(), 0);

    view.goToChunk(5);
    QCOMPARE(view.currentChunk(), 0);
}

void tst_UnifiedDiffView::documentWithoutChunks()
{
    UnifiedDiffView view;
    QSignalSpy spy(&view, &UnifiedDiffView::currentChunkChanged);

    DiffDocument doc;
    doc.leftLines = {QStringLiteral("a"), QStringLiteral("b")};
    doc.rightLines = {QStringLiteral("a"), QStringLiteral("b")};
    view.setDocument(doc);

    QCOMPARE(view.currentChunk(), -1);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst(), (QVariantList{-1, 0}));
    QCOMPARE(view.rowCount(), static_cast<int>(doc.rightLines.size()));
}

void tst_UnifiedDiffView::survivesShowAndGoToChunk()
{
    UnifiedDiffView view;
    view.resize(400, 300);
    view.setDocument(twoChunks());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.goToChunk(1);
    QCOMPARE(view.currentChunk(), 1);
}

void tst_UnifiedDiffView::fontChangeWidensNumberGutter()
{
    UnifiedDiffView view;
    view.setDocument(twoChunks());
    QWidget* gutter = view.findChild<QWidget*>(QStringLiteral("lineGutter"));
    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("diffEditor"));
    const int before = gutter->width();

    QFont bigger = view.font();
    bigger.setPointSize(24);
    view.setFont(bigger);

    QVERIFY(gutter->width() > before);
    QCOMPARE(editor->font().pointSize(), 24);
}

void tst_UnifiedDiffView::lineHeightIsCompact()
{
    UnifiedDiffView view;
    view.setDocument(modifiedAndAdded());
    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("diffEditor"));
    const qreal height = editor->document()->documentLayout()
                             ->blockBoundingRect(editor->document()->firstBlock()).height();

    QVERIFY(height <= 1.2 * QFontMetrics(editor->font()).lineSpacing());
}

void tst_UnifiedDiffView::lineHeightAndSyntaxSurviveRefresh()
{
    DiffDocument doc;
    doc.leftTitle = QStringLiteral("a.cpp");
    doc.rightTitle = QStringLiteral("a.cpp");
    doc.leftLines = {QStringLiteral("int a = 1;")};
    doc.rightLines = {QStringLiteral("int a = 2;")};
    Chunk chunk;
    chunk.leftCount = 1;
    chunk.rightCount = 1;
    doc.chunks.append(chunk);

    UnifiedDiffView view;
    view.resize(600, 400);
    view.setDocument(doc);
    view.show();

    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("diffEditor"));
    QVERIFY(editor);
    const QTextBlock block = editor->document()->firstBlock();
    QCOMPARE(block.blockFormat().lineHeightType(), QTextBlockFormat::ProportionalHeight);
    QCOMPARE(block.blockFormat().lineHeight(), 115.0);
    bool keywordColored = false;
    for (const QTextLayout::FormatRange& range : block.layout()->formats()) {
        keywordColored = keywordColored || (range.start <= 0 && range.start + range.length > 0);
    }
    QVERIFY(keywordColored);
}

void tst_UnifiedDiffView::addedLinesFillBackgroundWithoutGaps()
{
    UnifiedDiffView view;
    view.resize(600, 400);
    view.setDocument(addedRunDocument());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("diffEditor"));
    QAbstractTextDocumentLayout* layout = editor->document()->documentLayout();
    const QRectF first = layout->blockBoundingRect(editor->document()->findBlockByNumber(1));
    const QRectF last = layout->blockBoundingRect(editor->document()->findBlockByNumber(3));
    const QPoint origin = editor->viewport()->mapTo(&view, QPoint(0, 0));
    const int x = origin.x() + 2;
    const int top = origin.y() + qRound(first.top());
    const int bottom = origin.y() + qRound(last.bottom()) - 1;

    const QImage image = view.grab().toImage();
    const QRgb added = QColor("#294436").lighter(112).rgb();
    const QRgb edge = QColor("#4B7046").lighter(112).rgb();
    int gaps = 0;
    for (int y = top; y <= bottom; ++y) {
        const QRgb color = image.pixelColor(x, y).rgb();
        const bool boundary = y == top || y == bottom;
        if (color != added && !(boundary && color == edge)) {
            ++gaps;
        }
    }
    QCOMPARE(gaps, 0);
}

void tst_UnifiedDiffView::minimapClickScrollsToLine()
{
    DiffDocument doc;
    doc.leftTitle = QStringLiteral("antes");
    doc.rightTitle = QStringLiteral("depois");
    for (int i = 0; i < 600; ++i) {
        doc.leftLines.append(QStringLiteral("linha %1").arg(i));
        doc.rightLines.append(QStringLiteral("linha %1").arg(i));
    }
    doc.rightLines[10] = QStringLiteral("alterada");
    doc.chunks = {Chunk{10, 1, 10, 1, ChunkKind::Modified}, Chunk{300, 1, 300, 1, ChunkKind::Modified}};

    UnifiedDiffView view;
    view.resize(400, 300);
    view.setDocument(doc);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("diffEditor"));
    auto* minimap = view.findChild<ChunkMinimap*>(QStringLiteral("minimap"));
    QCOMPARE(minimap->marks().size(), qsizetype(2));
    QVERIFY(minimap->marks().at(0).current);

    QTest::mouseClick(minimap, Qt::LeftButton, Qt::NoModifier, QPoint(4, minimap->height() / 2));

    const int top = editor->cursorForPosition(QPoint(0, 0)).blockNumber();
    QVERIFY(top >= 280 && top <= 320);
    QVERIFY(minimap->visibleRect().top() > 0);
}

void tst_UnifiedDiffView::chunkPastTheLinesDoesNotCrash()
{
    UnifiedDiffView view;
    DiffDocument doc;
    doc.leftTitle = QStringLiteral("antes");
    doc.rightTitle = QStringLiteral("depois");
    doc.leftLines = {QStringLiteral("a")};
    doc.chunks = {Chunk{0, 1, 0, 1, ChunkKind::Modified}};
    view.setDocument(doc);
    view.show();
    QCOMPARE(view.chunkCount(), 1);
    view.nextChunk();
    QCOMPARE(view.currentChunk(), 0);
}

void tst_UnifiedDiffView::lineMarkerClickEmitsSideAndLine()
{
    constexpr int kPrefixAndCommentBand = 14 + 18;

    UnifiedDiffView view;
    view.resize(400, 300);
    view.setDocument(modifiedAndAdded());
    view.setLineMarkers({1}, {4});
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("diffEditor"));
    QWidget* gutter = view.findChild<QWidget*>(QStringLiteral("lineGutter"));
    const int numberWidth = (gutter->width() - kPrefixAndCommentBand) / 2;
    QSignalSpy spy(&view, &UnifiedDiffView::lineMarkerClicked);

    auto gutterYOfRow = [&](int row) {
        const QTextBlock block = editor->document()->findBlockByNumber(row);
        const QRect rect = editor->cursorRect(QTextCursor(block));
        return gutter->mapFromGlobal(editor->viewport()->mapToGlobal(rect.center())).y();
    };

    QTest::mouseClick(gutter, Qt::LeftButton, Qt::NoModifier, QPoint(4, gutterYOfRow(1)));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), false);
    QCOMPARE(spy.at(0).at(1).toInt(), 1);

    QTest::mouseClick(gutter, Qt::LeftButton, Qt::NoModifier,
                      QPoint(numberWidth + 4, gutterYOfRow(5)));
    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy.at(1).at(0).toBool(), true);
    QCOMPARE(spy.at(1).at(1).toInt(), 4);

    QTest::mouseClick(gutter, Qt::LeftButton, Qt::NoModifier, QPoint(4, gutterYOfRow(0)));
    QCOMPARE(spy.count(), 2);
}

void tst_UnifiedDiffView::setDocumentClearsLineMarkers()
{
    UnifiedDiffView view;
    view.resize(400, 300);
    view.setDocument(modifiedAndAdded());
    view.setLineMarkers({1}, {});
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("diffEditor"));
    QWidget* gutter = view.findChild<QWidget*>(QStringLiteral("lineGutter"));
    const int y = gutter->mapFromGlobal(editor->viewport()->mapToGlobal(
                      editor->cursorRect(QTextCursor(editor->document()->findBlockByNumber(1))).center())).y();
    QSignalSpy spy(&view, &UnifiedDiffView::lineMarkerClicked);

    view.setDocument(modifiedAndAdded());
    QTest::mouseClick(gutter, Qt::LeftButton, Qt::NoModifier, QPoint(4, y));
    QCOMPARE(spy.count(), 0);
}

QTEST_MAIN(tst_UnifiedDiffView)
#include "tst_unifieddiffview.moc"
