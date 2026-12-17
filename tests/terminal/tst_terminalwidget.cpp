#include "terminal/terminalwidget.h"

#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFocusEvent>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QInputMethodEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QRegion>
#include <QSignalSpy>
#include <QTest>
#include <QWheelEvent>
#include <QWidget>

using belka::terminal::TerminalWidget;

namespace {

void feedNumberedLines(TerminalWidget& widget, int count)
{
    for (int n = 1; n <= count; ++n) {
        widget.feed(QByteArray("linha ") + QByteArray::number(n) + "\r\n");
    }
}

QPoint cellCenter(const TerminalWidget& widget, int col, int row)
{
    const QSize grid = widget.gridSize();
    const int cellW = widget.width() / grid.width();
    const int cellH = widget.height() / grid.height();
    return QPoint(col * cellW + cellW / 2, row * cellH + cellH / 2);
}

QColor inkColor()
{
    return QColor(QStringLiteral("#C8CCD4"));
}

int strongInk()
{
    const int background = qGray(QColor(QStringLiteral("#1E2127")).rgba());
    return background + (qGray(inkColor().rgba()) - background) * 4 / 5;
}

void sendMouse(TerminalWidget& widget, QEvent::Type type, const QPoint& pos, Qt::MouseButtons buttons)
{
    QMouseEvent event(type, QPointF(pos), QPointF(widget.mapToGlobal(pos)), Qt::LeftButton, buttons, Qt::NoModifier);
    QApplication::sendEvent(&widget, &event);
}

QList<QUrl> clickAt(TerminalWidget& widget, int col)
{
    QSignalSpy links(&widget, &TerminalWidget::linkActivated);
    QTest::mouseClick(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, col, 0));
    QList<QUrl> urls;
    for (const auto& args : links) {
        urls << args.at(0).toUrl();
    }
    return urls;
}

QString captureScript(int bytes)
{
    return QStringLiteral("stty raw -echo; printf READY; head -c %1 | tr '\\033' '^'; printf END").arg(bytes);
}

struct Span {
    bool bold;
    QString text;
};

bool isWideCell(QChar ch)
{
    return (ch.unicode() >= 0x2E80 && ch.unicode() <= 0x9FFF);
}

QByteArray spanBytes(const QList<Span>& spans)
{
    QString out;
    for (const Span& span : spans) {
        out += span.bold ? QStringLiteral("\x1b[1m") : QStringLiteral("\x1b[0m");
        out += span.text;
    }
    return out.toUtf8();
}

QList<Span> mixedLine(int repeats)
{
    const QList<Span> segment {
        {false, QStringLiteral("ab ")},
        {true, QStringLiteral("BOLD")},
        {false, QStringLiteral(" cmd --flags and more plain text here ")},
        {false, QString::fromUtf8("❯ ⏺ 漢字 ")},
        {true, QString::fromUtf8("→✳")},
        {false, QStringLiteral(" end ")},
    };
    QList<Span> line;
    for (int i = 0; i < repeats; ++i) {
        line += segment;
    }
    return line;
}

QFont fractionalMonoFont()
{
    QFont font(QStringLiteral("JetBrains Mono"), 10);
    if (!QFontDatabase::families().contains(font.family())) {
        font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    }
    font.setPointSizeF(10.5);
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

QSize expectedCellSize()
{
    const QFontMetrics metrics(fractionalMonoFont());
    return QSize(metrics.horizontalAdvance(QLatin1Char('M')), metrics.height());
}

void sendWheel(TerminalWidget& widget, QPointF pos, int delta, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QWheelEvent wheel(pos, pos, QPoint(0, 0), QPoint(0, delta), Qt::NoButton, mods, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&widget, &wheel);
}

class RecordingTerminal : public TerminalWidget {
public:
    using TerminalWidget::inputMethodQuery;

    QList<QRect> paints;

protected:
    void paintEvent(QPaintEvent* event) override
    {
        paints.append(event->rect());
        TerminalWidget::paintEvent(event);
    }
};

}

#ifdef Q_OS_WIN
#define SKIP_ON_WINDOWS(reason) QSKIP(reason)
#else
#define SKIP_ON_WINDOWS(reason) do {} while (false)
#endif

