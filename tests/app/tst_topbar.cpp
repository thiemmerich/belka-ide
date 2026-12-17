#include "app/frameless.h"
#include "app/topbar.h"

#include <QCoreApplication>
#include <QCursor>
#include <QLabel>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>
#include <QWidget>

using belka::app::FramelessResizer;
using belka::app::TopBar;

namespace {

QToolButton* buttonWithToolTip(TopBar& bar, const QString& toolTip)
{
    for (QToolButton* button : bar.findChildren<QToolButton*>()) {
        if (button->toolTip() == toolTip) {
            return button;
        }
    }
    return nullptr;
}

QToolButton* buttonWithText(TopBar& bar, const QString& fragment)
{
    for (QToolButton* button : bar.findChildren<QToolButton*>()) {
        if (button->text().contains(fragment)) {
            return button;
        }
    }
    return nullptr;
}

QLabel* labelWithText(TopBar& bar, const QString& text)
{
    for (QLabel* label : bar.findChildren<QLabel*>()) {
        if (label->text() == text) {
            return label;
        }
    }
    return nullptr;
}

void sendMouseMove(QWidget* target, const QPoint& localPos)
{
    const QPointF local(localPos);
    const QPointF global(target->mapToGlobal(localPos));
    QMouseEvent event(QEvent::MouseMove, local, global, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &event);
}

}

class TstTopBar : public QObject {
    Q_OBJECT

private slots:
    void countersShowNumbers();
    void closeButtonEmitsCloseRequested();
    void maximizeButtonEmitsMaximizeToggled();
    void branchIsHiddenWhenEmpty();
    void serverNoticeShowsOnlyWhenSet();
    void serverNoticeIgnoresClicksWhileBusy();
    void appButtonUsesLargeLogo();
    void resizerLeavesCursorAloneInCenter();
    void resizerShowsResizeCursorOnEdge();
    void resizerSurvivesDestruction();
    void grabForReview();
};

void TstTopBar::serverNoticeShowsOnlyWhenSet()
{
    TopBar bar;
    QToolButton* notice = bar.findChild<QToolButton*>(QStringLiteral("ServerNotice"));
    QVERIFY(notice);
    QVERIFY(notice->isHidden());

    bar.setServerNotice(QStringLiteral("Servidor 0.1.1 · reiniciar para 0.2.0"));
    QVERIFY(!notice->isHidden());
    QCOMPARE(notice->text(), QStringLiteral("Servidor 0.1.1 · reiniciar para 0.2.0"));

    bar.setServerNotice(QString());
    QVERIFY(notice->isHidden());
}

void TstTopBar::serverNoticeIgnoresClicksWhileBusy()
{
    TopBar bar;
    QToolButton* notice = bar.findChild<QToolButton*>(QStringLiteral("ServerNotice"));
    QVERIFY(notice);
    QSignalSpy clicks(&bar, &TopBar::serverNoticeClicked);

    bar.setServerNotice(QStringLiteral("Reiniciando servidor…"), true);
    QVERIFY(!notice->isHidden());
    notice->click();
    QCOMPARE(clicks.count(), 0);

    bar.setServerNotice(QStringLiteral("Servidor 0.1.1 · reiniciar para 0.2.0"));
    notice->click();
    QCOMPARE(clicks.count(), 1);
}

void TstTopBar::countersShowNumbers()
{
    TopBar bar;
    bar.setCounts(2, 1, 0);

    QVERIFY(buttonWithText(bar, QStringLiteral("working"))->text().contains(QLatin1Char('2')));
    QVERIFY(buttonWithText(bar, QStringLiteral("blocked"))->text().contains(QLatin1Char('1')));
    QVERIFY(buttonWithText(bar, QStringLiteral("done"))->text().contains(QLatin1Char('0')));
    QCOMPARE(buttonWithText(bar, QStringLiteral("blocked"))->text(), QStringLiteral("1 blocked"));
}

void TstTopBar::closeButtonEmitsCloseRequested()
{
    TopBar bar;
    QSignalSpy spy(&bar, &TopBar::closeRequested);

    QToolButton* close = buttonWithToolTip(bar, QStringLiteral("Close"));
    QVERIFY(close != nullptr);
    close->click();

    QCOMPARE(spy.count(), 1);
}

void TstTopBar::maximizeButtonEmitsMaximizeToggled()
{
    TopBar bar;
    QSignalSpy spy(&bar, &TopBar::maximizeToggled);

    QToolButton* maximize = buttonWithToolTip(bar, QStringLiteral("Maximize"));
    QVERIFY(maximize != nullptr);
    maximize->click();

    QCOMPARE(spy.count(), 1);
}

void TstTopBar::branchIsHiddenWhenEmpty()
{
    TopBar bar;
    bar.setBranch(QStringLiteral("main"));
    QLabel* branch = labelWithText(bar, QStringLiteral("main"));
    QVERIFY(branch != nullptr);
    QVERIFY(!branch->isHidden());

    bar.setBranch(QString());
    QVERIFY(branch->isHidden());
}

void TstTopBar::appButtonUsesLargeLogo()
{
    TopBar bar;
    QToolButton* app = buttonWithToolTip(bar, QStringLiteral("About Belka IDE"));
    QVERIFY(app != nullptr);
    QCOMPARE(app->iconSize(), QSize(28, 28));
}

void TstTopBar::resizerLeavesCursorAloneInCenter()
{
    QWidget window;
    window.resize(400, 300);
    FramelessResizer resizer(&window);

    window.unsetCursor();
    sendMouseMove(&window, QPoint(200, 150));

    QCOMPARE(window.cursor().shape(), Qt::ArrowCursor);
}

void TstTopBar::resizerShowsResizeCursorOnEdge()
{
    QWidget window;
    window.resize(400, 300);
    FramelessResizer resizer(&window);

    sendMouseMove(&window, QPoint(1, 150));

    QCOMPARE(window.cursor().shape(), Qt::SizeHorCursor);
}

void TstTopBar::resizerSurvivesDestruction()
{
    QWidget window;
    window.resize(400, 300);
    {
        FramelessResizer resizer(&window);
    }
    sendMouseMove(&window, QPoint(1, 150));
    sendMouseMove(&window, QPoint(200, 150));
}

void TstTopBar::grabForReview()
{
    const QByteArray target = qgetenv("BELKA_TOPBAR_SHOT");
    if (target.isEmpty()) {
        QSKIP("BELKA_TOPBAR_SHOT nao definido: a captura de conferencia visual e opcional");
    }

    TopBar bar;
    bar.resize(1400, 40);
    bar.setSpaceName(QStringLiteral("demo-app"));
    bar.setBranch(QStringLiteral("feat/login"));
    bar.setCounts(2, 1, 3);
    bar.show();
    QVERIFY(bar.grab().save(QString::fromUtf8(target)));
}

QTEST_MAIN(TstTopBar)
#include "tst_topbar.moc"
