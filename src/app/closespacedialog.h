#pragma once

#include "backend/herdr/herdrprotocol.h"

#include <QDialog>
#include <QList>
#include <QString>

namespace belka::app {

QString closeSpaceTerminalsHtml(const QList<herdr::Agent>& terminals);
QString closeSpaceNotesText(int noteCount);

class CloseSpaceDialog : public QDialog {
    Q_OBJECT

public:
    CloseSpaceDialog(const QString& spaceName, const QList<herdr::Agent>& terminals, QWidget* parent = nullptr);
    CloseSpaceDialog(const QString& spaceName, const QList<herdr::Agent>& terminals, int noteCount,
                     QWidget* parent = nullptr);
};

}