class TstTerminalWidget : public QObject {
    Q_OBJECT

private slots:
    void defaultGridSize();
    void plainTextLandsOnScreen();
    void colorSequenceKeepsText();
    void twoColorsOnSameLineKeepText();
    void oscTitleIsEmitted();
    void startRunsProgramIntoScreen();
    void scrollbackKeepsHistory();
    void wheelScrollsHistory();
    void wheelGoesToMouseProgram();
    void wheelBecomesArrowsOnAltScreen();
    void wheelWithoutModesScrollsLocally();
    void shiftWheelScrollsLocallyWithMouse();
    void shiftHorizontalWheelScrollsLocally();
    void shiftPageUpScrollsOneScreen();
    void doubleClickSelectsWord();
    void hiddenCursorKeepsScreen();
    void focusReportsToProgramWhenModeOn();
    void focusReportsNothingWhenModeOff();
    void partialUpdateRepaintsOnlyChangedCells();
    void bulkFeedPaintsOnce();
    void biggerFontShrinksGrid();
    void ctrlCSendsEtxToProgram();
    void dragCopiesSelectionToClipboard();
    void clickKeepsClipboard();
    void dragShowsCopiedToast();
    void multiLineSelectionCountsLines();
    void copiedToastHidesAfterDelay();
    void startedWidgetFitsShownArea();
    void clickWithoutSelectionShowsNoToast();
    void doubleClickCopiesWord();
    void urlWithTrailingPunctuation();
    void urlInParentheses();
    void urlKeepsBalancedParentheses();
    void fileUrlIsDetected();
    void twoUrlsOnSameLine();
    void clickWithoutUrlEmitsNothing();
    void dragFromUrlSelectsText();
    void hoverOverUrlShowsHand();
    void glyphsStayInTheirColumns();
    void wideGlyphOverhangStaysInCell();
    void markerFollowsItsFontInkInCell();
    void horizontalLineHasNoGaps();
    void verticalLineIsContinuous();
    void roundedCornersMeetNeighbours();
    void fullBlockFillsCell();
    void inputMethodCommitReachesProgram();
    void inputMethodReportsCursorCell();
};

void TstTerminalWidget::defaultGridSize()
{
    TerminalWidget widget;
    QCOMPARE(widget.gridSize(), QSize(80, 24));
}

void TstTerminalWidget::plainTextLandsOnScreen()
{
    TerminalWidget widget;
    widget.feed("abc\r\ndef");
    QCOMPARE(widget.screenText(), QStringLiteral("abc\ndef"));
}

void TstTerminalWidget::colorSequenceKeepsText()
{
    TerminalWidget widget;
    widget.feed("\x1b[31mred\x1b[0m");
    QCOMPARE(widget.screenText(), QStringLiteral("red"));
}

void TstTerminalWidget::twoColorsOnSameLineKeepText()
{
    TerminalWidget widget;
    widget.feed("\x1b[31mred\x1b[0m and \x1b[32mgreen\x1b[0m");
    QCOMPARE(widget.screenText(), QStringLiteral("red and green"));
}

void TstTerminalWidget::oscTitleIsEmitted()
{
    TerminalWidget widget;
    QSignalSpy titles(&widget, &TerminalWidget::titleChanged);
    widget.feed("\x1b]0;Hello\x07");
    QCOMPARE(titles.count(), 1);
    QCOMPARE(titles.at(0).at(0).toString(), QStringLiteral("Hello"));
}

void TstTerminalWidget::startRunsProgramIntoScreen()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    TerminalWidget widget;
    QSignalSpy finished(&widget, &TerminalWidget::finished);
    QVERIFY(widget.start(QStringLiteral("/bin/echo"), QStringList {QStringLiteral("hi")}));
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("hi")));
    QTRY_COMPARE(finished.count(), 1);
}

void TstTerminalWidget::scrollbackKeepsHistory()
{
    TerminalWidget widget;
    feedNumberedLines(widget, 40);
    QVERIFY(widget.scrollbackLines() >= 16);
}

void TstTerminalWidget::wheelScrollsHistory()
{
    TerminalWidget widget;
    feedNumberedLines(widget, 40);
    QWheelEvent wheel(QPointF(10, 10), QPointF(10, 10), QPoint(0, 0), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&widget, &wheel);
    QCOMPARE(widget.scrollOffset(), 3);
    widget.feed("x");
    QCOMPARE(widget.scrollOffset(), 3);
    QTest::keyClick(&widget, Qt::Key_A);
    QCOMPARE(widget.scrollOffset(), 0);
}

