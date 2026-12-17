#pragma once

#include <QAbstractItemView>
#include <QColor>
#include <QComboBox>
#include <QImage>
#include <QRect>
#include <QTest>

inline QColor comboFieldColor(QComboBox* combo)
{
    const QImage image = combo->grab().toImage();
    return QColor(image.pixel(3, image.height() / 2));
}

inline QColor comboPopupColor(QComboBox* combo, int row)
{
    combo->showPopup();
    QTest::qWait(50);
    QAbstractItemView* list = combo->view();
    const QImage image = list->viewport()->grab().toImage();
    const QRect rect = list->visualRect(list->model()->index(row, 0));
    const QColor color(image.pixel(image.width() - 4, rect.center().y()));
    combo->hidePopup();
    QTest::qWait(20);
    return color;
}

inline bool nearColor(const QColor& actual, const QColor& expected)
{
    return qAbs(actual.red() - expected.red()) <= 16 && qAbs(actual.green() - expected.green()) <= 16
        && qAbs(actual.blue() - expected.blue()) <= 16;
}
