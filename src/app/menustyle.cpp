#include "app/menustyle.h"

#include "theme/theme.h"

#include <QMenu>
#include <QPalette>

namespace belka::app {

void applyMenuStyle(QMenu* menu)
{
    const QString selected = theme::css(theme::accentSoft());
    QPalette palette = menu->palette();
    const QColor text(0xDF, 0xE1, 0xE5);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::ButtonText, text);
    menu->setPalette(palette);
    menu->setStyleSheet(QStringLiteral(
        "QMenu { background: #2B2D30; color: #DFE1E5; border: 1px solid #43454A; padding: 4px; }"
        "QMenu::item { padding: 4px 16px 4px 8px; border-radius: 4px; }"
        "QMenu::item:selected { background: %1; }"
        "QMenu::item:disabled { color: #7F8691; background: transparent; }")
                            .arg(selected));
}

}