void TstTerminalWidget::wheelGoesToMouseProgram()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    TerminalWidget widget;
    widget.feed("\x1b[?1000h\x1b[?1006h");
    QVERIFY(widget.start(QStringLiteral("/bin/sh"), QStringList {QStringLiteral("-c"), captureScript(30)}));
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("READY")));
    sendWheel(widget, QPointF(0, 0), 120);
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("^[<64;1;1M^[<64;1;1M^[<64;1;1MEND")));
    QCOMPARE(widget.scrollOffset(), 0);
}

void TstTerminalWidget::wheelBecomesArrowsOnAltScreen()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    TerminalWidget widget;
    widget.feed("\x1b[?1049h");
    QVERIFY(widget.start(QStringLiteral("/bin/sh"), QStringList {QStringLiteral("-c"), captureScript(9)}));
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("READY")));
    sendWheel(widget, QPointF(0, 0), 120);
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("^[A^[A^[AEND")));
}

void TstTerminalWidget::focusReportsToProgramWhenModeOn()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    TerminalWidget widget;
    widget.feed("\x1b[?1004h");
    QVERIFY(widget.start(QStringLiteral("/bin/sh"), QStringList {QStringLiteral("-c"), captureScript(6)}));
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("READY")));
    QFocusEvent in(QEvent::FocusIn);
    QApplication::sendEvent(&widget, &in);
    QFocusEvent out(QEvent::FocusOut);
    QApplication::sendEvent(&widget, &out);
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("^[I^[OEND")));
}

void TstTerminalWidget::focusReportsNothingWhenModeOff()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    TerminalWidget widget;
    QVERIFY(widget.start(QStringLiteral("/bin/sh"), QStringList {QStringLiteral("-c"), captureScript(1)}));
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("READY")));
    QFocusEvent in(QEvent::FocusIn);
    QApplication::sendEvent(&widget, &in);
    QFocusEvent out(QEvent::FocusOut);
    QApplication::sendEvent(&widget, &out);
    QTest::keyClick(&widget, Qt::Key_X);
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("xEND")));
}

void TstTerminalWidget::wheelWithoutModesScrollsLocally()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    TerminalWidget widget;
    feedNumberedLines(widget, 40);
    QVERIFY(widget.start(QStringLiteral("/bin/sh"), QStringList {QStringLiteral("-c"), captureScript(1)}));
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("READY")));
    sendWheel(widget, QPointF(0, 0), 120);
    QCOMPARE(widget.scrollOffset(), 3);
    QTest::keyClick(&widget, Qt::Key_X);
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("xEND")));
}

void TstTerminalWidget::shiftWheelScrollsLocallyWithMouse()
{
    TerminalWidget widget;
    widget.feed("\x1b[?1000h\x1b[?1006h");
    feedNumberedLines(widget, 40);
    sendWheel(widget, QPointF(0, 0), 120, Qt::ShiftModifier);
    QCOMPARE(widget.scrollOffset(), 3);
}

void TstTerminalWidget::shiftHorizontalWheelScrollsLocally()
{
    TerminalWidget widget;
    widget.feed("\x1b[?1000h\x1b[?1006h");
    feedNumberedLines(widget, 40);
    QWheelEvent wheel(QPointF(0, 0), QPointF(0, 0), QPoint(0, 0), QPoint(120, 0), Qt::NoButton,
                      Qt::ShiftModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&widget, &wheel);
    QCOMPARE(widget.scrollOffset(), 3);
}

void TstTerminalWidget::shiftPageUpScrollsOneScreen()
{
    TerminalWidget widget;
    feedNumberedLines(widget, 60);
    QTest::keyClick(&widget, Qt::Key_PageUp, Qt::ShiftModifier);
    QCOMPARE(widget.scrollOffset(), widget.gridSize().height());
    QTest::keyClick(&widget, Qt::Key_PageDown, Qt::ShiftModifier);
    QCOMPARE(widget.scrollOffset(), 0);
    QTest::keyClick(&widget, Qt::Key_PageUp, Qt::ShiftModifier);
    QTest::keyClick(&widget, Qt::Key_A);
    QCOMPARE(widget.scrollOffset(), 0);
}

