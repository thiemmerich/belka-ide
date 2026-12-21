#include "diff/sidebysidediffview.h"

#include "diff/chunkminimap.h"
#include "theme/theme.h"

#include <QAbstractTextDocumentLayout>
#include <QFont>
#include <QScrollBar>
#include <QFontMetrics>
#include <QImage>
#include <QSignalSpy>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextLayout>
#include <QTextEdit>
#include <QTest>

using belka::diff::Chunk;
using belka::diff::ChunkKind;
using belka::diff::DiffDocument;
using belka::diff::ChunkMinimap;
using belka::diff::SideBySideDiffView;

class tst_SideBySideDiffView : public QObject {
    Q_OBJECT

private slots:
    void emptyBeforeDocument();
    void loadsDocumentAndSelectsFirstChunk();
    void navigationStaysWithinBounds();
    void documentWithoutChunks();
    void survivesShowAndGoToChunk();
    void addedFileShowsOnlyRightSide();
    void removedFileShowsOnlyLeftSide();
    void bothSidesReturnForNextDocument();
    void fontChangeWidensNumberGutter();
    void lineHeightIsCompact();
    void marginAndSyntaxSurviveRefresh();
    void addedLinesFillBackgroundWithoutGaps();
    void scrollingRightKeepsLeftInStepAcrossInsertion();
    void minimapMarksFollowEachSide();
    void minimapClickScrollsBothSides();
    void headerFollowsFontSize();
    void chunkPastTheLinesDoesNotCrash();
    void lineMarkerClickEmitsSideAndLine();
    void setDocumentClearsLineMarkers();

private:
    static DiffDocument sampleDocument();
    static DiffDocument addedDocument();
    static DiffDocument removedDocument();
    static DiffDocument addedRunDocument();
    static DiffDocument bigInsertionDocument();
};

DiffDocument tst_SideBySideDiffView::bigInsertionDocument()
{
    DiffDocument doc;
    doc.leftTitle = QStringLiteral("antes");
    doc.rightTitle = QStringLiteral("depois");
    for (int i = 0; i < 600; ++i) {
        doc.leftLines.append(QStringLiteral("linha %1").arg(i));
    }
    doc.rightLines = doc.leftLines.mid(0, 300);
    for (int i = 0; i < 150; ++i) {
        doc.rightLines.append(QStringLiteral("inserida %1").arg(i));
    }
    doc.rightLines.append(doc.leftLines.mid(300));
    doc.chunks = {Chunk{300, 0, 300, 150, ChunkKind::Added}};
    return doc;
}

DiffDocument tst_SideBySideDiffView::addedRunDocument()
{
    DiffDocument doc;
    doc.leftTitle = QStringLiteral("antes");
    doc.rightTitle = QStringLiteral("depois");
    doc.leftLines = {QStringLiteral("ctx")};
    doc.rightLines = {QStringLiteral("ctx"), QStringLiteral("novo 1"), QStringLiteral("novo 2"),
                      QStringLiteral("novo 3")};
    doc.chunks = {Chunk{1, 0, 1, 3, ChunkKind::Added}};
    return doc;
}

DiffDocument tst_SideBySideDiffView::addedDocument()
{
    DiffDocument doc;
    doc.rightTitle = QStringLiteral("novo");
    doc.rightLines = {QStringLiteral("um"), QStringLiteral("dois")};
    doc.chunks = {Chunk{0, 0, 0, 2, ChunkKind::Added}};
    return doc;
}

DiffDocument tst_SideBySideDiffView::removedDocument()
{
    DiffDocument doc;
    doc.leftTitle = QStringLiteral("antigo");
    doc.leftLines = {QStringLiteral("um"), QStringLiteral("dois")};
    doc.chunks = {Chunk{0, 2, 0, 0, ChunkKind::Removed}};
    return doc;
}

DiffDocument tst_SideBySideDiffView::sampleDocument()
{
    DiffDocument doc;
    doc.leftTitle = QStringLiteral("antes");
    doc.rightTitle = QStringLiteral("depois");
    for (int i = 0; i < 10; ++i) {
        doc.leftLines.append(QStringLiteral("linha %1").arg(i));
        doc.rightLines.append(QStringLiteral("linha %1").arg(i));
    }
    doc.rightLines[1] = QStringLiteral("linha 1 alterada");
    doc.rightLines[4] = QStringLiteral("linha 4 alterada");
    doc.rightLines[7] = QStringLiteral("linha 7 alterada");

    doc.chunks = {
        Chunk{1, 1, 1, 1, ChunkKind::Modified},
        Chunk{4, 1, 4, 1, ChunkKind::Modified},
        Chunk{7, 1, 7, 1, ChunkKind::Modified},
    };
    return doc;
}

