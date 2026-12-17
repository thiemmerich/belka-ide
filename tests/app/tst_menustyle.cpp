#include "app/menustyle.h"
#include "theme/theme.h"

#include <QMenu>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

namespace theme = belka::theme;
using belka::app::applyMenuStyle;

class TstMenuStyle : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void menuGetsDarkStyleSheet();
    void selectionFollowsAccent();
    void comboStyleSheetFollowsAccent();

private:
    QTemporaryDir m_dir;
};

void TstMenuStyle::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
}

void TstMenuStyle::cleanupTestCase()
{
    theme::setAccent(theme::Accent::Yellow);
}

void TstMenuStyle::menuGetsDarkStyleSheet()
{
    QMenu menu;
    applyMenuStyle(&menu);
    QVERIFY(!menu.styleSheet().isEmpty());
    QVERIFY(menu.styleSheet().contains(QStringLiteral("#2B2D30")));
    QCOMPARE(menu.palette().color(QPalette::Text), QColor(0xDF, 0xE1, 0xE5));
}

void TstMenuStyle::selectionFollowsAccent()
{
    theme::setAccent(theme::Accent::Blue);
    QMenu menu;
    applyMenuStyle(&menu);
    QVERIFY(menu.styleSheet().contains(theme::css(theme::accentSoft())));
    QVERIFY(menu.styleSheet().contains(QStringLiteral("rgba(53, 116, 240")));
    QVERIFY(!menu.styleSheet().contains(QStringLiteral("#2A4371")));
}

void TstMenuStyle::comboStyleSheetFollowsAccent()
{
    theme::setAccent(theme::Accent::Orange);
    const QString sheet = belka::app::comboStyleSheet();
    QVERIFY(sheet.contains(QStringLiteral("QComboBox QAbstractItemView")));
    QVERIFY(sheet.contains(QStringLiteral("selection-background-color: ") + theme::accent().name()));
    QVERIFY(!sheet.contains(QStringLiteral("%1")));
    theme::setAccent(theme::Accent::Yellow);
}

QTEST_MAIN(TstMenuStyle)
#include "tst_menustyle.moc"
