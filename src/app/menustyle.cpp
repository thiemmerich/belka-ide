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
        .arg(theme::accent().name(), theme::accentText().name());
}

}