void tst_SideBySideDiffView::emptyBeforeDocument()
{
    SideBySideDiffView view;
    QCOMPARE(view.chunkCount(), 0);
    QCOMPARE(view.currentChunk(), -1);
}

void tst_SideBySideDiffView::loadsDocumentAndSelectsFirstChunk()
{
    SideBySideDiffView view;
    QSignalSpy spy(&view, &SideBySideDiffView::currentChunkChanged);

    const DiffDocument doc = sampleDocument();
    view.setDocument(doc);

    QCOMPARE(view.chunkCount(), 3);
    QCOMPARE(view.currentChunk(), 0);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst(), (QVariantList{0, 3}));
    QCOMPARE(view.document().leftLines, doc.leftLines);
}

void tst_SideBySideDiffView::navigationStaysWithinBounds()
{
    SideBySideDiffView view;
    view.setDocument(sampleDocument());

    view.nextChunk();
    view.nextChunk();
    QCOMPARE(view.currentChunk(), 2);

    view.nextChunk();
    QCOMPARE(view.currentChunk(), 2);

    view.previousChunk();
    QCOMPARE(view.currentChunk(), 1);

    view.goToChunk(10);
    QCOMPARE(view.currentChunk(), 1);

    view.goToChunk(-1);
    QCOMPARE(view.currentChunk(), 1);
}

void tst_SideBySideDiffView::documentWithoutChunks()
{
    SideBySideDiffView view;
    QSignalSpy spy(&view, &SideBySideDiffView::currentChunkChanged);

    DiffDocument doc;
    doc.leftLines = {QStringLiteral("a")};
    doc.rightLines = {QStringLiteral("a")};
    view.setDocument(doc);

    QCOMPARE(view.chunkCount(), 0);
    QCOMPARE(view.currentChunk(), -1);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst(), (QVariantList{-1, 0}));
}

void tst_SideBySideDiffView::survivesShowAndGoToChunk()
{
    SideBySideDiffView view;
    view.resize(400, 300);
    view.setDocument(sampleDocument());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    view.goToChunk(2);
    QCOMPARE(view.currentChunk(), 2);
}

void tst_SideBySideDiffView::addedFileShowsOnlyRightSide()
{
    SideBySideDiffView view;
    view.setDocument(addedDocument());

    QVERIFY(view.findChild<QTextEdit*>(QStringLiteral("leftEditor"))->isHidden());
    QVERIFY(view.findChild<QWidget*>(QStringLiteral("leftGutter"))->isHidden());
    QVERIFY(view.findChild<QWidget*>(QStringLiteral("connectorStrip"))->isHidden());
    QVERIFY(!view.findChild<QTextEdit*>(QStringLiteral("rightEditor"))->isHidden());
    QVERIFY(!view.findChild<QWidget*>(QStringLiteral("rightGutter"))->isHidden());
}

void tst_SideBySideDiffView::removedFileShowsOnlyLeftSide()
{
    SideBySideDiffView view;
    view.setDocument(removedDocument());

    QVERIFY(!view.findChild<QTextEdit*>(QStringLiteral("leftEditor"))->isHidden());
    QVERIFY(!view.findChild<QWidget*>(QStringLiteral("leftGutter"))->isHidden());
    QVERIFY(view.findChild<QWidget*>(QStringLiteral("connectorStrip"))->isHidden());
    QVERIFY(view.findChild<QTextEdit*>(QStringLiteral("rightEditor"))->isHidden());
    QVERIFY(view.findChild<QWidget*>(QStringLiteral("rightGutter"))->isHidden());
}

void tst_SideBySideDiffView::bothSidesReturnForNextDocument()
{
    SideBySideDiffView view;
    view.setDocument(addedDocument());
    view.setDocument(sampleDocument());

    QVERIFY(!view.findChild<QTextEdit*>(QStringLiteral("leftEditor"))->isHidden());
    QVERIFY(!view.findChild<QTextEdit*>(QStringLiteral("rightEditor"))->isHidden());
    QVERIFY(!view.findChild<QWidget*>(QStringLiteral("connectorStrip"))->isHidden());
}

void tst_SideBySideDiffView::fontChangeWidensNumberGutter()
{
    SideBySideDiffView view;
    view.setDocument(sampleDocument());
    QWidget* gutter = view.findChild<QWidget*>(QStringLiteral("leftGutter"));
    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("leftEditor"));
    const int before = gutter->width();

    QFont bigger = view.font();
    bigger.setPointSize(24);
    view.setFont(bigger);

    QVERIFY(gutter->width() > before);
    QCOMPARE(editor->font().pointSize(), 24);
}

