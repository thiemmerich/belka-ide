#include "app/spaceconfigdialog.h"

#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QFileInfo>
#include <QListWidget>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using belka::app::SpaceConfigDialog;

namespace {

void runGit(const QString& dir, const QStringList& args)
{
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start(QStringLiteral("git"), QStringList {QStringLiteral("-c"), QStringLiteral("user.name=Test"),
                                                  QStringLiteral("-c"), QStringLiteral("user.email=test@example.com"),
                                                  QStringLiteral("-c"), QStringLiteral("commit.gpgsign=false")}
                                         + args);
    QVERIFY(git.waitForStarted());
    QVERIFY(git.waitForFinished());
    QCOMPARE(git.exitCode(), 0);
}

void makeBaseWithWorktree(const QString& base, const QString& worktree)
{
    QDir().mkpath(base);
    runGit(base, {QStringLiteral("init"), QStringLiteral("-q")});
    runGit(base, {QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("--allow-empty"),
                  QStringLiteral("-m"), QStringLiteral("init")});
    QDir().mkpath(QFileInfo(worktree).dir().absolutePath());
    runGit(base, {QStringLiteral("worktree"), QStringLiteral("add"), QStringLiteral("-q"), QStringLiteral("-b"),
                  QStringLiteral("feat"), worktree});
}

}

class TstSpaceConfigDialog : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;

private slots:
    void initTestCase();
    void patternsAreTrimmedAndBlankLinesDropped();
    void previewListsLinkedWorktreesOfPatterns();
    void saveFollowsTheTypedFolder();
    void previewFollowsTheTypedFolder();
};

void TstSpaceConfigDialog::initTestCase()
{
    QVERIFY(m_dir.isValid());
}

void TstSpaceConfigDialog::patternsAreTrimmedAndBlankLinesDropped()
{
    SpaceConfigDialog dialog(m_dir.path(), {QStringLiteral(" outra/* "), QString(), QStringLiteral("x/*")});
    QCOMPARE(dialog.patterns(), (QStringList {QStringLiteral("outra/*"), QStringLiteral("x/*")}));
}

void TstSpaceConfigDialog::previewListsLinkedWorktreesOfPatterns()
{
    const QString space = m_dir.path() + QStringLiteral("/preview");
    makeBaseWithWorktree(space + QStringLiteral("/Base"), space + QStringLiteral("/outra/Pacote"));
    SpaceConfigDialog dialog(space, {QStringLiteral("outra/*")});
    auto* preview = dialog.findChild<QListWidget*>();
    QVERIFY(preview != nullptr);
    QTRY_VERIFY(preview->count() == 1 && preview->item(0)->text().startsWith(QStringLiteral("outra/Pacote")));
    QVERIFY(preview->item(0)->text().contains(QStringLiteral("feat")));
}

void TstSpaceConfigDialog::saveFollowsTheTypedFolder()
{
    const QString other = m_dir.path() + QStringLiteral("/other");
    QVERIFY(QDir().mkpath(other));
    SpaceConfigDialog dialog(m_dir.path() + QStringLiteral("/gone"), {});
    auto* edit = dialog.findChild<QLineEdit*>(QStringLiteral("spaceFolderEdit"));
    auto* error = dialog.findChild<QLabel*>(QStringLiteral("spaceFolderError"));
    auto* save = dialog.findChild<QPushButton*>(QStringLiteral("primary"));
    QVERIFY(edit && error && save);
    QVERIFY(save->isEnabled());
    QVERIFY(error->isHidden());

    edit->setText(m_dir.path() + QStringLiteral("/nowhere"));
    QVERIFY(!save->isEnabled());
    QVERIFY(!error->isHidden());

    edit->setText(QStringLiteral("relative"));
    QVERIFY(!save->isEnabled());

    edit->setText(QStringLiteral("  ") + other + QStringLiteral("/ "));
    QVERIFY(save->isEnabled());
    QVERIFY(error->isHidden());
    QCOMPARE(dialog.folder(), other);
}

void TstSpaceConfigDialog::previewFollowsTheTypedFolder()
{
    const QString space = m_dir.path() + QStringLiteral("/typed");
    makeBaseWithWorktree(space + QStringLiteral("/Base"), space + QStringLiteral("/outra/Pacote"));
    SpaceConfigDialog dialog(m_dir.path(), {QStringLiteral("outra/*")});
    dialog.findChild<QLineEdit*>(QStringLiteral("spaceFolderEdit"))->setText(space);
    auto* preview = dialog.findChild<QListWidget*>();
    QTRY_VERIFY(preview->count() == 1 && preview->item(0)->text().startsWith(QStringLiteral("outra/Pacote")));
    bool helpUpdated = false;
    for (const QLabel* label : dialog.findChildren<QLabel*>())
        helpUpdated = helpUpdated || label->text().contains(QStringLiteral("../typed-wt/"));
    QVERIFY(helpUpdated);
}

QTEST_MAIN(TstSpaceConfigDialog)
#include "tst_spaceconfigdialog.moc"
