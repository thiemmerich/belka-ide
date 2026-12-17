#include "theme/theme.h"
#include "app/toolrail.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

using belka::app::ToolRail;
namespace theme = belka::theme;

class TstFontSize : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void defaultIsSmall();
    void largeScalesFontsAndEmitsOnce();
    void settingsButtonSelectsSettingsTool();

private:
    QTemporaryDir m_dir;
};

void TstFontSize::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
}

void TstFontSize::defaultIsSmall()
{
    QCOMPARE(theme::fontSize(), theme::FontSize::Small);
    QCOMPARE(theme::fontScale(), 1.0);
    QCOMPARE(theme::px(10), 10);
}

void TstFontSize::largeScalesFontsAndEmitsOnce()
{
    QSignalSpy spy(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged);

    theme::setFontSize(theme::FontSize::Large);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(theme::fontSize(), theme::FontSize::Large);
    QCOMPARE(theme::fontScale(), 1.3);
    QCOMPARE(theme::px(10), 13);
    QCOMPARE(theme::monoFont(10).pointSize(), 13);
    QCOMPARE(theme::uiFont(10).pointSize(), 13);

    theme::setFontSize(theme::FontSize::Large);
    QCOMPARE(spy.count(), 1);

    theme::setFontSize(theme::FontSize::Small);
}

void TstFontSize::settingsButtonSelectsSettingsTool()
{
    ToolRail rail;
    QToolButton* settings = nullptr;
    for (auto* button : rail.findChildren<QToolButton*>()) {
        if (button->toolTip() == QStringLiteral("Settings")) {
            settings = button;
            break;
        }
    }
    QVERIFY(settings != nullptr);
    QVERIFY(settings->isCheckable());

    int selections = 0;
    ToolRail::Tool selected = ToolRail::Tool::Console;
    QObject::connect(&rail, &ToolRail::toolSelected, &rail, [&](ToolRail::Tool tool) {
        ++selections;
        selected = tool;
    });
    QTest::mouseClick(settings, Qt::LeftButton);
    QCOMPARE(selections, 1);
    QCOMPARE(selected, ToolRail::Tool::Settings);
    QVERIFY(settings->isChecked());
}

QTEST_MAIN(TstFontSize)
#include "tst_fontsize.moc"