void tst_SideBySideDiffView::lineHeightIsCompact()
{
    SideBySideDiffView view;
    view.setDocument(sampleDocument());
    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("rightEditor"));
    const qreal height = editor->document()->documentLayout()
                             ->blockBoundingRect(editor->document()->firstBlock()).height();

    QVERIFY(height <= 1.2 * QFontMetrics(editor->font()).lineSpacing());
}

void tst_SideBySideDiffView::marginAndSyntaxSurviveRefresh()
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

    SideBySideDiffView view;
    view.resize(600, 400);
    view.setDocument(doc);
    view.show();

    for (const QString& name : {QStringLiteral("leftEditor"), QStringLiteral("rightEditor")}) {
        QTextEdit* editor = view.findChild<QTextEdit*>(name);
        QVERIFY(editor);
        const QTextBlock block = editor->document()->firstBlock();
        QCOMPARE(block.blockFormat().leftMargin(), 8.0);
        QCOMPARE(block.blockFormat().lineHeightType(), QTextBlockFormat::ProportionalHeight);
        QCOMPARE(block.blockFormat().lineHeight(), 115.0);
        bool keywordColored = false;
        for (const QTextLayout::FormatRange& range : block.layout()->formats()) {
            keywordColored = keywordColored || (range.start <= 0 && range.start + range.length > 0);
        }
        QVERIFY2(keywordColored, qPrintable(name));
    }
}