void TstTerminalWidget::doubleClickSelectsWord()
{
    TerminalWidget widget;
    widget.resize(800, 480);
    widget.show();
    widget.feed("hello world");
    const QSize grid = widget.gridSize();
    const int cellW = widget.width() / grid.width();
    const int cellH = widget.height() / grid.height();
    QTest::mouseDClick(&widget, Qt::LeftButton, Qt::NoModifier, QPoint(cellW + 1, cellH / 2));
    QCOMPARE(widget.selectedText(), QStringLiteral("hello"));
}

void TstTerminalWidget::hiddenCursorKeepsScreen()
{
    TerminalWidget widget;
    widget.feed("abc");
    const QString before = widget.screenText();
    widget.feed("\x1b[?25l");
    QCOMPARE(widget.screenText(), before);
}

void TstTerminalWidget::partialUpdateRepaintsOnlyChangedCells()
{
    RecordingTerminal widget;
    widget.resize(800, 480);
    widget.show();
    widget.feed("abc\r\n");
    QTRY_VERIFY(!widget.paints.isEmpty());
    widget.paints.clear();

    widget.feed("x");
    QTRY_VERIFY(!widget.paints.isEmpty());
    QRect area;
    for (const QRect& rect : widget.paints) {
        area |= rect;
    }
    QVERIFY(area.width() < widget.width() / 4);
    QVERIFY(area.height() < widget.height() / 4);
    QVERIFY(area.top() > 0);
    QCOMPARE(area.left(), 0);
}

void TstTerminalWidget::bulkFeedPaintsOnce()
{
    RecordingTerminal widget;
    widget.resize(800, 480);
    widget.show();
    widget.feed("warm up\r\n");
    QTRY_VERIFY(!widget.paints.isEmpty());
    QTest::qWait(50);
    widget.paints.clear();

    QByteArray bulk;
    for (int line = 0; line < 2000; ++line) {
        bulk += "line " + QByteArray::number(line) + "\r\n";
    }
    widget.feed(bulk);
    QTest::qWait(50);
    QCOMPARE(widget.paints.size(), qsizetype {1});
    QVERIFY(widget.screenText().contains(QStringLiteral("line 1999")));
}

void TstTerminalWidget::biggerFontShrinksGrid()
{
    TerminalWidget widget;
    widget.resize(600, 300);
    widget.show();
    widget.feed("abc");
    const int before = widget.gridSize().width();

    widget.setFont(QFont(QStringLiteral("monospace"), 20));

    QVERIFY(widget.gridSize().width() < before);
    QCOMPARE(widget.screenText(), QStringLiteral("abc"));
}

void TstTerminalWidget::ctrlCSendsEtxToProgram()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
#ifdef Q_OS_MACOS
    QSKIP("Ctrl do terminal e Qt::MetaModifier no macOS; o teste usa Qt::ControlModifier");
#endif
    TerminalWidget widget;
    QVERIFY(widget.start(QStringLiteral("/bin/sh"),
                         QStringList {QStringLiteral("-c"),
                                      QStringLiteral("stty raw -echo; printf READY; dd bs=1 count=1 2>/dev/null | od -An -tx1")}));
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("READY")));
    QTest::keyClick(&widget, Qt::Key_C, Qt::ControlModifier);
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral(" 03")));
}

void TstTerminalWidget::dragCopiesSelectionToClipboard()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("hello world");
    QGuiApplication::clipboard()->setText(QStringLiteral("antes"));
    QTest::mousePress(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 0, 0));
    sendMouse(widget, QEvent::MouseMove, cellCenter(widget, 4, 0), Qt::LeftButton);
    QTest::mouseRelease(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 4, 0));
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("hello"));
}

void TstTerminalWidget::clickKeepsClipboard()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("hello world");
    QGuiApplication::clipboard()->setText(QStringLiteral("antes"));
    QTest::mouseClick(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 3, 0));
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("antes"));
}

void TstTerminalWidget::doubleClickCopiesWord()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("hello world");
    QGuiApplication::clipboard()->setText(QStringLiteral("antes"));
    QTest::mouseDClick(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 1, 0));
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("hello"));
}

void TstTerminalWidget::urlWithTrailingPunctuation()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("veja https://example.com/a. fim");
    QCOMPARE(clickAt(widget, 15), QList<QUrl> {QUrl(QStringLiteral("https://example.com/a"))});
}

