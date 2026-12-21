#include "app/markdown.h"

#include "theme/theme.h"

#include <QCache>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFontInfo>
#include <QRegularExpression>
#include <QStringList>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QUrl>
#include <QVector>

#include <utility>

namespace belka::app::markdown {
namespace {

constexpr int kCacheLimit = 200;
constexpr qreal kHeadingScale = 1.15;
constexpr int kHeadingMaxLevel = 2;

const QColor kCodeBackground{0x2B, 0x2D, 0x30};

qreal pointSize(const QFont& font)
{
    return font.pointSizeF() > 0 ? font.pointSizeF() : QFontInfo(font).pointSizeF();
}

QString imageText(const QString& alt)
{
    return QCoreApplication::translate("belka::app::markdown", "[image: %1]").arg(alt);
}

QString replaceImages(const QString& line)
{
    static const QRegularExpression image(QStringLiteral(R"(!\[([^\]]*)\]\([^)]*\))"));
    QString result;
    qsizetype last = 0;
    auto matches = image.globalMatch(line);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result += line.mid(last, match.capturedStart() - last);
        result += imageText(match.captured(1));
        last = match.capturedEnd();
    }
    return result + line.mid(last);
}

QString imagesAsText(const QString& text)
{
    QStringList lines;
    bool inFence = false;
    for (const QString& line : text.split(QLatin1Char('\n'))) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1String("```")) || trimmed.startsWith(QLatin1String("~~~"))) {
            inFence = !inFence;
            lines << line;
        } else {
            lines << (inFence ? line : replaceImages(line));
        }
    }
    return lines.join(QLatin1Char('\n'));
}

bool isWebLink(const QString& href)
{
    const QString scheme = QUrl(href).scheme().toLower();
    return scheme == QLatin1String("http") || scheme == QLatin1String("https");
}

LinkOpener& linkOpener()
{
    static LinkOpener opener;
    return opener;
}

struct CharChange {
    int position;
    int length;
    QTextCharFormat format;
};

struct BlockChange {
    int position;
    QTextBlockFormat format;
};

void styleDocument(QTextDocument* doc, const QFont& font, const Style& style)
{
    const qreal size = pointSize(font);
    const QString monoFamily = theme::monoFont(qRound(size)).family();
    const QColor link = style.link.isValid() ? style.link : theme::accent();
    const QColor codeBackground = style.codeBackground.isValid() ? style.codeBackground : kCodeBackground;

    QVector<CharChange> charChanges;
    QVector<BlockChange> blockChanges;

    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        const QTextBlockFormat blockFormat = block.blockFormat();
        const int level = blockFormat.headingLevel();
        const bool heading = level > 0;
        const bool code = blockFormat.hasProperty(QTextFormat::BlockCodeFence);

        if (heading || code) {
            QTextBlockFormat change;
            if (heading) {
                change.setTopMargin(4);
                change.setBottomMargin(2);
            }
            if (code)
                change.setBackground(codeBackground);
            blockChanges.append({block.position(), change});
        }

        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid())
                continue;

            QTextCharFormat format = fragment.charFormat();
            if (format.isAnchor()) {
                if (isWebLink(format.anchorHref())) {
                    format.setForeground(link);
                } else {
                    format.setAnchor(false);
                    format.setAnchorHref(QString());
                    format.clearForeground();
                }
            }
            if (code || format.fontFixedPitch()) {
                format.setFontFamilies({monoFamily});
                format.setFontFixedPitch(true);
                format.setFontPointSize(size);
            }
            if (heading) {
                format.setFontWeight(QFont::Bold);
                if (level <= kHeadingMaxLevel)
                    format.setFontPointSize(size * kHeadingScale);
            }
            charChanges.append({fragment.position(), fragment.length(), format});
        }
    }

    QTextCursor cursor(doc);
    for (const BlockChange& change : std::as_const(blockChanges)) {
        cursor.setPosition(change.position);
        cursor.mergeBlockFormat(change.format);
    }
    for (const CharChange& change : std::as_const(charChanges)) {
        cursor.setPosition(change.position);
        cursor.setPosition(change.position + change.length, QTextCursor::KeepAnchor);
        cursor.setCharFormat(change.format);
    }
}

