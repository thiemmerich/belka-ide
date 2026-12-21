#include "app/markdown.h"
#include "theme/theme.h"

#include <QColor>
#include <QFont>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFormat>

#include <memory>

namespace markdown = belka::app::markdown;
namespace theme = belka::theme;

class TstMarkdown : public QObject {
    Q_OBJECT

private slots:
    void boldAndListBecomeHtml();
    void taskListShowsBrackets();
    void codeBlockUsesMonoFont();
    void rawHtmlIsEscaped();
    void imageBecomesText();
    void referenceImageBecomesText();
    void httpsLinkIsAnchor();
    void javascriptLinkIsPlainText();
    void documentHeightGrowsWhenWidthShrinks();
    void styleOverridesLinkAndCodeColors();
    void invalidStyleKeepsDefaultColors();

private:
    QFont baseFont() const { return QFont(QStringLiteral("Sans Serif"), 10); }
};

void TstMarkdown::boldAndListBecomeHtml()
{
    const QString source = QStringLiteral("**negrito**\n\n- um\n- dois");
    const QString html = markdown::toHtml(source, baseFont());
    QVERIFY(html.contains(QStringLiteral("<ul")));
    QVERIFY(html.contains(QStringLiteral("<li")));

    const auto doc = markdown::toDocument(source, baseFont(), 400);
    const QTextBlock first = doc->firstBlock();
    QCOMPARE(first.text(), QStringLiteral("negrito"));
    QCOMPARE(first.begin().fragment().charFormat().fontWeight(), QFont::Bold);
}

void TstMarkdown::taskListShowsBrackets()
{
    const auto doc = markdown::toDocument(QStringLiteral("- [ ] aberto\n- [x] feito"), baseFont(), 400);

    const QString text = doc->toPlainText();
    QVERIFY(text.contains(QStringLiteral("[ ] aberto")));
    QVERIFY(text.contains(QStringLiteral("[x] feito")));
}

void TstMarkdown::codeBlockUsesMonoFont()
{
    const auto doc = markdown::toDocument(QStringLiteral("```\nint x = 1;\n```"), baseFont(), 400);

    const QString mono = theme::monoFont(10).family();
    bool found = false;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        if (!block.blockFormat().hasProperty(QTextFormat::BlockCodeFence))
            continue;
        found = true;
        QTextBlock::iterator it = block.begin();
        QVERIFY(!it.atEnd());
        const QStringList families = it.fragment().charFormat().fontFamilies().toStringList();
        QVERIFY(!families.isEmpty());
        QCOMPARE(families.constFirst(), mono);
    }
    QVERIFY(found);
}

void TstMarkdown::rawHtmlIsEscaped()
{
    const QString html = markdown::toHtml(
        QStringLiteral("<script>alert(1)</script> <b>x</b>"), baseFont());

    QVERIFY(!html.contains(QStringLiteral("<script")));
    QVERIFY(!html.contains(QStringLiteral("<b>")));
    QVERIFY(html.contains(QStringLiteral("&lt;script&gt;")));
    QVERIFY(html.contains(QStringLiteral("&lt;b&gt;")));
}

void TstMarkdown::imageBecomesText()
{
    const QString html = markdown::toHtml(
        QStringLiteral("![logo](https://example.com/logo.png)"), baseFont());

    QVERIFY(html.contains(QStringLiteral("[image: logo]")));
    QVERIFY(!html.contains(QStringLiteral("<img")));
}

void TstMarkdown::referenceImageBecomesText()
{
    const QString html = markdown::toHtml(
        QStringLiteral("x ![logo][r] y\n\n[r]: file:///etc/hostname"), baseFont());

    QVERIFY(html.contains(QStringLiteral("[image: logo]")));
    QVERIFY(!html.contains(QStringLiteral("<img")));
    QVERIFY(!html.contains(QStringLiteral("file:")));
}

void TstMarkdown::httpsLinkIsAnchor()
{
    const QString html = markdown::toHtml(
        QStringLiteral("[site](https://example.com)"), baseFont());

    QVERIFY(html.contains(QStringLiteral("<a href=\"https://example.com\"")));
}

void TstMarkdown::javascriptLinkIsPlainText()
{
    const QString html = markdown::toHtml(
        QStringLiteral("[clique](javascript:alert(1))"), baseFont());

    QVERIFY(!html.contains(QStringLiteral("<a href")));
    QVERIFY(html.contains(QStringLiteral("clique")));
}

void TstMarkdown::documentHeightGrowsWhenWidthShrinks()
{
    const QString text = QStringLiteral(
        "Um texto longo o bastante para quebrar em varias linhas quando a largura do card diminui.");

    const auto wide = markdown::toDocument(text, baseFont(), 800);
    const auto narrow = markdown::toDocument(text, baseFont(), 120);

    QCOMPARE(wide->textWidth(), 800.0);
    QVERIFY(narrow->size().height() > wide->size().height());
}

void TstMarkdown::styleOverridesLinkAndCodeColors()
{
    const QColor red(0xD9, 0x53, 0x4F);
    const QColor tint(0, 0, 0, 20);
    const markdown::Style style{red, tint};
    const auto doc = markdown::toDocument(
        QStringLiteral("[site](https://example.com)\n\n```\nint x = 1;\n```"), baseFont(), 400, style);

    bool linkFound = false;
    bool codeFound = false;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().hasProperty(QTextFormat::BlockCodeFence)) {
            QCOMPARE(block.blockFormat().background().color(), tint);
            codeFound = true;
        }
        for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
            const QTextCharFormat format = it.fragment().charFormat();
            if (format.isAnchor() && format.anchorHref() == QStringLiteral("https://example.com")) {
                QCOMPARE(format.foreground().color(), red);
                linkFound = true;
            }
        }
    }
    QVERIFY(linkFound);
    QVERIFY(codeFound);
}

void TstMarkdown::invalidStyleKeepsDefaultColors()
{
    const auto doc = markdown::toDocument(
        QStringLiteral("[site](https://example.com)"), baseFont(), 400, markdown::Style{});

    bool linkFound = false;
    for (QTextBlock::iterator it = doc->firstBlock().begin(); !it.atEnd(); ++it) {
        const QTextCharFormat format = it.fragment().charFormat();
        if (format.isAnchor()) {
            QCOMPARE(format.foreground().color(), theme::accent());
            linkFound = true;
        }
    }
    QVERIFY(linkFound);
}

QTEST_MAIN(TstMarkdown)
#include "tst_markdown.moc"
