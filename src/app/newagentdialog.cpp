#include "newagentdialog.h"

#include "dialogframe.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>

namespace belka::app {

namespace newagent {

QStringList agentKinds()
{
    return {QStringLiteral("claude"), QStringLiteral("codex"), QStringLiteral("gemini"), QStringLiteral("opencode"),
            QStringLiteral("cursor"), QStringLiteral("amp")};
}

QString defaultFolder(const model::Snapshot& snapshot, const QString& workspaceId)
{
    for (const model::Workspace& workspace : snapshot.workspaces) {
        if (workspace.id == workspaceId && !workspace.cwd.isEmpty())
            return workspace.cwd;
    }
    for (const model::Agent& agent : snapshot.agentsIn(workspaceId)) {
        if (!agent.cwd.isEmpty())
            return agent.cwd;
    }
    return QDir::homePath();
}

}

NewAgentDialog::NewAgentDialog(const QString& defaultFolder, QWidget* parent, bool plainTerminals)
    : QDialog(parent)
{
    setWindowTitle(plainTerminals ? tr("New terminal") : tr("New agent"));

    auto* form = new QFormLayout(this);
    m_name = new QLineEdit;
    m_name->setPlaceholderText(plainTerminals ? tr("Name (optional)") : tr("Agent name"));
    m_kind = new QComboBox;
    if (plainTerminals)
        m_kind->addItem(tr("Terminal"), QString());
    for (const QString& kind : newagent::agentKinds())
        m_kind->addItem(kind, kind);
    m_folder = new QLineEdit(defaultFolder);
    auto* browse = new QPushButton(tr("Choose…"));
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Agent folder"), m_folder->text());
        if (!dir.isEmpty())
            m_folder->setText(dir);
    });
    auto* folderRow = new QHBoxLayout;
    folderRow->addWidget(m_folder, 1);
    folderRow->addWidget(browse);
    form->addRow(tr("Name"), m_name);
    form->addRow(tr("Type"), m_kind);
    form->addRow(tr("Folder"), folderRow);

    form->addRow(dialogFooter(this, tr("Create")));

    applyDialogFrame(this, DialogSizing::Content);
}

QString NewAgentDialog::agentName() const
{
    return m_name->text().trimmed();
}

QString NewAgentDialog::agentKind() const
{
    return m_kind->currentData().toString();
}

QString NewAgentDialog::folder() const
{
    return m_folder->text().trimmed();
}

}
