#include "newspacedialog.h"

#include "dialogframe.h"

#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>

namespace belka::app {

NewSpaceDialog::NewSpaceDialog(const QString& defaultFolder, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("New space"));

    auto* form = new QFormLayout(this);
    m_name = new QLineEdit;
    m_name->setPlaceholderText(tr("Space name"));
    m_folder = new QLineEdit(defaultFolder);
    auto* browse = new QPushButton(tr("Choose…"));
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Space folder"), m_folder->text());
        if (!dir.isEmpty())
            m_folder->setText(dir);
    });
    auto* folderRow = new QHBoxLayout;
    folderRow->addWidget(m_folder, 1);
    folderRow->addWidget(browse);
    form->addRow(tr("Name"), m_name);
    form->addRow(tr("Folder"), folderRow);

    auto* footer = new QHBoxLayout;
    footer->addStretch(1);
    auto* cancel = new QPushButton(tr("Cancel"));
    auto* create = new QPushButton(tr("Create"));
    create->setObjectName(QStringLiteral("primary"));
    create->setDefault(true);
    connect(create, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    footer->addWidget(cancel);
    footer->addWidget(create);
    form->addRow(footer);

    applyDialogFrame(this, DialogSizing::Content);
}

QString NewSpaceDialog::spaceName() const
{
    return m_name->text().trimmed();
}

QString NewSpaceDialog::folder() const
{
    return m_folder->text();
}

}
