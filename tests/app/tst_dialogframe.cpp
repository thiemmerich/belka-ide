#include "app/dialogframe.h"
#include "app/namedialog.h"
#include "app/newagentdialog.h"
#include "app/spaceconfigdialog.h"

#include "theme/theme.h"
#include "../app/comboprobe.h"

#include <QComboBox>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

using namespace belka::app;
namespace theme = belka::theme;

class TstDialogFrame : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void contentDialogIsWideAsStandard();
    void nameDialogIsWideAsStandard();
    void nameDialogReturnsTrimmedName();
    void resizableDialogStartsAtStandardSize();
    void resizableDialogRemembersSize();
    void dialogComboIsDark();

private:
    QTemporaryDir m_dir;
};

void TstDialogFrame::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
}

void TstDialogFrame::init()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.clear();
}

void TstDialogFrame::contentDialogIsWideAsStandard()
{
    NewAgentDialog dialog(QDir::homePath());
    QCOMPARE(dialog.width(), kDialogWidth);
    QCOMPARE(dialog.height(), dialog.sizeHint().height());
}

void TstDialogFrame::nameDialogIsWideAsStandard()
{
    NameDialog dialog(QStringLiteral("Renomear space"), QStringLiteral("Atual"));
    QCOMPARE(dialog.width(), kDialogWidth);
    QCOMPARE(dialog.height(), dialog.sizeHint().height());
}

void TstDialogFrame::nameDialogReturnsTrimmedName()
{
    NameDialog dialog(QStringLiteral("Renomear agente"), QStringLiteral("  nome  "));
    QCOMPARE(dialog.name(), QStringLiteral("nome"));
}

void TstDialogFrame::resizableDialogStartsAtStandardSize()
{
    SpaceConfigDialog dialog(QDir::homePath(), {});
    QCOMPARE(dialog.width(), kDialogWidth);
    QCOMPARE(dialog.height(), kDialogHeight);
}

void TstDialogFrame::resizableDialogRemembersSize()
{
    {
        SpaceConfigDialog dialog(QDir::homePath(), {});
        dialog.resize(720, 520);
        dialog.done(QDialog::Rejected);
    }
    SpaceConfigDialog reopened(QDir::homePath(), {});
    QCOMPARE(reopened.width(), 720);
    QCOMPARE(reopened.height(), 520);
}

void TstDialogFrame::dialogComboIsDark()
{
    theme::setAccent(theme::Accent::Yellow);
    NewAgentDialog dialog(QDir::homePath());
    dialog.resize(640, 480);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* box = dialog.findChild<QComboBox*>();
    QVERIFY(box);
    QVERIFY(box->count() >= 2);
    QVERIFY(box->isVisible());
    box->setCurrentIndex(0);
    QVERIFY(nearColor(comboFieldColor(box), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(box, 1), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(box, 0), theme::accent()));
}

QTEST_MAIN(TstDialogFrame)
#include "tst_dialogframe.moc"
