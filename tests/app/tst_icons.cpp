#include "app/icons.h"
#include "app/toolrail.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>

using belka::app::ToolRail;
using belka::app::icons::Icon;

class TstIcons : public QObject {
    Q_OBJECT

private slots:
    void everyIconRenders();
    void logoRenders();
    void appIconHasSizes();
    void railKeepsCurrentWithoutSignal();
    void railClickEmitsSelection();
    void railSnapshotForReview();
};

void TstIcons::everyIconRenders()
{
    QVERIFY(QFile::exists(QStringLiteral(":/belka/icons/terminal.svg")));
    const Icon all[] = {
        Icon::Terminal,        Icon::GitCompare,      Icon::Message,        Icon::ChevronDown,
        Icon::Branch,          Icon::Search,          Icon::ArrowUp,        Icon::ArrowDown,
        Icon::ArrowLeft,       Icon::ArrowRight,      Icon::Check,          Icon::SidebarCollapse,
        Icon::SidebarExpand,   Icon::WindowMinimize,  Icon::WindowMaximize, Icon::WindowRestore,
        Icon::WindowClose,     Icon::Trash,
    };
    for (const Icon which : all) {
        const QIcon icon = belka::app::icons::icon(which, Qt::white, 18);
        QVERIFY(!icon.isNull());
        QVERIFY(!icon.availableSizes().isEmpty());
    }
}

void TstIcons::logoRenders()
{
    QVERIFY(!belka::app::icons::logoClassico(64).isNull());
    QVERIFY(!belka::app::icons::logoOrbita(64).isNull());
}

void TstIcons::appIconHasSizes()
{
    const QIcon app = belka::app::icons::appIcon();
    QVERIFY(!app.isNull());
    QVERIFY(!app.availableSizes().isEmpty());
}

void TstIcons::railKeepsCurrentWithoutSignal()
{
    ToolRail rail;
    QSignalSpy spy(&rail, &ToolRail::toolSelected);

    rail.setCurrent(ToolRail::Tool::Git);
    QCOMPARE(rail.current(), ToolRail::Tool::Git);
    QCOMPARE(spy.count(), 0);
}

void TstIcons::railClickEmitsSelection()
{
    ToolRail rail;
    QSignalSpy spy(&rail, &ToolRail::toolSelected);

    QToolButton* activity = nullptr;
    for (QToolButton* button : rail.findChildren<QToolButton*>()) {
        if (button->toolTip() == QStringLiteral("Activity"))
            activity = button;
    }
    QVERIFY(activity != nullptr);

    rail.show();
    QTest::mouseClick(activity, Qt::LeftButton);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(rail.current(), ToolRail::Tool::Activity);
}

void TstIcons::railSnapshotForReview()
{
    const QString dir = qEnvironmentVariable("BELKA_SHOT_DIR");
    if (dir.isEmpty() || !QDir(dir).exists())
        QSKIP("defina BELKA_SHOT_DIR para gerar a imagem");

    ToolRail rail;
    rail.resize(48, 300);
    rail.setBadge(ToolRail::Tool::Console, 2, QColor("#E5A23B"));
    rail.show();
    QVERIFY(rail.grab().save(dir + QStringLiteral("/12-rail.png")));
}

QTEST_MAIN(TstIcons)
#include "tst_icons.moc"
