#include "app/spaceconfigdialog.h"

#include "app/dialogframe.h"
#include "git/worktreediscovery.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QVBoxLayout>

namespace belka::app {

namespace {

constexpr int kPreviewDelayMs = 400;

QString worktreeLabel(const QString& spaceCwd, const git::DiscoveredWorktree& worktree)
{
    const QString root = QFileInfo(spaceCwd).canonicalFilePath();
    QString label = QDir(root.isEmpty() ? spaceCwd : root).relativeFilePath(worktree.path);
    if (!worktree.branch.isEmpty())
        label += QStringLiteral("  ·  ") + worktree.branch;
    if (worktree.changedFiles > 0)
        label += QStringLiteral("  ·  ")
            + QCoreApplication::translate("SpaceConfigDialog", "+%1 changes").arg(worktree.changedFiles);
    return label;
}

}

struct SpaceConfigDialog::Private {
    QString spaceCwd;
    QPlainTextEdit* patternEdit = nullptr;
    QLabel* previewTitle = nullptr;
    QListWidget* preview = nullptr;
    QTimer previewTimer;
    QFutureWatcher<QList<git::DiscoveredWorktree>>* watcher = nullptr;
    int generation = 0;
};

SpaceConfigDialog::SpaceConfigDialog(const QString& spaceCwd, const QStringList& patterns, QWidget* parent)
    : QDialog(parent), d(std::make_unique<Private>())
{
    d->spaceCwd = spaceCwd;
    setWindowTitle(tr("Configure space"));

    const QString folder = QFileInfo(spaceCwd).fileName();
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Worktree folder patterns (one line per pattern)")));
    d->patternEdit = new QPlainTextEdit(patterns.join(QLatin1Char('\n')), this);
    d->patternEdit->setFixedHeight(96);
    layout->addWidget(d->patternEdit);

    auto* help = new QLabel(tr("One pattern per line, relative to the space folder. Example: .worktrees/*/*. "
                               "Empty: Belka looks in .worktrees/ and in ../%1-wt/.")
                                .arg(folder),
                            this);
    help->setWordWrap(true);
    layout->addWidget(help);

    d->previewTitle = new QLabel(tr("Worktrees found"), this);
    layout->addWidget(d->previewTitle);
    d->preview = new QListWidget(this);
    layout->addWidget(d->preview, 1);

    layout->addWidget(dialogFooter(this, tr("Save")));

    d->previewTimer.setSingleShot(true);
    d->previewTimer.setInterval(kPreviewDelayMs);
    connect(&d->previewTimer, &QTimer::timeout, this, [this] {
        const QStringList current = this->patterns();
        const int generation = ++d->generation;
        d->watcher = new QFutureWatcher<QList<git::DiscoveredWorktree>>(this);
        connect(d->watcher, &QFutureWatcher<QList<git::DiscoveredWorktree>>::finished, this,
                [this, generation, watcher = d->watcher] {
                    if (generation == d->generation) {
                        d->preview->clear();
                        const auto found = watcher->result();
                        d->previewTitle->setText(tr("Worktrees found (%1)").arg(static_cast<int>(found.size())));
                        for (const git::DiscoveredWorktree& worktree : found) {
                            auto* item = new QListWidgetItem(worktreeLabel(d->spaceCwd, worktree), d->preview);
                            item->setToolTip(worktree.path);
                        }
                        if (found.isEmpty()) {
                            auto* none = new QListWidgetItem(tr("No worktree found"), d->preview);
                            none->setFlags(Qt::NoItemFlags);
                        }
                    }
                    watcher->deleteLater();
                });
        d->watcher->setFuture(QtConcurrent::run([spaceCwd = d->spaceCwd, current] {
            return git::discoverWorktrees(spaceCwd, current);
        }));
    });
    connect(d->patternEdit, &QPlainTextEdit::textChanged, this, [this] { d->previewTimer.start(); });
    applyDialogFrame(this, DialogSizing::Resizable, QStringLiteral("space-config"));
    d->previewTimer.start();
}

SpaceConfigDialog::~SpaceConfigDialog() = default;

QStringList SpaceConfigDialog::patterns() const
{
    QStringList result;
    for (const QString& line : d->patternEdit->toPlainText().split(QLatin1Char('\n'))) {
        const QString pattern = line.trimmed();
        if (!pattern.isEmpty())
            result.append(pattern);
    }
    return result;
}

}
