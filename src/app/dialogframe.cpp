#include "app/dialogframe.h"

#include "theme/theme.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QDialog>
#include <QIcon>
#include <QHBoxLayout>
#include <QLayout>
#include <QPushButton>
#include <QPoint>
#include <QRect>
#include <QSettings>
#include <QSize>
#include <QWidget>
#include <QtGlobal>

namespace belka::app {

namespace {

QString frameStyleSheet()
{
    return QStringLiteral(
        "QDialog { background: #2B2D30; }"
        "QLabel, QCheckBox, QRadioButton { color: #C8CCD4; background: transparent; }"
        "QLabel[dim=\"true\"] { color: #7F8691; }"
        "QPushButton { color: #C8CCD4; background: #3C3F41; border: none; border-radius: 4px; padding: 5px 14px; }"
        "QPushButton:hover { background: #4A4E55; }"
        "QPushButton:disabled { color: #7F8691; background: #35383D; }"
        "QPushButton#primary { color: %1; background: %2; }"
        "QPushButton#primary:hover { background: %3; }"
        "QPushButton#primary:disabled { color: #7F8691; background: #3C3E42; }"
        "QPushButton[tone=\"danger\"] { color: #E06C6C; background: transparent; border: 1px solid #E06C6C; }"
        "QPushButton[tone=\"danger\"]:hover { background: #3A2A2E; }"
        "QLineEdit, QComboBox, QPlainTextEdit { color: #C8CCD4; background: #1E1F22; border: 1px solid #4A4E55;"
        " border-radius: 4px; padding: 4px 6px; selection-background-color: %4; selection-color: %1; }"
        "QLineEdit:focus, QComboBox:focus { border: 1px solid %2; }"
        "QComboBox QAbstractItemView { color: #C8CCD4; background: #2B2D30; border: 1px solid #4A4E55;"
        " selection-background-color: #343B47; selection-color: #C8CCD4; outline: none; }"
        "QListWidget, QTreeWidget { color: #C8CCD4; background: #1E1F22; border: 1px solid #4A4E55; border-radius: 4px; }"
        "QScrollArea { background: transparent; border: none; }"
        "QScrollArea > QWidget { background: transparent; }")
        .arg(theme::accentText().name(), theme::accent().name(), theme::accentHover().name(), theme::accent().name());
}

QString sizeSettingsKey(const QString& key)
{
    return QStringLiteral("dialogs/%1/size").arg(key);
}

QSize storedSize(const QString& key)
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    const QSize size = settings.value(sizeSettingsKey(key)).toSize();
    if (size.width() < kDialogWidth || size.height() < kDialogHeight)
        return QSize(kDialogWidth, kDialogHeight);
    return size;
}

void storeSize(const QString& key, const QSize& size)
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.setValue(sizeSettingsKey(key), size);
}

void centerOnParent(QDialog* dialog)
{
    const QWidget* parent = dialog->parentWidget();
    if (!parent)
        return;
    const QRect anchor = parent->window()->geometry();
    dialog->move(anchor.center() - QPoint(dialog->width() / 2, dialog->height() / 2));
}

}

void applyDialogFrame(QDialog* dialog, DialogSizing sizing, const QString& settingsKey)
{
    dialog->setStyleSheet(frameStyleSheet() + dialog->styleSheet());
    for (QAbstractButton* button : dialog->findChildren<QAbstractButton*>())
        button->setIcon(QIcon());

    if (sizing == DialogSizing::Content) {
        dialog->layout()->activate();
        dialog->setFixedSize(kDialogWidth, dialog->sizeHint().height());
        centerOnParent(dialog);
        return;
    }

    dialog->setMinimumSize(kDialogWidth, kDialogHeight);
    dialog->resize(settingsKey.isEmpty() ? QSize(kDialogWidth, kDialogHeight) : storedSize(settingsKey));
    centerOnParent(dialog);
    if (!settingsKey.isEmpty()) {
        QObject::connect(dialog, &QDialog::finished, dialog, [dialog, settingsKey] {
            storeSize(settingsKey, dialog->size());
        });
    }
}

QWidget* dialogFooter(QDialog* dialog, const QString& confirmText)
{
    auto* footer = new QWidget(dialog);
    auto* row = new QHBoxLayout(footer);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    row->addStretch(1);
    auto* cancel = new QPushButton(QCoreApplication::translate("DialogFrame", "Cancel"), footer);
    auto* confirm = new QPushButton(confirmText, footer);
    confirm->setObjectName(QStringLiteral("primary"));
    confirm->setDefault(true);
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(confirm, &QPushButton::clicked, dialog, &QDialog::accept);
    row->addWidget(cancel);
    row->addWidget(confirm);
    return footer;
}

}
