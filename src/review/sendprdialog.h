#pragma once

#include "protocol/protocol.h"

#include <QDialog>
#include <QString>

class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace belka::review {

class SendPrDialog : public QDialog {
    Q_OBJECT

public:
    SendPrDialog(const protocol::PullRequest& pr, const QString& agentName, QWidget* parent = nullptr);
    SendPrDialog(const QString& prompt, const QString& agentName, QWidget* parent = nullptr);

    QString prompt() const;

private:
    QPlainTextEdit* m_preview = nullptr;
    QPushButton* m_sendButton = nullptr;
    QLabel* m_emptyHint = nullptr;
};

}
