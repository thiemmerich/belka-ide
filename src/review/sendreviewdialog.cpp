#include "review/sendreviewdialog.h"

#include "theme/theme.h"

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <functional>
#include <utility>

namespace belka::review {

namespace {

QString canonical(const QString& path)
{
    const QString resolved = QFileInfo(path).canonicalFilePath();
    return resolved.isEmpty() ? QDir::cleanPath(path) : resolved;
}

}

struct SendReviewDialog::Private {
    const ReviewSession* session = nullptr;
    QString reviewKey;
    QList<AgentChoice> agents;
    QString worktree;
    QRadioButton* agentRadio = nullptr;
    QComboBox* agentCombo = nullptr;
    QLabel* noAgentHint = nullptr;
    QRadioButton* pullRequestRadio = nullptr;
    QLabel* blockedHint = nullptr;
    QSpinBox* pullRequestSpin = nullptr;
    QPlainTextEdit* preview = nullptr;
    QPushButton* sendButton = nullptr;
    std::function<void()> refresh;

    const AgentChoice* selectedAgent() const
    {
        const int index = agentCombo->currentIndex();
        return index >= 0 && index < agents.size() ? &agents.at(index) : nullptr;
    }
};

SendReviewDialog::SendReviewDialog(const ReviewSession& session, const QString& paneId, const QString& agentName,
                                   bool agentBlocked, QWidget* parent)
    : SendReviewDialog(session, paneId, {AgentChoice {paneId, agentName, {}, agentBlocked}}, {}, parent)
{
}

SendReviewDialog::SendReviewDialog(const ReviewSession& session, const QString& reviewKey,
                                   const QList<AgentChoice>& agents, const QString& worktree, QWidget* parent)
    : QDialog(parent), d(std::make_unique<Private>())
{
    d->session = &session;
    d->reviewKey = reviewKey;
    d->agents = agents;
    d->worktree = worktree;

    setWindowTitle(tr("Send review"));
    const auto applyStyle = [this] {
        setStyleSheet(QStringLiteral(
                          "QDialog { background: #2B2D30; }"
                          "QLabel, QRadioButton { color: #C8CCD4; background: transparent; }"
                          "QSpinBox { background: #1E1F22; color: #C8CCD4; border: 1px solid #3C3E42; padding: 2px 4px; }"
                          "QPlainTextEdit { background: #1E1F22; color: #BCBEC4; border: 1px solid #3C3E42; }"
                          "QPushButton { color: #C8CCD4; background: #3C3F41; border: none; padding: 5px 14px; }"
                          "QPushButton#send { background: %1; color: %2; }"
                          "QPushButton#send:disabled { background: #3C3E42; color: #7F8691; }")
                          .arg(theme::accent().name(), theme::accentText().name())
                      + theme::comboStyleSheet());
    };
    applyStyle();
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this, applyStyle);

    d->agentRadio = new QRadioButton(tr("Prompt to the agent"), this);
    d->agentCombo = new QComboBox(this);
    for (const AgentChoice& agent : std::as_const(d->agents))
        d->agentCombo->addItem(agent.blocked ? tr("%1 (waiting for permission)").arg(agent.name) : agent.name);
    d->agentCombo->setCurrentIndex(preselectedAgentIndex(d->agents, d->worktree));
    d->agentCombo->setEnabled(!d->agents.isEmpty());

    d->noAgentHint = new QLabel(tr("no agent in this space"), this);
    d->noAgentHint->setStyleSheet(QStringLiteral("color: #7F8691;"));
    d->noAgentHint->setVisible(d->agents.isEmpty());

    auto* agentRow = new QHBoxLayout;
    agentRow->addWidget(d->agentRadio);
    agentRow->addWidget(d->agentCombo, 1);
    agentRow->addWidget(d->noAgentHint);
    d->agentRadio->setEnabled(!d->agents.isEmpty());

    d->blockedHint = new QLabel(
        tr("The agent is waiting for permission. Answer in the terminal before sending."), this);
    d->blockedHint->setStyleSheet(QStringLiteral("color: #E5A23B;"));

    d->pullRequestRadio = new QRadioButton(tr("Comments on the PR"), this);

    auto* prLabel = new QLabel(tr("PR number"), this);
    d->pullRequestSpin = new QSpinBox(this);
    d->pullRequestSpin->setRange(0, 999999);
    d->pullRequestSpin->setSpecialValueText(tr("not set"));

    auto* prRow = new QHBoxLayout;
    prRow->addWidget(prLabel);
    prRow->addWidget(d->pullRequestSpin);
    prRow->addStretch();

