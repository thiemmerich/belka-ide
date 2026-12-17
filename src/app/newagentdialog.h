#pragma once

#include "backend/herdr/herdrprotocol.h"

#include <QDialog>
#include <QStringList>

class QComboBox;
class QLineEdit;

namespace belka::app {

namespace newagent {

QStringList agentKinds();
QString defaultFolder(const herdr::Snapshot& snapshot, const QString& workspaceId);

}

class NewAgentDialog : public QDialog {
    Q_OBJECT

public:
    NewAgentDialog(const QString& defaultFolder, QWidget* parent = nullptr, bool plainTerminals = false);

    QString agentName() const;
    QString agentKind() const;
    QString folder() const;

private:
    QLineEdit* m_name = nullptr;
    QComboBox* m_kind = nullptr;
    QLineEdit* m_folder = nullptr;
};

}
