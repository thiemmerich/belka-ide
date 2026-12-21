#include "review/sendprdialog.h"

#include "review/prprompt.h"
#include "theme/theme.h"

#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace belka::review {

namespace theme = belka::theme;

SendPrDialog::SendPrDialog(const protocol::PullRequest& pr, const QString& agentName, QWidget* parent)
    : SendPrDialog(pullRequestPrompt(pr), agentName, parent)
{
}

SendPrDialog::SendPrDialog(const QString& prompt, const QString& agentName, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Send to the agent"));
    setMinimumWidth(560);
    const auto applyStyle = [this] {
        setStyleSheet(QStringLiteral(
                          "QDialog { background: #2B2D30; }"
                          "QLabel { color: #C8CCD4; background: transparent; }"
                          "QPlainTextEdit { background: #1E1F22; color: #BCBEC4; border: 1px solid #3C3E42; }"
                          "QPushButton { color: #C8CCD4; background: #3C3F41; border: none; padding: 5px 14px; }"
                          "QPushButton#send { background: %1; color: %2; }"
                          "QPushButton#send:disabled { background: #3C3E42; color: #7F8691; }")
                          .arg(theme::accent().name(), theme::accentText().name()));
    };
    applyStyle();
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this, applyStyle);

    auto* target = new QLabel(tr("To: %1").arg(agentName), this);

    m_preview = new QPlainTextEdit(this);
    m_preview->setPlainText(prompt);
    QFont mono(QStringLiteral("JetBrains Mono"));
    mono.setStyleHint(QFont::Monospace);
    m_preview->setFont(mono);

    m_emptyHint = new QLabel(tr("Nothing to send: CI is green and there are no new comments."), this);
    m_emptyHint->setStyleSheet(QStringLiteral("color: #7F8691;"));

    m_sendButton = new QPushButton(tr("Send"), this);
    m_sendButton->setObjectName(QStringLiteral("send"));
    auto* cancelButton = new QPushButton(tr("Cancel"), this);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(cancelButton);
    buttons->addWidget(m_sendButton);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(target);
    layout->addWidget(m_preview, 1);
    layout->addWidget(m_emptyHint);
    layout->addLayout(buttons);

    const auto refresh = [this] {
        const bool empty = m_preview->toPlainText().trimmed().isEmpty();
        m_emptyHint->setVisible(empty);
        m_sendButton->setEnabled(!empty);
    };
    connect(m_preview, &QPlainTextEdit::textChanged, this, refresh);
    connect(m_sendButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    refresh();
}

QString SendPrDialog::prompt() const
{
    return m_preview->toPlainText();
}

}
