#include "app/closespacedialog.h"

#include "app/dialogframe.h"
#include "theme/theme.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace belka::app {

namespace {

constexpr int kListLimit = 8;

QString terminalLine(const herdr::Agent& agent)
{
    const QString name = agent.title.toHtmlEscaped();
    switch (agent.status) {
    case herdr::AgentStatus::Blocked:
        return QStringLiteral("<span style='color:%1'>&#9679; %2</span>")
            .arg(theme::statusBlocked.name(),
                 QCoreApplication::translate("CloseSpaceDialog", "%1 (blocked)").arg(name));
    case herdr::AgentStatus::Working:
        return QStringLiteral("<span style='color:%1'>&#9679; %2</span>")
            .arg(theme::statusBlocked.name(),
                 QCoreApplication::translate("CloseSpaceDialog", "%1 (working)").arg(name));
    case herdr::AgentStatus::Done:
    case herdr::AgentStatus::Idle:
    case herdr::AgentStatus::Unknown:
        break;
    }
    return QStringLiteral("<span style='color:%1'>&#9675;</span> %2").arg(theme::textDim.name(), name);
}

}

QString closeSpaceTerminalsHtml(const QList<herdr::Agent>& terminals)
{
    if (terminals.isEmpty())
        return {};
    const int count = terminals.size();
    const QString intro = QCoreApplication::translate(
        "CloseSpaceDialog", "The %n terminal(s) of this space will be closed, including the running agent(s).",
        nullptr, count);
    QString html = QStringLiteral("<p>%1</p>").arg(intro);
    for (int i = 0; i < qMin(count, kListLimit); ++i)
        html += QStringLiteral("<div>%1</div>").arg(terminalLine(terminals.at(i)));
    if (count > kListLimit)
        html += QStringLiteral("<div style='color:%1'>%2</div>")
                    .arg(theme::textDim.name(),
                         QCoreApplication::translate("CloseSpaceDialog", "and %1 more").arg(count - kListLimit));
    return html;
}

QString closeSpaceNotesText(int noteCount)
{
    if (noteCount <= 0)
        return {};
    return QCoreApplication::translate("CloseSpaceDialog",
                                       "%n board note(s) of this space will also be deleted.", nullptr, noteCount);
}

CloseSpaceDialog::CloseSpaceDialog(const QString& spaceName, const QList<herdr::Agent>& terminals, QWidget* parent)
    : CloseSpaceDialog(spaceName, terminals, 0, parent)
{
}

CloseSpaceDialog::CloseSpaceDialog(const QString& spaceName, const QList<herdr::Agent>& terminals, int noteCount,
                                   QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Close the space %1?").arg(spaceName));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(12);

    const QString terminalsHtml = closeSpaceTerminalsHtml(terminals);
    if (!terminalsHtml.isEmpty()) {
        auto* body = new QLabel(terminalsHtml);
        body->setObjectName(QStringLiteral("closeSpaceTerminals"));
        body->setTextFormat(Qt::RichText);
        body->setWordWrap(true);
        layout->addWidget(body);
    }

    const QString notesText = closeSpaceNotesText(noteCount);
    if (!notesText.isEmpty()) {
        auto* notes = new QLabel(notesText);
        notes->setObjectName(QStringLiteral("closeSpaceNotes"));
        notes->setWordWrap(true);
        layout->addWidget(notes);
    }

    auto* files = new QLabel(tr("Files and worktrees on disk are not deleted."));
    files->setObjectName(QStringLiteral("closeSpaceFiles"));
    files->setProperty("dim", true);
    files->setWordWrap(true);
    layout->addWidget(files);

    auto* footer = new QHBoxLayout;
    footer->setSpacing(8);
    footer->addStretch(1);
    auto* cancel = new QPushButton(tr("Cancel"), this);
    cancel->setObjectName(QStringLiteral("cancelCloseSpace"));
    cancel->setDefault(true);
    auto* confirm = new QPushButton(tr("Close space"), this);
    confirm->setObjectName(QStringLiteral("confirmCloseSpace"));
    confirm->setProperty("tone", QStringLiteral("danger"));
    confirm->setAutoDefault(false);
    connect(confirm, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    footer->addWidget(cancel);
    footer->addWidget(confirm);
    layout->addLayout(footer);

    applyDialogFrame(this, DialogSizing::Content);
}

}
