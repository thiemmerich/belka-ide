#include "app/dialogframe.h"
#include "app/messagedialog.h"
#include "app/newagentdialog.h"
#include "app/newspacedialog.h"
#include "app/spaceconfigdialog.h"

#include <QDialog>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QPair>
#include <QPushButton>
#include <QRegularExpression>
#include <QTest>
#include <QTimer>

#include <memory>

using namespace belka::app;

namespace {

ConfirmRequest closeTerminalRequest()
{
    ConfirmRequest request;
    request.title = QStringLiteral("Fechar terminal");
    request.text = QStringLiteral("O processo será encerrado.");
    request.confirmText = QStringLiteral("Fechar terminal");
    request.tone = DialogTone::Danger;
    return request;
}

ConfirmRequest plainRequest()
{
    ConfirmRequest request;
    request.title = QStringLiteral("Gravar");
    request.text = QStringLiteral("Gravar as instruções?");
    request.confirmText = QStringLiteral("Confirmar");
    return request;
}

void saveSnapshot(QWidget* widget, const QString& path)
{
    widget->show();
    QVERIFY(QTest::qWaitForWindowExposed(widget));
    QVERIFY(widget->grab().save(path));
}

QPushButton* buttonWithText(QDialog* dialog, const QString& text)
{
    for (QPushButton* button : dialog->findChildren<QPushButton*>()) {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

}

class TstMessageDialog : public QObject {
    Q_OBJECT

private slots:
    void dangerDialogUsesPortugueseButtons();
    void dangerDialogDefaultsToCancel();
    void neutralDialogDefaultsToConfirm();
    void buttonsCarryNoSystemIcon();
    void escapeCancels();
    void enterRunsDefaultAction();
    void noticeHasSingleCloseButton();
    void contentDialogFitsItsContent();
    void newSpaceDialogReturnsTrimmedName();
    void footerPutsCancelOnLeft();
    void dialogSnapshots();
    void noSystemMessageBoxesInApp();
};

void TstMessageDialog::dangerDialogUsesPortugueseButtons()
{
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(nullptr, closeTerminalRequest()));
    QCOMPARE(dialog->windowTitle(), QStringLiteral("Fechar terminal"));
    QVERIFY(buttonWithText(dialog.get(), QStringLiteral("Fechar terminal")));
    QVERIFY(buttonWithText(dialog.get(), QStringLiteral("Cancel")));
    QCOMPARE(buttonWithText(dialog.get(), QStringLiteral("Fechar terminal"))->property("tone").toString(),
             QStringLiteral("danger"));
}

void TstMessageDialog::dangerDialogDefaultsToCancel()
{
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(nullptr, closeTerminalRequest()));
    QVERIFY(buttonWithText(dialog.get(), QStringLiteral("Cancel"))->isDefault());
    QVERIFY(!buttonWithText(dialog.get(), QStringLiteral("Fechar terminal"))->isDefault());
}

void TstMessageDialog::neutralDialogDefaultsToConfirm()
{
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(nullptr, plainRequest()));
    QVERIFY(buttonWithText(dialog.get(), QStringLiteral("Confirmar"))->isDefault());
    QVERIFY(!buttonWithText(dialog.get(), QStringLiteral("Cancel"))->isDefault());
}

void TstMessageDialog::buttonsCarryNoSystemIcon()
{
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(nullptr, closeTerminalRequest()));
    for (QPushButton* button : dialog->findChildren<QPushButton*>())
        QVERIFY(button->icon().isNull());

    std::unique_ptr<QDialog> notice(makeConfirmDialog(nullptr, ConfirmRequest{}));
    for (QPushButton* button : notice->findChildren<QPushButton*>())
        QVERIFY(button->icon().isNull());
}

void TstMessageDialog::escapeCancels()
{
    QDialog* raw = makeConfirmDialog(nullptr, closeTerminalRequest());
    QTimer::singleShot(0, raw, [raw] {
        QTest::keyClick(raw, Qt::Key_Escape);
    });
    QCOMPARE(raw->exec(), static_cast<int>(QDialog::Rejected));
    delete raw;
}

void TstMessageDialog::enterRunsDefaultAction()
{
    QDialog* neutral = makeConfirmDialog(nullptr, plainRequest());
    QTimer::singleShot(0, neutral, [neutral] {
        QTest::keyClick(neutral, Qt::Key_Return);
    });
    QCOMPARE(neutral->exec(), static_cast<int>(QDialog::Accepted));
    delete neutral;

    QDialog* danger = makeConfirmDialog(nullptr, closeTerminalRequest());
    QTimer::singleShot(0, danger, [danger] {
        QTest::keyClick(danger, Qt::Key_Return);
    });
    QCOMPARE(danger->exec(), static_cast<int>(QDialog::Rejected));
    delete danger;
}

