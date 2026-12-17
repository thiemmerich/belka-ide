#pragma once

#include <QColor>
#include <QFont>
#include <QObject>
#include <QString>

namespace belka::theme {

inline const QColor consoleBackground{0x1E, 0x21, 0x27};
inline const QColor sidebarSelection{0x34, 0x3B, 0x47};
inline const QColor tabActive{0x4A, 0x54, 0x66};
inline const QColor tabInactive{0x26, 0x2A, 0x31};
inline const QColor text{0xC8, 0xCC, 0xD4};
inline const QColor textDim{0x7F, 0x86, 0x91};
inline const QColor editorBackground{0x1E, 0x1F, 0x22};
inline const QColor panelBackground{0x2B, 0x2D, 0x30};
inline const QColor statusWorking{0x35, 0x74, 0xF0};
inline const QColor statusBlocked{0xE5, 0xA2, 0x3B};
inline const QColor statusDone{0x73, 0xBD, 0x79};
inline const QColor statusIdle{0x8A, 0x91, 0x9C};

inline const QColor chrome{0x26, 0x28, 0x2C};
inline const QColor island{0x19, 0x1A, 0x1C};
inline const QColor islandToolbar{0x21, 0x23, 0x26};
inline const QColor separator{0x32, 0x34, 0x38};
inline const QColor selection{0x2A, 0x43, 0x71};
inline const QColor hover{0x2E, 0x30, 0x34};
constexpr int islandGap = 6;
constexpr int islandRadius = 8;

enum class FontSize { Small = 0, Medium = 1, Large = 2 };
enum class Accent { Yellow = 0, Blue = 1, Orange = 2, Red = 3 };

FontSize fontSize();
void setFontSize(FontSize size);
qreal fontScale();
int px(int basePixels);

Accent accentChoice();
void setAccent(Accent accent);
QColor accentColor(Accent choice);
QColor accent();
QColor accentHover();
QColor accentText();
QColor accentSoft();
QString css(const QColor& color);
QString comboStyleSheet();

QFont monoFont(int pointSize = 10);
QFont uiFont(int pointSize = 10);
void loadBundledFonts();

class ThemeNotifier : public QObject {
    Q_OBJECT

public:
    static ThemeNotifier* instance();

signals:
    void fontSizeChanged();
    void accentChanged();

private:
    ThemeNotifier() = default;
};

}
