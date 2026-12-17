#include "app/namedialog.h"

#include "app/dialogframe.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace belka::app {

NameDialog::NameDialog(const QString& title, const QString& current, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(title);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(12);

    layout->addWidget(new QLabel(tr("Name"), this));
    m_edit = new QLineEdit(current, this);
    m_edit->selectAll();
    layout->addWidget(m_edit);
    layout->addStretch(1);

    auto* ok = new QPushButton(tr("Save"), this);
    ok->setObjectName(QStringLiteral("primary"));
    ok->setDefault(true);
    auto* cancel = new QPushButton(tr("Cancel"), this);
    auto* footer = new QHBoxLayout;
    footer->addStretch(1);
    footer->addWidget(cancel);
    footer->addWidget(ok);
    layout->addLayout(footer);

    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    applyDialogFrame(this, DialogSizing::Content);
}

QString NameDialog::name() const
{
    return m_edit->text().trimmed();
}

bool askName(QWidget* parent, const QString& title, const QString& current, QString& name)
{
    NameDialog dialog(title, current, parent);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    name = dialog.name();
    return true;
}

}