void TstTerminalWidget::urlInParentheses()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("(https://example.com/b)");
    QCOMPARE(clickAt(widget, 5), QList<QUrl> {QUrl(QStringLiteral("https://example.com/b"))});
}

void TstTerminalWidget::urlKeepsBalancedParentheses()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("https://pt.wikipedia.org/wiki/Foo_(bar) ok");
    QCOMPARE(clickAt(widget, 3), QList<QUrl> {QUrl(QStringLiteral("https://pt.wikipedia.org/wiki/Foo_(bar)"))});
}

void TstTerminalWidget::fileUrlIsDetected()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("abre file:///tmp/arq.txt agora");
    QCOMPARE(clickAt(widget, 9), QList<QUrl> {QUrl(QStringLiteral("file:///tmp/arq.txt"))});
}

void TstTerminalWidget::twoUrlsOnSameLine()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("https://a.com/x e https://b.com/y");
    QCOMPARE(clickAt(widget, 2), QList<QUrl> {QUrl(QStringLiteral("https://a.com/x"))});
    QCOMPARE(clickAt(widget, 20), QList<QUrl> {QUrl(QStringLiteral("https://b.com/y"))});
}

void TstTerminalWidget::clickWithoutUrlEmitsNothing()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("texto comum sem link");
    QVERIFY(clickAt(widget, 3).isEmpty());
}

void TstTerminalWidget::dragFromUrlSelectsText()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("https://a.com/x");
    QSignalSpy links(&widget, &TerminalWidget::linkActivated);
    QTest::mousePress(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 0, 0));
    sendMouse(widget, QEvent::MouseMove, cellCenter(widget, 4, 0), Qt::LeftButton);
    QTest::mouseRelease(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 4, 0));
    QCOMPARE(links.count(), 0);
    QCOMPARE(widget.selectedText(), QStringLiteral("https"));
}

void TstTerminalWidget::hoverOverUrlShowsHand()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("veja https://example.com/a fim");
    sendMouse(widget, QEvent::MouseMove, cellCenter(widget, 10, 0), Qt::NoButton);
    QCOMPARE(widget.cursor().shape(), Qt::PointingHandCursor);
    sendMouse(widget, QEvent::MouseMove, cellCenter(widget, 1, 0), Qt::NoButton);
    QCOMPARE(widget.cursor().shape(), Qt::ArrowCursor);
}

void TstTerminalWidget::glyphsStayInTheirColumns()
{
    const QSize cell = expectedCellSize();
    const int ascent = QFontMetrics(fractionalMonoFont()).ascent();
    const QColor background(QStringLiteral("#1E2127"));
    const QList<Span> line = mixedLine(2);

    TerminalWidget widget;
    widget.setFont(fractionalMonoFont());
    widget.resize(cell.width() * 140, 200);
    widget.show();
    widget.feed(QByteArray("\x1b[?25l") + spanBytes(line));
    QVERIFY(widget.screenText().contains(QStringLiteral("BOLD")));
    const QImage actual = widget.grab().toImage().convertToFormat(QImage::Format_RGB32);

    QImage expected(actual.size(), QImage::Format_RGB32);
    expected.fill(background);
    QPainter painter(&expected);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setPen(QColor(QStringLiteral("#C8CCD4")));
    QList<std::pair<int, int>> glyphs;
    int col = 0;
    for (const Span& span : line) {
        QFont font = fractionalMonoFont();
        font.setBold(span.bold);
        font.setItalic(false);
        painter.setFont(font);
        for (const QChar ch : span.text) {
            const int columns = isWideCell(ch) ? 2 : 1;
            const qreal width = columns * cell.width();
            const QRectF ink = QFontMetricsF(font).tightBoundingRect(QString(ch));
            painter.save();
            painter.setClipRect(QRect(col * cell.width(), 0, width, cell.height()));
            if (ink.width() > width) {
                painter.translate(col * cell.width() + width / 2.0, ascent);
                painter.scale(width / ink.width(), 1);
                painter.drawText(QPointF(-ink.center().x(), 0), QString(ch));
            } else {
                painter.drawText(QPoint(col * cell.width(), ascent), QString(ch));
            }
            painter.restore();
            if (!ch.isSpace()) {
                glyphs.emplace_back(col, columns);
            }
            col += columns;
        }
    }
    painter.end();

    const auto firstInk = [&](const QImage& image, int from, int to) {
        const int threshold = qGray(background.rgb()) + 40;
        for (int x = from; x < to; ++x) {
            for (int y = 0; y < cell.height(); ++y) {
                if (qGray(image.pixel(x, y)) > threshold) {
                    return x;
                }
            }
        }
        return -1;
    };
    int misplaced = 0;
    for (const auto& [glyphCol, columns] : glyphs) {
        const int from = glyphCol * cell.width();
        const int to = from + columns * cell.width();
        const int actualX = firstInk(actual, from, to);
        const int expectedX = firstInk(expected, from, to);
        misplaced += actualX < 0 || expectedX < 0 || std::abs(actualX - expectedX) > 1;
    }
    QVERIFY(!glyphs.empty());
    QCOMPARE(misplaced, 0);
}