void tst_SideBySideDiffView::addedLinesFillBackgroundWithoutGaps()
{
    SideBySideDiffView view;
    view.resize(600, 400);
    view.setDocument(addedRunDocument());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* editor = view.findChild<QTextEdit*>(QStringLiteral("rightEditor"));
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

void tst_SideBySideDiffView::scrollingRightKeepsLeftInStepAcrossInsertion()
{
    SideBySideDiffView view;
    view.resize(400, 300);
    view.setDocument(bigInsertionDocument());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* left = view.findChild<QTextEdit*>(QStringLiteral("leftEditor"));
    QTextEdit* right = view.findChild<QTextEdit*>(QStringLiteral("rightEditor"));
    QScrollBar* rightBar = right->verticalScrollBar();
    const qreal before = right->document()->documentLayout()
                             ->blockBoundingRect(right->document()->findBlockByNumber(100)).top();

    rightBar->setValue(qRound(before));
    QCOMPARE(right->cursorForPosition(QPoint(0, 0)).blockNumber(), 100);
    QCOMPARE(left->cursorForPosition(QPoint(0, 0)).blockNumber(), 100);

    rightBar->setValue(rightBar->maximum());
    QCOMPARE(left->verticalScrollBar()->value(), left->verticalScrollBar()->maximum());
    QCOMPARE(left->cursorForPosition(QPoint(0, left->viewport()->height() - 1)).blockNumber(), 749);
    QCOMPARE(right->cursorForPosition(QPoint(0, right->viewport()->height() - 1)).blockNumber(), 749);
}

void tst_SideBySideDiffView::minimapMarksFollowEachSide()
{
    SideBySideDiffView view;
    view.resize(400, 300);
    view.setDocument(sampleDocument());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto* left = view.findChild<ChunkMinimap*>(QStringLiteral("leftMinimap"));
    auto* right = view.findChild<ChunkMinimap*>(QStringLiteral("rightMinimap"));
    QCOMPARE(left->marks().size(), qsizetype(3));
    QCOMPARE(right->marks().size(), qsizetype(3));
    QCOMPARE(left->marks().at(1).first, 4);
    QCOMPARE(right->marks().at(1).first, 4);
    QVERIFY(left->marks().at(0).current);
    QVERIFY(!left->marks().at(1).current);
    QCOMPARE(left->totalLines(), 10);
}

void tst_SideBySideDiffView::minimapClickScrollsBothSides()
{
    SideBySideDiffView view;
    view.resize(400, 300);
    view.setDocument(bigInsertionDocument());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* left = view.findChild<QTextEdit*>(QStringLiteral("leftEditor"));
    QTextEdit* right = view.findChild<QTextEdit*>(QStringLiteral("rightEditor"));
    auto* rightMinimap = view.findChild<ChunkMinimap*>(QStringLiteral("rightMinimap"));
    QCOMPARE(rightMinimap->totalLines(), 750);

    QTest::mouseClick(rightMinimap, Qt::LeftButton, Qt::NoModifier, QPoint(4, rightMinimap->height() / 2));

    const int rightTop = right->cursorForPosition(QPoint(0, 0)).blockNumber();
    const int leftTop = left->cursorForPosition(QPoint(0, 0)).blockNumber();
    QVERIFY(rightTop >= 360 && rightTop <= 380);
    QVERIFY(leftTop >= 299 && leftTop <= 301);
    QVERIFY(rightMinimap->visibleRect().top() > 0);
}

void tst_SideBySideDiffView::headerFollowsFontSize()
{
    struct FontReset {
        ~FontReset() { belka::theme::setFontSize(belka::theme::FontSize::Small); }
    } reset;

    struct Header {
        double pointSize = 0;
        int height = 0;
    };
    auto measure = [](SideBySideDiffView& view, Header& out) {
        const auto headers = view.findChildren<QWidget*>(QStringLiteral("diffHeader"));
        QVERIFY(!headers.isEmpty());
        out = Header{headers.first()->font().pointSizeF(), headers.first()->height()};
    };

    belka::theme::setFontSize(belka::theme::FontSize::Small);
    SideBySideDiffView view;
    view.setDocument(sampleDocument());
    Header small;
    measure(view, small);

    belka::theme::setFontSize(belka::theme::FontSize::Large);
    Header large;
    measure(view, large);
    QVERIFY2(large.pointSize > small.pointSize,
             qPrintable(QStringLiteral("header font %1 -> %2").arg(small.pointSize).arg(large.pointSize)));
    QCOMPARE(large.height, belka::theme::px(26));

    SideBySideDiffView opened;
    opened.setDocument(sampleDocument());
    Header openedLarge;
    measure(opened, openedLarge);
    QCOMPARE(openedLarge.pointSize, large.pointSize);
    QCOMPARE(openedLarge.height, belka::theme::px(26));
}

void tst_SideBySideDiffView::chunkPastTheLinesDoesNotCrash()
{
    SideBySideDiffView view;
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

void tst_SideBySideDiffView::lineMarkerClickEmitsSideAndLine()
{
    SideBySideDiffView view;
    view.resize(400, 300);
    view.setDocument(sampleDocument());
    view.setLineMarkers({4}, {7});
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* left = view.findChild<QTextEdit*>(QStringLiteral("leftEditor"));
    QTextEdit* right = view.findChild<QTextEdit*>(QStringLiteral("rightEditor"));
    QWidget* leftGutter = view.findChild<QWidget*>(QStringLiteral("leftGutter"));
    QWidget* rightGutter = view.findChild<QWidget*>(QStringLiteral("rightGutter"));
    QSignalSpy spy(&view, &SideBySideDiffView::lineMarkerClicked);

    auto gutterYOfLine = [](QTextEdit* editor, QWidget* gutter, int line) {
        const QTextBlock block = editor->document()->findBlockByNumber(line);
        const QRect rect = editor->cursorRect(QTextCursor(block));
        return gutter->mapFromGlobal(editor->viewport()->mapToGlobal(rect.center())).y();
    };

    QTest::mouseClick(leftGutter, Qt::LeftButton, Qt::NoModifier, QPoint(4, gutterYOfLine(left, leftGutter, 4)));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), false);
    QCOMPARE(spy.at(0).at(1).toInt(), 4);

    QTest::mouseClick(rightGutter, Qt::LeftButton, Qt::NoModifier, QPoint(4, gutterYOfLine(right, rightGutter, 7)));
    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy.at(1).at(0).toBool(), true);
    QCOMPARE(spy.at(1).at(1).toInt(), 7);

    QTest::mouseClick(leftGutter, Qt::LeftButton, Qt::NoModifier, QPoint(4, gutterYOfLine(left, leftGutter, 5)));
    QCOMPARE(spy.count(), 2);
}

void tst_SideBySideDiffView::setDocumentClearsLineMarkers()
{
    SideBySideDiffView view;
    view.resize(400, 300);
    view.setDocument(sampleDocument());
    view.setLineMarkers({4}, {4});
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QTextEdit* left = view.findChild<QTextEdit*>(QStringLiteral("leftEditor"));
    QWidget* leftGutter = view.findChild<QWidget*>(QStringLiteral("leftGutter"));
    const int y = leftGutter->mapFromGlobal(left->viewport()->mapToGlobal(
                      left->cursorRect(QTextCursor(left->document()->findBlockByNumber(4))).center())).y();
    QSignalSpy spy(&view, &SideBySideDiffView::lineMarkerClicked);

    view.setDocument(sampleDocument());
    QTest::mouseClick(leftGutter, Qt::LeftButton, Qt::NoModifier, QPoint(4, y));
    QCOMPARE(spy.count(), 0);
}

QTEST_MAIN(tst_SideBySideDiffView)
#include "tst_sidebysidediffview.moc"
