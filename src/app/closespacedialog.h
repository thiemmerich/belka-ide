#pragma once

#include "model/modeltypes.h"

#include <QDialog>
#include <QList>
#include <QString>

namespace belka::app {

QString closeSpaceTerminalsHtml(const QList<model::Agent>& terminals);
QString closeSpaceNotesText(int noteCount);

class CloseSpaceDialog : public QDialog {
    Q_OBJECT

public:
    CloseSpaceDialog(const QString& spaceName, const QList<model::Agent>& terminals, QWidget* parent = nullptr);
    CloseSpaceDialog(const QString& spaceName, const QList<model::Agent>& terminals, int noteCount,
                     QWidget* parent = nullptr);
};

}