    d->preview = new QPlainTextEdit(this);
    d->preview->setReadOnly(true);
    QFont mono(QStringLiteral("JetBrains Mono"));
    mono.setStyleHint(QFont::Monospace);
    d->preview->setFont(mono);

    d->sendButton = new QPushButton(tr("Send (%1)").arg(session.count(reviewKey)), this);
    d->sendButton->setObjectName(QStringLiteral("send"));
    auto* cancelButton = new QPushButton(tr("Cancel"), this);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(cancelButton);
    buttons->addWidget(d->sendButton);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(agentRow);
    layout->addWidget(d->blockedHint);
    layout->addWidget(d->pullRequestRadio);
    layout->addLayout(prRow);
    layout->addWidget(d->preview, 1);
    layout->addLayout(buttons);

    d->refresh = [this] {
        const AgentChoice* agent = d->selectedAgent();
        d->blockedHint->setVisible(agent && agent->blocked);
        d->pullRequestSpin->setEnabled(destination() == Destination::PullRequest);
        d->preview->setPlainText(previewText());
        d->sendButton->setEnabled(canSend());
    };

    connect(d->agentRadio, &QRadioButton::toggled, this, d->refresh);
    connect(d->pullRequestRadio, &QRadioButton::toggled, this, d->refresh);
    connect(d->agentCombo, &QComboBox::currentIndexChanged, this, d->refresh);
    connect(d->pullRequestSpin, &QSpinBox::valueChanged, this, d->refresh);
    connect(d->sendButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    const AgentChoice* selected = d->selectedAgent();
    setDestination(selected && !selected->blocked ? Destination::Agent : Destination::PullRequest);
    d->refresh();
}

SendReviewDialog::~SendReviewDialog() = default;

SendReviewDialog::Destination SendReviewDialog::destination() const
{
    return d->pullRequestRadio->isChecked() ? Destination::PullRequest : Destination::Agent;
}

void SendReviewDialog::setDestination(Destination destination)
{
    if (destination == Destination::Agent)
        d->agentRadio->setChecked(true);
    else
        d->pullRequestRadio->setChecked(true);
}

int SendReviewDialog::pullRequestNumber() const
{
    return d->pullRequestSpin->value();
}

void SendReviewDialog::setPullRequestNumber(int number)
{
    d->pullRequestSpin->setValue(number);
}

QString SendReviewDialog::selectedAgentPaneId() const
{
    const AgentChoice* agent = d->selectedAgent();
    return agent ? agent->paneId : QString();
}

QString SendReviewDialog::agentPromptText() const
{
    const QString prompt = d->session->agentPrompt(d->reviewKey);
    const AgentChoice* agent = d->selectedAgent();
    if (prompt.isEmpty() || !agent || d->worktree.isEmpty() || isInside(agent->cwd, d->worktree))
        return prompt;
    return QStringLiteral("Review of the worktree %1:\n\n%2").arg(d->worktree, prompt);
}

QString SendReviewDialog::previewText() const
{
    if (destination() == Destination::Agent)
        return agentPromptText();

    QStringList lines;
    for (const PullRequestComment& c : d->session->pullRequestComments(d->reviewKey))
        lines.append(c.path + QLatin1Char(':') + QString::number(c.line) + QStringLiteral("  ") + c.body);
    return lines.join(QLatin1Char('\n'));
}

bool SendReviewDialog::canSend() const
{
    if (d->session->count(d->reviewKey) == 0)
        return false;
    if (destination() == Destination::Agent) {
        const AgentChoice* agent = d->selectedAgent();
        return agent && !agent->blocked;
    }
    return pullRequestNumber() > 0;
}

int SendReviewDialog::preselectedAgentIndex(const QList<AgentChoice>& agents, const QString& worktree)
{
    if (agents.isEmpty())
        return -1;
    if (worktree.isEmpty())
        return 0;

    for (int i = 0; i < agents.size(); ++i) {
        if (isInside(agents.at(i).cwd, worktree))
            return i;
    }

    int nearest = -1;
    for (int i = 0; i < agents.size(); ++i) {
        if (!isInside(worktree, agents.at(i).cwd))
            continue;
        if (nearest < 0 || agents.at(i).cwd.size() > agents.at(nearest).cwd.size())
            nearest = i;
    }
    return nearest >= 0 ? nearest : 0;
}

bool SendReviewDialog::isInside(const QString& path, const QString& directory)
{
    if (path.isEmpty() || directory.isEmpty())
        return false;
    const QString child = canonical(path);
    const QString parent = canonical(directory);
    if (child == parent)
        return true;
    const QString prefix = parent.endsWith(QLatin1Char('/')) ? parent : parent + QLatin1Char('/');
    return child.startsWith(prefix);
}

}
