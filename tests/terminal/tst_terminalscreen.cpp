#include "terminal/terminalscreen.h"

#include <QTest>

using belka::terminal::TerminalScreen;

namespace {

QByteArray utf8(const char* text)
{
    return QByteArray(text);
}

}

class TstTerminalScreen : public QObject {
    Q_OBJECT

private slots:
    void plainTextAndCursor();
    void scrollbackKeepsOldestLines();
    void redrawRoundTripMatchesOriginal();
    void altScreenIsReproduced();
    void deviceStatusReportGoesToPty();
    void titleFromOsc();
    void privateModeSplitAcrossFeeds();
    void focusReportingIsReproduced();
};

void TstTerminalScreen::plainTextAndCursor()
{
    TerminalScreen screen(QSize(10, 3));
    screen.feed(QByteArray("hello\r\nworld"));

    const QStringList lines = screen.lines();
    QCOMPARE(lines.at(0), QStringLiteral("hello"));
    QCOMPARE(lines.at(1), QStringLiteral("world"));
    QCOMPARE(screen.cursor(), QPoint(5, 1));
}

void TstTerminalScreen::scrollbackKeepsOldestLines()
{
    TerminalScreen screen(QSize(10, 3));
    screen.feed(QByteArray("1\r\n2\r\n3\r\n4\r\n5\r\n6"));

    QCOMPARE(screen.scrollbackLines(10), QStringList({"1", "2", "3"}));
    QCOMPARE(screen.lines(), QStringList({"4", "5", "6"}));
}

void TstTerminalScreen::redrawRoundTripMatchesOriginal()
{
    TerminalScreen original(QSize(20, 6), 100);
    QByteArray script;
    script += "\x1b[31mvermelho\x1b[0m \x1b[38;5;208mlaranja\x1b[0m \x1b[38;2;10;200;30mrgb\x1b[0m\r\n";
    script += "\x1b[1mnegrito\x1b[0m \x1b[4msub\x1b[0m \x1b[7minverso\x1b[0m\r\n";
    script += utf8("acentuação ção\r\n");
    script += utf8("界界 x\r\n");
    script += "\x1b[44;33mfundo\x1b[0m\r\n";
    for (int n = 1; n <= 12; ++n) {
        script += QByteArray("linha ") + QByteArray::number(n) + "\r\n";
    }
    script += "\x1b[3;5H\x1b[1;32mfim";
    original.feed(script);

    TerminalScreen copy(QSize(20, 6), 100);
    copy.feed(original.redraw());

    QCOMPARE(copy.lines(), original.lines());
    QCOMPARE(copy.cursor(), original.cursor());
    QCOMPARE(copy.scrollbackLines(100), original.scrollbackLines(100));
    QCOMPARE(copy.redraw(), original.redraw());

    const QByteArray bytes = original.redraw();
    QVERIFY(bytes.contains("38;5;208"));
    QVERIFY(bytes.contains("38;2;10;200;30"));
    QVERIFY(bytes.contains("48;5;4"));
    QVERIFY(bytes.contains("\x1b[0;1m"));
    QVERIFY(bytes.contains(utf8("界")));
    QVERIFY(bytes.contains(utf8("acentuação")));
    QVERIFY(!bytes.endsWith("\r\n"));
}

void TstTerminalScreen::altScreenIsReproduced()
{
    TerminalScreen original(QSize(12, 4));
    original.feed(QByteArray("main\r\n") + "\x1b[?1049h" + "alt");

    QVERIFY(original.altScreen());
    QVERIFY(original.redraw().startsWith("\x1b[?1049h"));
    QCOMPARE(original.lines().at(1), QStringLiteral("alt"));

    TerminalScreen copy(QSize(12, 4));
    copy.feed(original.redraw());
    QVERIFY(copy.altScreen());
    QCOMPARE(copy.lines(), original.lines());
    QCOMPARE(copy.cursor(), original.cursor());
}

void TstTerminalScreen::deviceStatusReportGoesToPty()
{
    TerminalScreen screen(QSize(20, 5));
    screen.feed("\x1b[5;10H\x1b[6n");

    QCOMPARE(screen.takeOutputToPty(), QByteArray("\x1b[5;10R"));
    QCOMPARE(screen.takeOutputToPty(), QByteArray());
}

void TstTerminalScreen::titleFromOsc()
{
    TerminalScreen screen(QSize(20, 5));
    screen.feed(utf8("\x1b]0;meu título\a"));

    QCOMPARE(screen.title(), QString::fromUtf8("meu título"));
}

void TstTerminalScreen::privateModeSplitAcrossFeeds()
{
    TerminalScreen screen(QSize(20, 5));
    screen.feed("\x1b[?");
    screen.feed("1");
    screen.feed("h");
    QVERIFY(screen.redraw().contains("\x1b[?1h"));

    screen.feed("\x1b[?1l");
    QVERIFY(!screen.redraw().contains("\x1b[?1h"));
}

void TstTerminalScreen::focusReportingIsReproduced()
{
    TerminalScreen screen(QSize(20, 5));
    screen.feed("\x1b[?1004;2004h");
    QVERIFY(screen.redraw().contains("\x1b[?1004h"));

    screen.feed("\x1b[?1004l");
    QVERIFY(!screen.redraw().contains("\x1b[?1004h"));
}

QTEST_GUILESS_MAIN(TstTerminalScreen)
#include "tst_terminalscreen.moc"