void TstTerminalWidget::wideGlyphOverhangStaysInCell()
{
    const QSize cell = expectedCellSize();
    const QRgb background = QColor(QStringLiteral("#1E2127")).rgba();

    RecordingTerminal widget;
    widget.setFont(fractionalMonoFont());
    widget.resize(800, 480);
    widget.show();
    widget.feed(QByteArray("\x1b[?25l") + QString(QChar(0x23FA)).toUtf8());
    QTRY_VERIFY(!widget.paints.isEmpty());

    QImage screen(widget.size(), QImage::Format_ARGB32_Premultiplied);
    widget.render(&screen, QPoint(), QRegion(widget.rect()));
    int residue = 0;
    for (int y = 0; y < cell.height(); ++y) {
        for (int x = cell.width(); x < 2 * cell.width(); ++x) {
            residue += screen.pixel(x, y) != background;
        }
    }
    QCOMPARE(residue, 0);

    widget.paints.clear();
    widget.feed(QByteArray("\r "));
    QTRY_VERIFY(!widget.paints.isEmpty());
    QRect damaged;
    for (const QRect& rect : widget.paints) {
        damaged |= rect;
    }
    QVERIFY(damaged.contains(QRect(0, 0, cell.width(), cell.height())));
    QVERIFY(QRect(-1, -1, 2 * cell.width() + 2, cell.height() + 2).contains(damaged));
}

void TstTerminalWidget::markerFollowsItsFontInkInCell()
{
    SKIP_ON_WINDOWS("font ink metrics differ on Windows; to verify");
    const QSize cell = expectedCellSize();
    const int threshold = qGray(QColor(QStringLiteral("#1E2127")).rgba()) + 40;

    RecordingTerminal widget;
    widget.setFont(fractionalMonoFont());
    widget.resize(800, 480);
    widget.show();
    widget.feed(QByteArray("\x1b[?25l") + QString(QChar(0x23FA)).toUtf8());
    QTRY_VERIFY(!widget.paints.isEmpty());
    const QImage image = widget.grab().toImage().convertToFormat(QImage::Format_RGB32);

    int left = image.width();
    int right = -1;
    int outside = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qGray(image.pixel(x, y)) <= threshold) {
                continue;
            }
            if (x >= cell.width() || y >= cell.height()) {
                ++outside;
            } else {
                left = std::min(left, x);
                right = std::max(right, x);
            }
        }
    }
    QCOMPARE(outside, 0);
    QVERIFY(right >= 0);
    const QRectF ink = QFontMetricsF(fractionalMonoFont()).tightBoundingRect(QString(QChar(0x23FA)));
    const bool fitted = ink.width() > cell.width();
    const double expectedLeft = fitted ? 0.0 : ink.left();
    const double expectedRight = fitted ? cell.width() - 1.0 : ink.right();
    QVERIFY(std::abs(left - expectedLeft) <= 1.5);
    QVERIFY(std::abs(right - expectedRight) <= 1.5);
}

