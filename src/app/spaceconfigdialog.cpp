#include "app/spaceconfigdialog.h"

#include "app/dialogframe.h"
#include "git/worktreediscovery.h"
#include "theme/theme.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QVBoxLayout>

#include <algorithm>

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
    QLineEdit* folderEdit = nullptr;
    QLabel* folderError = nullptr;
    QPushButton* save = nullptr;
    QLabel* patternHelp = nullptr;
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

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Space folder")));
    d->folderEdit = new QLineEdit(spaceCwd, this);
    d->folderEdit->setObjectName(QStringLiteral("spaceFolderEdit"));
    auto* browse = new QPushButton(tr("Choose…"), this);
    browse->setObjectName(QStringLiteral("spaceFolderBrowse"));
    browse->setAutoDefault(false);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Space folder"), d->folderEdit->text());
        if (!dir.isEmpty())
            d->folderEdit->setText(dir);
    });
    auto* folderRow = new QHBoxLayout;
    folderRow->addWidget(d->folderEdit, 1);
    folderRow->addWidget(browse);
    layout->addLayout(folderRow);
    auto* folderHelp = new QLabel(tr("Issues and new terminals use this folder. Terminals already open stay where they are."),
                                  this);
    folderHelp->setWordWrap(true);
    layout->addWidget(folderHelp);
    d->folderError = new QLabel(tr("This folder does not exist"), this);
    d->folderError->setObjectName(QStringLiteral("spaceFolderError"));
    d->folderError->setStyleSheet(QStringLiteral("color: #E06C6C;"));
    QSizePolicy errorPolicy = d->folderError->sizePolicy();
    errorPolicy.setRetainSizeWhenHidden(true);
    d->folderError->setSizePolicy(errorPolicy);
    d->folderError->hide();
    layout->addWidget(d->folderError);

    layout->addWidget(new QLabel(tr("Worktree folder patterns (one line per pattern)")));
    d->patternEdit = new QPlainTextEdit(patterns.join(QLatin1Char('\n')), this);
    d->patternEdit->setFixedHeight(theme::px(72));
    layout->addWidget(d->patternEdit);

    d->patternHelp = new QLabel(this);
    d->patternHelp->setWordWrap(true);
    layout->addWidget(d->patternHelp);

    d->previewTitle = new QLabel(tr("Worktrees found"), this);
    layout->addWidget(d->previewTitle);
    d->preview = new QListWidget(this);
    d->preview->setMinimumHeight(theme::px(72));
    layout->addWidget(d->preview, 1);

    QWidget* footer = dialogFooter(this, tr("Save"));
    d->save = footer->findChild<QPushButton*>(QStringLiteral("primary"));
    layout->addWidget(footer);

    const auto updatePatternHelp = [this] {
        d->patternHelp->setText(tr("One pattern per line, relative to the space folder. Example: .worktrees/*/*. "
                                   "Empty: Belka looks in .worktrees/ and in ../%1-wt/.")
                                    .arg(QFileInfo(this->folder()).fileName()));
    };
    updatePatternHelp();

    d->previewTimer.setSingleShot(true);
    d->previewTimer.setInterval(kPreviewDelayMs);
    connect(&d->previewTimer, &QTimer::timeout, this, [this, updatePatternHelp] {
        updatePatternHelp();
        const QString folder = this->folder();
        const QStringList current = this->patterns();
        const int generation = ++d->generation;
        d->watcher = new QFutureWatcher<QList<git::DiscoveredWorktree>>(this);
        connect(d->watcher, &QFutureWatcher<QList<git::DiscoveredWorktree>>::finished, this,
                [this, generation, folder, watcher = d->watcher] {
                    if (generation == d->generation) {
                        d->preview->clear();
                        const auto found = watcher->result();
                        d->previewTitle->setText(tr("Worktrees found (%1)").arg(static_cast<int>(found.size())));
                        for (const git::DiscoveredWorktree& worktree : found) {
                            auto* item = new QListWidgetItem(worktreeLabel(folder, worktree), d->preview);
                            item->setToolTip(worktree.path);
                        }
                        if (found.isEmpty()) {
                            auto* none = new QListWidgetItem(tr("No worktree found"), d->preview);
                            none->setFlags(Qt::NoItemFlags);
                        }
                    }
                    watcher->deleteLater();
                });
        d->watcher->setFuture(QtConcurrent::run([folder, current] {
            if (!QDir::isAbsolutePath(folder) || !QFileInfo(folder).isDir())
                return QList<git::DiscoveredWorktree>();
            return git::discoverWorktrees(folder, current);
        }));
    });
    connect(d->patternEdit, &QPlainTextEdit::textChanged, this, [this] { d->previewTimer.start(); });
    connect(d->folderEdit, &QLineEdit::textChanged, this, [this] {
        validateFolder();
        d->previewTimer.start();
    });
    applyDialogFrame(this, DialogSizing::Resizable, QStringLiteral("space-config"));
    setMinimumHeight(std::max(minimumHeight(), layout->minimumHeightForWidth(minimumWidth())));
    resize(size().expandedTo(minimumSize()));
    d->previewTimer.start();
}

SpaceConfigDialog::~SpaceConfigDialog() = default;

QString SpaceConfigDialog::folder() const
{
    return QDir::cleanPath(d->folderEdit->text().trimmed());
}

void SpaceConfigDialog::validateFolder()
{
    const QString typed = folder();
    const bool valid = typed == QDir::cleanPath(d->spaceCwd)
        || (QDir::isAbsolutePath(typed) && QFileInfo(typed).isDir());
    d->folderError->setVisible(!valid);
    d->save->setEnabled(valid);
}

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
