#include "app/dialogframe.h"
#include "app/messagedialog.h"
#include "app/namedialog.h"
#include "app/spaceconfigdialog.h"

#include <QCoreApplication>
#include <memory>
#include <QDialog>
#include <QDir>
#include <QPushButton>
#include <QTest>
#include <QTranslator>

#include <cmath>

using namespace belka::app;

namespace {

// Pseudo-idioma: cada texto fica cerca de 40% mais longo, para pegar botão cortado.
class LongerTranslator : public QTranslator {
public:
    QString translate(const char*, const char* sourceText, const char*, int) const override
    {
        if (!sourceText)
            return {};
        const QString source = QString::fromUtf8(sourceText);
        const int extra = static_cast<int>(std::ceil(source.size() * 0.4));
        return source + QStringLiteral(" ") + QString(extra, QChar(u'W'));
    }
};

void showAndSettle(QWidget* widget)
{
    widget->show();
    QVERIFY(QTest::qWaitForWindowExposed(widget));
    QCoreApplication::processEvents();
}

void verifyButtonsFit(QDialog* dialog)
{
    showAndSettle(dialog);
    const auto buttons = dialog->findChildren<QPushButton*>();
    QVERIFY(!buttons.isEmpty());
    bool longText = false;
    for (const QPushButton* button : buttons)
        longText = longText || button->text().endsWith(QLatin1Char('W'));
    QVERIFY2(longText, "nenhum botão recebeu o pseudo-idioma");
    for (const QPushButton* button : buttons) {
        QVERIFY2(button->width() >= button->sizeHint().width(),
                 qPrintable(QStringLiteral("botão \"%1\" corta: largura %2, precisa %3")
                                .arg(button->text())
                                .arg(button->width())
                                .arg(button->sizeHint().width())));
    }
}

}

class TstLayoutSmoke : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void pseudoLanguageIsLonger();
    void confirmDialogButtonsFit();
    void spaceConfigButtonsFit();
    void nameDialogButtonsFit();

private:
    LongerTranslator m_translator;
};

void TstLayoutSmoke::initTestCase()
{
    QCoreApplication::installTranslator(&m_translator);
}

void TstLayoutSmoke::pseudoLanguageIsLonger()
{
    QVERIFY(QCoreApplication::translate("DialogFrame", "Cancel").size() > QStringLiteral("Cancel").size() * 1.4);
}

void TstLayoutSmoke::confirmDialogButtonsFit()
{
    ConfirmRequest request;
    request.title = QStringLiteral("Gravar");
    request.text = QStringLiteral("Gravar as instruções?");
    request.confirmText = QStringLiteral("Confirmar");
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(nullptr, request));
    verifyButtonsFit(dialog.get());
}

void TstLayoutSmoke::spaceConfigButtonsFit()
{
    SpaceConfigDialog dialog(QDir::homePath(), {});
    verifyButtonsFit(&dialog);
}

void TstLayoutSmoke::nameDialogButtonsFit()
{
    NameDialog dialog(QStringLiteral("Rename space"), QStringLiteral("Space"), nullptr);
    verifyButtonsFit(&dialog);
}

QTEST_MAIN(TstLayoutSmoke)
#include "tst_layoutsmoke.moc"