void TstMessageDialog::noticeHasSingleCloseButton()
{
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(nullptr, [] {
        ConfirmRequest request;
        request.title = QStringLiteral("Quadro Geral");
        request.text = QStringLiteral("Falhou.");
        request.confirmText = QStringLiteral("Fechar");
        request.cancelText.clear();
        request.tone = DialogTone::Warning;
        return request;
    }()));
    QCOMPARE(dialog->findChildren<QPushButton*>().size(), 1);
    QVERIFY(buttonWithText(dialog.get(), QStringLiteral("Fechar"))->isDefault());
}

void TstMessageDialog::contentDialogFitsItsContent()
{
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(nullptr, plainRequest()));
    QCOMPARE(dialog->width(), kDialogWidth);
    QCOMPARE(dialog->height(), dialog->sizeHint().height());
}

void TstMessageDialog::footerPutsCancelOnLeft()
{
    QDialog dialog;
    dialogFooter(&dialog, QStringLiteral("Criar"));
    const QList<QPushButton*> buttons = dialog.findChildren<QPushButton*>();
    QCOMPARE(buttons.size(), 2);
    QCOMPARE(buttons.at(0)->text(), QStringLiteral("Cancel"));
    QCOMPARE(buttons.at(1)->text(), QStringLiteral("Criar"));
    QVERIFY(buttons.at(1)->isDefault());
}

void TstMessageDialog::newSpaceDialogReturnsTrimmedName()
{
    NewSpaceDialog dialog(QStringLiteral("/tmp"));
    dialog.findChild<QLineEdit*>()->setText(QStringLiteral("  demo  "));
    QCOMPARE(dialog.spaceName(), QStringLiteral("demo"));
    QCOMPARE(dialog.folder(), QStringLiteral("/tmp"));
    QCOMPARE(dialog.width(), kDialogWidth);
}

void TstMessageDialog::dialogSnapshots()
{
    const QString dir = qEnvironmentVariable("BELKA_SNAPSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("defina BELKA_SNAPSHOT_DIR para gerar os PNGs dos diálogos de pop-up");

    ConfirmRequest instructions;
    instructions.title = QStringLiteral("Instruções para os agentes");
    instructions.text = QStringLiteral("Gravar as instruções da Belka em ~/AGENTS.md?");
    instructions.informative = QStringLiteral("Só o trecho entre os marcadores da Belka muda. O resto do arquivo fica como está.");
    instructions.detail = QStringLiteral("<!-- belka:start -->\nUse a Belka para revisar o diff.\n<!-- belka:end -->");
    instructions.confirmText = QStringLiteral("Confirmar");
    instructions.tone = DialogTone::Warning;

    ConfirmRequest outdated;
    outdated.title = QStringLiteral("Servidor desatualizado");
    outdated.text = QStringLiteral("O belka-server em execução é de uma versão anterior. Reinicie o servidor para usar as novidades.");
    outdated.informative = QStringLiteral("Reiniciar encerra os terminais abertos; os agentes podem ser retomados depois.");
    outdated.confirmText = QStringLiteral("Reiniciar servidor");
    outdated.cancelText = QStringLiteral("Agora não");
    outdated.tone = DialogTone::Warning;

    const QList<QPair<QString, ConfirmRequest>> cases = {
        {QStringLiteral("173-fechar-terminal.png"), closeTerminalRequest()},
        {QStringLiteral("173-instrucoes.png"), instructions},
        {QStringLiteral("173-servidor-desatualizado.png"), outdated},
    };
    for (const auto& [file, request] : cases) {
        std::unique_ptr<QDialog> dialog(makeConfirmDialog(nullptr, request));
        saveSnapshot(dialog.get(), QDir(dir).filePath(file));
    }

    NewAgentDialog terminal(QDir::homePath(), nullptr, true);
    saveSnapshot(&terminal, QDir(dir).filePath(QStringLiteral("173-novo-terminal.png")));

    NewSpaceDialog space(QDir::homePath());
    saveSnapshot(&space, QDir(dir).filePath(QStringLiteral("173-novo-space.png")));

    SpaceConfigDialog config(QDir::homePath(), {});
    saveSnapshot(&config, QDir(dir).filePath(QStringLiteral("173-configurar-space.png")));
}

void TstMessageDialog::noSystemMessageBoxesInApp()
{
    const QDir sources(QStringLiteral(BELKA_SOURCE_DIR "/src/app"));
    QVERIFY(sources.exists());
    const QStringList files = sources.entryList({QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files);
    QVERIFY(!files.isEmpty());
    const QRegularExpression forbidden(QStringLiteral("\\bQ(MessageBox|InputDialog)\\b"));
    for (const QString& name : files) {
        QFile file(sources.filePath(name));
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY2(!forbidden.match(text).hasMatch(), qPrintable(name + " usa QMessageBox ou QInputDialog"));
    }
}

QTEST_MAIN(TstMessageDialog)
#include "tst_messagedialog.moc"