void TstTerminalWidget::horizontalLineHasNoGaps()
{
    const QSize cell = expectedCellSize();
    const int threshold = strongInk();
    const int count = 40;

    RecordingTerminal widget;
    widget.setFont(fractionalMonoFont());
    widget.resize(800, 480);
    widget.show();
    QString line;
    for (int i = 0; i < count; ++i) {
        line += QChar(0x2500);
    }
    widget.feed(QByteArray("\x1b[?25l") + line.toUtf8());
    QTRY_VERIFY(!widget.paints.isEmpty());
    const QImage image = widget.grab().toImage().convertToFormat(QImage::Format_RGB32);

    const int y = cell.height() / 2;
    for (int x = 0; x < count * cell.width(); ++x) {
        QVERIFY2(qGray(image.pixel(x, y)) > threshold, qPrintable(QStringLiteral("gap at column %1").arg(x)));
    }
}

void TstTerminalWidget::verticalLineIsContinuous()
{
    const QSize cell = expectedCellSize();
    const int threshold = strongInk();
    const int rows = 5;

    RecordingTerminal widget;
    widget.setFont(fractionalMonoFont());
    widget.resize(800, 480);
    widget.show();
    widget.feed(QByteArray("\x1b[?25l"));
    for (int i = 0; i < rows; ++i) {
        widget.feed(QString(QChar(0x2502)).toUtf8() + QByteArray("\r\n"));
    }
    QTRY_VERIFY(!widget.paints.isEmpty());
    const QImage image = widget.grab().toImage().convertToFormat(QImage::Format_RGB32);

    const int x = cell.width() / 2;
    for (int y = 0; y < rows * cell.height(); ++y) {
        QVERIFY2(qGray(image.pixel(x, y)) > threshold, qPrintable(QStringLiteral("gap at row %1").arg(y)));
    }
}

void TstTerminalWidget::roundedCornersMeetNeighbours()
{
    const QSize cell = expectedCellSize();
    const int threshold = strongInk();

    RecordingTerminal widget;
    widget.setFont(fractionalMonoFont());
    widget.resize(800, 480);
    widget.show();
    widget.feed(QByteArray("\x1b[?25l") + QString::fromUtf8("╭─╮\r\n╰─╯").toUtf8());
    QTRY_VERIFY(!widget.paints.isEmpty());
    const QImage image = widget.grab().toImage().convertToFormat(QImage::Format_RGB32);

    const auto ink = [&image, threshold](int x, int y) { return qGray(image.pixel(x, y)) > threshold; };
    const int left = cell.width() / 2;
    const int right = 2 * cell.width() + cell.width() / 2;
    QVERIFY(ink(left, cell.height() - 1));
    QVERIFY(ink(left, cell.height()));
    QVERIFY(ink(right, cell.height() - 1));
    QVERIFY(ink(right, cell.height()));
    for (int x = cell.width(); x < 2 * cell.width(); ++x) {
        QVERIFY2(ink(x, cell.height() / 2), qPrintable(QStringLiteral("gap at column %1").arg(x)));
    }
}

void TstTerminalWidget::fullBlockFillsCell()
{
    const QSize cell = expectedCellSize();
    const int threshold = strongInk();

    RecordingTerminal widget;
    widget.setFont(fractionalMonoFont());
    widget.resize(800, 480);
    widget.show();
    widget.feed(QByteArray("\x1b[?25l") + QString(QChar(0x2588)).toUtf8());
    QTRY_VERIFY(!widget.paints.isEmpty());
    const QImage image = widget.grab().toImage().convertToFormat(QImage::Format_RGB32);

    for (int y = 0; y < cell.height(); ++y) {
        for (int x = 0; x < cell.width(); ++x) {
            QVERIFY2(qGray(image.pixel(x, y)) > threshold, qPrintable(QStringLiteral("hole at %1,%2").arg(x).arg(y)));
        }
    }
}

void TstTerminalWidget::inputMethodCommitReachesProgram()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    TerminalWidget widget;
    QVERIFY(widget.start(QStringLiteral("/bin/sh"), QStringList {QStringLiteral("-c"), captureScript(10)}));
    QTRY_VERIFY(widget.screenText().contains(QStringLiteral("READY")));

    QInputMethodEvent event;
    event.setCommitString(QString::fromUtf8("não está"));
    QApplication::sendEvent(&widget, &event);
    QTRY_VERIFY(widget.screenText().contains(QString::fromUtf8("não estáEND")));
}

