#pragma once

#include <QColor>
#include <QCoreApplication>
#include <QList>
#include <QString>

class QDialog;
class QWidget;

namespace belka::app {

enum class DialogTone {
    Neutral,
    Warning,
    Danger,
};

struct ConfirmRow {
    QString label;
    QColor color;
    QString status;
    bool highlighted = false;
};

struct ConfirmRequest {
    QString title;
    QString text;
    QString informative;
    QString detail;
    QString confirmText;
    QString cancelText = QCoreApplication::translate("MessageDialog", "Cancel");
    DialogTone tone = DialogTone::Neutral;
    QString listHeading;
    QList<ConfirmRow> rows;
    QString footnote;
};

QDialog* makeConfirmDialog(QWidget* parent, const ConfirmRequest& request);
bool askConfirmation(QWidget* parent, const ConfirmRequest& request);
void showNotice(QWidget* parent, const QString& title, const QString& text, DialogTone tone = DialogTone::Neutral);

}
