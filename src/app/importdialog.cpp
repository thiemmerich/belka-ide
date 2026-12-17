#include "app/importdialog.h"

#include "backend/agentbackend.h"
#include "dialogframe.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <utility>

namespace belka::app {

namespace {

QString agentCountText(int count)
{
    if (count == 0)
        return QCoreApplication::translate("ImportDialog", "0 agents");
    return QCoreApplication::translate("ImportDialog", "%n agent(s)", nullptr, count);
}

}

ImportDialog::ImportDialog(const model::Snapshot& herdrSnap, backend::AgentBackend* belka, QWidget* parent)
    : QDialog(parent),
      m_belka(belka),
      m_items(backend::planImport(herdrSnap, belka->snapshot()))
{
    setWindowTitle(tr("Import from herdr"));

    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Choose the herdr spaces to create in Belka. "
                                "Agents with a session come back with claude --resume."));
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* list = new QWidget;
    auto* listLayout = new QVBoxLayout(list);
    for (const backend::ImportItem& item : m_items) {
        const QString text = QStringLiteral("%1 — %2%3")
                                 .arg(item.name, agentCountText(item.agents.size()),
                                      item.alreadyExists ? tr(" (already exists)") : QString());
        auto* box = new QCheckBox(text);
        box->setChecked(!item.alreadyExists);
        m_boxes.append(box);
        listLayout->addWidget(box);
    }
    if (m_items.isEmpty()) {
        listLayout->addWidget(new QLabel(tr("No spaces in herdr to import.")));
    }
    listLayout->addStretch(1);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(list);
    layout->addWidget(scroll, 1);

    m_progress = new QProgressBar;
    m_progress->hide();
    layout->addWidget(m_progress);

    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);

    m_importButton = new QPushButton(tr("Import"));
    m_importButton->setObjectName(QStringLiteral("primary"));
    m_importButton->setEnabled(!m_items.isEmpty());
    m_closeButton = new QPushButton(tr("Cancel"));
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    buttons->addWidget(m_importButton);
    buttons->addWidget(m_closeButton);
    layout->addLayout(buttons);

    connect(m_importButton, &QPushButton::clicked, this, &ImportDialog::startImport);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::reject);

    applyDialogFrame(this, DialogSizing::Resizable, QStringLiteral("import-herdr"));
}

void ImportDialog::startImport()
{
    QList<backend::ImportItem> selected;
    for (int i = 0; i < m_boxes.size(); ++i) {
        if (m_boxes.at(i)->isChecked()) {
            selected.append(m_items.at(i));
        }
    }
    if (selected.isEmpty()) {
        m_summary->setText(tr("No space selected."));
        return;
    }

    for (QCheckBox* box : std::as_const(m_boxes)) {
        box->setEnabled(false);
    }
    m_importButton->setEnabled(false);
    m_progress->setRange(0, selected.size());
    m_progress->setValue(0);
    m_progress->show();
    m_summary->clear();
    m_errors.clear();

    const QPointer<ImportDialog> self(this);
    backend::runImport(selected, m_belka, [self, total = selected.size()](int done, int, const QString& error) {
        if (self) {
            self->handleProgress(done, total, error);
        }
    });
}

void ImportDialog::handleProgress(int done, int total, const QString& error)
{
    m_progress->setValue(done);
    if (!error.isEmpty()) {
        m_errors.append(error);
    }
    if (done >= total) {
        showSummary(total);
    }
}

void ImportDialog::showSummary(int total)
{
    const int failed = m_errors.size();
    const int imported = total - failed;
    QString text = imported == 0 ? tr("0 spaces imported") : tr("%n space(s) imported", nullptr, imported);
    if (failed > 0) {
        text += tr("\n%1 failed:\n%2").arg(failed).arg(m_errors.join(QLatin1Char('\n')));
    }
    m_summary->setText(text);
    m_closeButton->setText(tr("Close"));
}

}