void markTaskItems(QTextDocument* doc)
{
    struct Task {
        int position;
        bool checked;
    };
    QVector<Task> tasks;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        const QTextBlockFormat::MarkerType marker = block.blockFormat().marker();
        if (marker == QTextBlockFormat::MarkerType::Checked || marker == QTextBlockFormat::MarkerType::Unchecked)
            tasks.append({block.position(), marker == QTextBlockFormat::MarkerType::Checked});
    }

    QTextCursor cursor(doc);
    for (auto it = tasks.crbegin(); it != tasks.crend(); ++it) {
        QTextBlockFormat plain;
        plain.setMarker(QTextBlockFormat::MarkerType::NoMarker);
        cursor.setPosition(it->position);
        cursor.mergeBlockFormat(plain);
        cursor.insertText(it->checked ? QStringLiteral("[x] ") : QStringLiteral("[ ] "));
    }
}

// Imagem por referência ou de outra forma que escape ao texto vira texto aqui.
void replaceImageFragments(QTextDocument* doc)
{
    struct Image {
        int position;
        int length;
        QString alt;
        QTextCharFormat format;
    };
    QVector<Image> images;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid() || !fragment.charFormat().isImageFormat())
                continue;
            QTextCharFormat plain = fragment.charFormat();
            plain.setObjectType(QTextFormat::NoObject);
            plain.clearProperty(QTextFormat::ImageName);
            images.append({fragment.position(), fragment.length(),
                           fragment.charFormat().property(QTextFormat::ImageAltText).toString(), plain});
        }
    }

    QTextCursor cursor(doc);
    for (auto it = images.crbegin(); it != images.crend(); ++it) {
        cursor.setPosition(it->position);
        cursor.setPosition(it->position + it->length, QTextCursor::KeepAnchor);
        cursor.insertText(imageText(it->alt), it->format);
    }
}

std::unique_ptr<QTextDocument> build(const QString& text, const QFont& font, const Style& style)
{
    auto doc = std::make_unique<QTextDocument>();
    doc->setDocumentMargin(0);
    doc->setDefaultFont(font);
    const QTextDocument::MarkdownFeatures features(
        QTextDocument::MarkdownNoHTML | QTextDocument::MarkdownDialectGitHub);
    doc->setMarkdown(imagesAsText(text), features);
    replaceImageFragments(doc.get());
    styleDocument(doc.get(), font, style);
    markTaskItems(doc.get());
    return doc;
}

}

QString toHtml(const QString& text, const QFont& font, const Style& style)
{
    static QCache<QString, QString> cache(kCacheLimit);

    const QString key = text + QChar(0x1F) + font.family() + QChar(0x1F)
                        + QString::number(pointSize(font)) + QChar(0x1F) + theme::accent().name() + QChar(0x1F)
                        + style.link.name(QColor::HexArgb) + QChar(0x1F) + style.codeBackground.name(QColor::HexArgb);
    if (const QString* hit = cache.object(key))
        return *hit;

    const QString html = build(text, font, style)->toHtml();
    cache.insert(key, new QString(html));
    return html;
}

std::unique_ptr<QTextDocument> toDocument(const QString& text, const QFont& font, qreal width, const Style& style)
{
    auto doc = build(text, font, style);
    doc->setTextWidth(width);
    return doc;
}

void setLinkOpener(LinkOpener opener)
{
    linkOpener() = std::move(opener);
}

bool openLink(const QUrl& url)
{
    if (!isWebLink(url.toString()))
        return false;
    if (const LinkOpener& opener = linkOpener())
        opener(url);
    else
        QDesktopServices::openUrl(url);
    return true;
}

}
