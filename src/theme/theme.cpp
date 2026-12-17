#include "theme/theme.h"

#include <QFontDatabase>
#include <QResource>
#include <QSettings>

#include <algorithm>

static void initBelkaFontResources()
{
    Q_INIT_RESOURCE(belka_fonts);
}

namespace belka::theme {

namespace {

constexpr qreal kMediumScale = 1.15;
constexpr qreal kLargeScale = 1.3;

FontSize loadFontSize()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    const int stored = settings.value(QStringLiteral("appearance/fontSize"), 0).toInt();
    return static_cast<FontSize>(std::clamp(stored, 0, 2));
}

FontSize& currentFontSize()
{
    static FontSize size = loadFontSize();
    return size;
}

Accent loadAccent()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    const int stored = settings.value(QStringLiteral("appearance/accent"), 0).toInt();
    return static_cast<Accent>(std::clamp(stored, 0, 3));
}

Accent& currentAccent()
{
    static Accent choice = loadAccent();
    return choice;
}

struct AccentColors {
    QColor base;
    QColor hover;
    QColor text;
};

AccentColors colorsFor(Accent choice)
{
    switch (choice) {
    case Accent::Yellow: return {QColor(0xF2, 0xC1, 0x4E), QColor(0xF5, 0xCE, 0x6E), QColor(0x1E, 0x1F, 0x22)};
    case Accent::Blue: return {QColor(0x35, 0x74, 0xF0), QColor(0x4A, 0x84, 0xF2), QColor(0xFF, 0xFF, 0xFF)};
    case Accent::Orange: return {QColor(0xE8, 0x74, 0x3B), QColor(0xEC, 0x87, 0x56), QColor(0xFF, 0xFF, 0xFF)};
    case Accent::Red: return {QColor(0xD9, 0x53, 0x4F), QColor(0xDF, 0x6B, 0x67), QColor(0xFF, 0xFF, 0xFF)};
    }
    return colorsFor(Accent::Yellow);
}

}

void loadBundledFonts()
{
    initBelkaFontResources();
    const char* const files[] {
        "JetBrainsMono-Regular.ttf", "JetBrainsMono-Bold.ttf", "JetBrainsMono-Italic.ttf",
        "JetBrainsMono-BoldItalic.ttf", "Inter-Regular.ttf", "Inter-Medium.ttf",
        "Inter-SemiBold.ttf", "Inter-Bold.ttf",
    };
    for (const char* file : files)
        QFontDatabase::addApplicationFont(QStringLiteral(":/belka/fonts/") + QLatin1String(file));
}

QFont monoFont(int pointSize)
{
    QFont font(QStringLiteral("JetBrains Mono"), qRound(pointSize * fontScale()));
    if (!QFontDatabase::families().contains(font.family()))
        font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSize(qRound(pointSize * fontScale()));
    font.setStyleHint(QFont::Monospace);
    return font;
}

QFont uiFont(int pointSize)
{
    QFont font(QStringLiteral("Inter"), qRound(pointSize * fontScale()));
    if (!QFontDatabase::families().contains(font.family()))
        font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    font.setPointSize(qRound(pointSize * fontScale()));
    return font;
}

FontSize fontSize()
{
    return currentFontSize();
}

void setFontSize(FontSize size)
{
    if (currentFontSize() == size)
        return;
    currentFontSize() = size;
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.setValue(QStringLiteral("appearance/fontSize"), static_cast<int>(size));
    emit ThemeNotifier::instance()->fontSizeChanged();
}

Accent accentChoice()
{
    return currentAccent();
}

void setAccent(Accent choice)
{
    if (currentAccent() == choice)
        return;
    currentAccent() = choice;
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.setValue(QStringLiteral("appearance/accent"), static_cast<int>(choice));
    emit ThemeNotifier::instance()->accentChanged();
}

QColor accentColor(Accent choice)
{
    return colorsFor(choice).base;
}

QColor accent()
{
    return accentColor(currentAccent());
}

QColor accentHover()
{
    return colorsFor(currentAccent()).hover;
}

QColor accentText()
{
    return colorsFor(currentAccent()).text;
}

QColor accentSoft()
{
    QColor soft = accent();
    soft.setAlpha(46);
    return soft;
}

QString comboStyleSheet()
{
    return QStringLiteral(R"(
        QComboBox { background: #1E1F22; color: #C8CCD4; border: 1px solid #393B40; border-radius: 4px;
                    padding: 4px 8px; selection-background-color: %1; selection-color: %2; }
        QComboBox::drop-down { border: none; width: 18px; }
        QComboBox::down-arrow { width: 0px; height: 0px; border-left: 4px solid transparent;
                                border-right: 4px solid transparent; border-top: 5px solid #7F8691; }
        QComboBox QAbstractItemView { background: #1E1F22; color: #C8CCD4; border: 1px solid #393B40;
                                      outline: none; selection-background-color: %1; selection-color: %2; }
    )")
        .arg(accent().name(), accentText().name());
}

QString css(const QColor& color)
{
    if (color.alpha() == 255)
        return color.name();
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(QString::number(color.alphaF(), 'f', 2));
}

qreal fontScale()
{
    switch (currentFontSize()) {
    case FontSize::Small: return 1.0;
    case FontSize::Medium: return kMediumScale;
    case FontSize::Large: return kLargeScale;
    }
    return 1.0;
}

int px(int basePixels)
{
    return qRound(basePixels * fontScale());
}

ThemeNotifier* ThemeNotifier::instance()
{
    static ThemeNotifier notifier;
    return &notifier;
}

}