void TstTerminalWidget::inputMethodReportsCursorCell()
{
    RecordingTerminal widget;
    widget.setFont(fractionalMonoFont());
    widget.resize(800, 480);
    widget.show();
    widget.feed("abc");
    QVERIFY(widget.inputMethodQuery(Qt::ImEnabled).toBool());
    const QRect cursor = widget.inputMethodQuery(Qt::ImCursorRectangle).toRect();
    QVERIFY(cursor.width() > 0);
    QCOMPARE(cursor.left(), 3 * cursor.width());
    QCOMPARE(cursor.top(), 0);
    QCOMPARE(cursor.height(), expectedCellSize().height());
}

void TstTerminalWidget::dragShowsCopiedToast()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("hello world");
    QSignalSpy copies(&widget, &TerminalWidget::copied);
    QTest::mousePress(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 0, 0));
    sendMouse(widget, QEvent::MouseMove, cellCenter(widget, 4, 0), Qt::LeftButton);
    QTest::mouseRelease(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 4, 0));

    const QLabel* toast = widget.findChild<QLabel*>();
    QVERIFY(toast);
    QVERIFY(toast->isVisible());
    QCOMPARE(toast->text(), QStringLiteral("Texto copiado no clipboard"));
    QCOMPARE(copies.count(), 1);
    QCOMPARE(copies.first().at(0).toInt(), 5);
    QCOMPARE(copies.first().at(1).toInt(), 1);
}

void TstTerminalWidget::multiLineSelectionCountsLines()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    feedNumberedLines(widget, 3);
    QSignalSpy copies(&widget, &TerminalWidget::copied);
    QTest::mousePress(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 0, 0));
    sendMouse(widget, QEvent::MouseMove, cellCenter(widget, 4, 2), Qt::LeftButton);
    QTest::mouseRelease(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 4, 2));

    const QLabel* toast = widget.findChild<QLabel*>();
    QVERIFY(toast);
    QVERIFY(toast->isVisible());
    QCOMPARE(toast->text(), QStringLiteral("Texto copiado no clipboard (3 linhas)"));
    QCOMPARE(copies.count(), 1);
    QCOMPARE(copies.first().at(1).toInt(), 3);
}

void TstTerminalWidget::startedWidgetFitsShownArea()
{
    SKIP_ON_WINDOWS("uses /bin/sh and POSIX scripts; Windows port pending");
    QWidget host;
    host.resize(800, 480);
    auto* widget = new TerminalWidget(&host);
    widget->setGeometry(0, 0, 800, 480);
    QVERIFY(widget->start(QStringLiteral("/bin/sh"), QStringList {QStringLiteral("-c"), QStringLiteral("exec sleep 5")},
                          QString()));
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    QTRY_VERIFY_WITH_TIMEOUT(widget->gridSize().width() > 0, 3000);
    const QSize small = widget->gridSize();

    widget->resize(1600, 960);
    QTRY_VERIFY_WITH_TIMEOUT(widget->gridSize().width() > small.width(), 3000);
    const QSize large = widget->gridSize();
    QVERIFY(large.width() == 2 * small.width() || large.width() == 2 * small.width() + 1);
    QVERIFY(large.height() == 2 * small.height() || large.height() == 2 * small.height() + 1);
    widget->terminate();
}

void TstTerminalWidget::copiedToastHidesAfterDelay()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("hello world");
    QTest::mousePress(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 0, 0));
    sendMouse(widget, QEvent::MouseMove, cellCenter(widget, 4, 0), Qt::LeftButton);
    QTest::mouseRelease(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 4, 0));

    const QLabel* toast = widget.findChild<QLabel*>();
    QVERIFY(toast);
    QVERIFY(toast->isVisible());
    QTest::qWait(1000);
    QVERIFY(toast->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!toast->isVisible(), 5000);
}

void TstTerminalWidget::clickWithoutSelectionShowsNoToast()
{
    TerminalWidget widget;
    widget.resize(1200, 480);
    widget.show();
    widget.feed("hello world");
    QSignalSpy copies(&widget, &TerminalWidget::copied);
    QTest::mouseClick(&widget, Qt::LeftButton, Qt::NoModifier, cellCenter(widget, 3, 0));

    const QLabel* toast = widget.findChild<QLabel*>();
    QVERIFY(toast);
    QVERIFY(!toast->isVisible());
    QCOMPARE(copies.count(), 0);
}

QTEST_MAIN(TstTerminalWidget)
#include "tst_terminalwidget.moc"

