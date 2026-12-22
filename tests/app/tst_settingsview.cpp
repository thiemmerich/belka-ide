#include "app/agentinstructions.h"
#include "app/language.h"
#include "app/island.h"
#include "app/mainwindow.h"
#include "app/mcpsetup.h"
#include "app/settingsview.h"
#include "backend/agentbackend.h"
#include "theme/theme.h"
#include "../app/comboprobe.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFontMetrics>
#include <QFrame>
#include <QLabel>
#include <QTimer>
#include <QListWidget>
#include <QPair>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSignalSpy>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTranslator>

#include <memory>

namespace app = belka::app;
namespace backend = belka::backend;
namespace theme = belka::theme;

namespace {

class FakeBelkaBackend : public backend::AgentBackend {
public:
    using backend::AgentBackend::AgentBackend;

    QString name() const override { return QStringLiteral("belka"); }
    void start() override {}
    bool isConnected() const override { return m_connected; }
    const belka::model::Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }

    void createSpace(const QString&, const QString&, backend::Done done) override { done(false, {}, {}); }
    void renameSpace(const QString&, const QString&, backend::Done done) override { done(false, {}, {}); }
    void createTerminal(const QString&, const QString&, const QString&, const QString&, backend::Done done) override
    {
        done(false, {}, {});
    }
    void renameTerminal(const QString&, const QString&, backend::Done done) override { done(false, {}, {}); }
    void prompt(const QString&, const QString&, backend::Done done) override { done(false, {}, {}); }

    void setConnected(bool connected)
    {
        m_connected = connected;
        emit connectedChanged(connected);
    }

    void setConnectedSilently(bool connected) { m_connected = connected; }

private:
    bool m_connected = false;
    belka::model::Snapshot m_snapshot;
};

QPushButton* buttonWithText(QWidget* parent, const QString& text)
{
    for (QPushButton* button : parent->findChildren<QPushButton*>()) {
        if (button->text() == text) {
            return button;
        }
    }
    return nullptr;
}

QLabel* labelWithText(QWidget* parent, const QString& text)
{
    for (QLabel* label : parent->findChildren<QLabel*>()) {
        if (label->text() == text) {
            return label;
        }
    }
    return nullptr;
}

QCheckBox* checkBoxWithText(QWidget* parent, const QString& text)
{
    for (QCheckBox* box : parent->findChildren<QCheckBox*>()) {
        if (box->text() == text) {
            return box;
        }
    }
    return nullptr;
}

const QString kImportText = QStringLiteral("Import from herdr…");
const QString kSplashText = QStringLiteral("Show splash screen");

}

class TstSettingsView : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void splashBoxIsOnByDefaultAndStoresChoice();
    void importButtonAppearsOnlyWithBelkaBackend();
    void importButtonFollowsBackendConnection();
    void sectionsListShowsThreeSections();
    void lastSectionIsRemembered();
    void escapeRequestsBack();
    void showReloadsServerStatus();
    void showSectionSelectsRow();
    void instructionsInstallAndRemoveKeepRestOfFile();
    void instructionsOutdatedBlockIsReplaced();
    void instructionsSpaceTargetFollowsSpaceFolder();
    void instructionsSpaceTargetIsStoredByKind();
    void instructionsTargetComboIsDark();
    void usesTwoIslands();
    void rightTitleFollowsSection();
    void narrowWindowUsesOneColumn();
    void wideWindowUsesTwoColumns();
    void fontSizeScalesLayout();
    void fontSizeGrowsItemsAndLabels();
    void loneCardSpansFullWidth();
    void commandBlockDoesNotWrap();
    void screenshotsWhenRequested();
    void screenshotsFontSizes();
    void choiceButtonsFitTheirTextInAllSizes();
    void screenshotsPortugueseLarge();

private:
    QTemporaryDir m_dir;
};

namespace {

void confirmNextDialog()
{
    QTimer::singleShot(0, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->findChild<QPushButton*>(QStringLiteral("primary"))->click();
    });
}

struct PortugueseScope {
    PortugueseScope()
        : m_before(QCoreApplication::instance()->findChildren<QTranslator*>())
    {
        app::language::install(QCoreApplication::instance(), QStringLiteral("pt_BR"));
        for (QTranslator* translator : QCoreApplication::instance()->findChildren<QTranslator*>()) {
            if (!m_before.contains(translator))
                m_installed.append(translator);
        }
    }
    ~PortugueseScope()
    {
        for (QTranslator* translator : m_installed) {
            QCoreApplication::removeTranslator(translator);
            delete translator;
        }
    }

private:
    QList<QTranslator*> m_before;
    QList<QTranslator*> m_installed;
};

void verifyChoiceButtonsFit(app::SettingsView& view)
{
    const int padding = 2 * theme::px(12);
    for (QPushButton* button : view.findChildren<QPushButton*>()) {
        const QString kind = button->property("kind").toString();
        const bool choice = kind == QLatin1String("segment") || kind == QLatin1String("swatch");
        if (!choice || !button->isVisibleTo(&view))
            continue;
        QVERIFY2(button->width() >= button->sizeHint().width(),
                 qPrintable(QStringLiteral("\"%1\" corta: largura %2, precisa %3")
                                .arg(button->text())
                                .arg(button->width())
                                .arg(button->sizeHint().width())));
        if (kind == QLatin1String("segment")) {
            const int textWidth = QFontMetrics(button->font()).horizontalAdvance(button->text());
            QVERIFY2(textWidth <= button->width() - padding,
                     qPrintable(QStringLiteral("texto \"%1\" corta: texto %2, espaço %3")
                                    .arg(button->text())
                                    .arg(textWidth)
                                    .arg(button->width() - padding)));
        }
    }
}

void verifySectionsFit()
{
    FakeBelkaBackend belka;
    app::SettingsView view(&belka, nullptr);
    view.resize(1280, 800);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto* sections = view.findChild<QListWidget*>(QStringLiteral("settingsSections"));
    QVERIFY(sections && sections->count() > 0);
    for (int row = 0; row < sections->count(); ++row) {
        view.showSection(row);
        QCoreApplication::processEvents();
        verifyChoiceButtonsFit(view);
    }
}

}

void TstSettingsView::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
}

void TstSettingsView::init()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.clear();
}

void TstSettingsView::splashBoxIsOnByDefaultAndStoresChoice()
{
    app::SettingsView dialog(nullptr);
    QCheckBox* box = checkBoxWithText(&dialog, kSplashText);
    QVERIFY(box);
    QVERIFY(box->isChecked());

    box->setChecked(false);
    QSettings raw(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    QCOMPARE(raw.value(QStringLiteral("appearance/splash")).toBool(), false);

    box->setChecked(true);
    QCOMPARE(raw.value(QStringLiteral("appearance/splash")).toBool(), true);
}

void TstSettingsView::importButtonAppearsOnlyWithBelkaBackend()
{
    app::SettingsView withoutBackend(nullptr);
    QPushButton* absent = buttonWithText(&withoutBackend, kImportText);
    QVERIFY(absent);
    QVERIFY(absent->isHidden());

    FakeBelkaBackend belka;
    app::SettingsView withBackend(&belka, nullptr);
    QPushButton* shown = buttonWithText(&withBackend, kImportText);
    QVERIFY(shown);
#ifdef Q_OS_WIN
    QVERIFY(shown->isHidden());
#else
    QVERIFY(!shown->isHidden());
#endif
}

void TstSettingsView::importButtonFollowsBackendConnection()
{
    FakeBelkaBackend belka;
    app::SettingsView dialog(&belka, nullptr);
    QPushButton* button = buttonWithText(&dialog, kImportText);
    QVERIFY(button);
    QVERIFY(!button->isEnabled());

    belka.setConnected(true);
    QVERIFY(button->isEnabled());

    belka.setConnected(false);
    QVERIFY(!button->isEnabled());
}

void TstSettingsView::sectionsListShowsThreeSections()
{
    app::SettingsView dialog(nullptr);
    QListWidget* sections = dialog.findChild<QListWidget*>();
    QVERIFY(sections);
    QCOMPARE(sections->count(), 3);
    QCOMPARE(sections->item(0)->text(), QStringLiteral("Appearance"));
    QCOMPARE(sections->item(1)->text(), QStringLiteral("Terminal server"));
    QCOMPARE(sections->item(2)->text(), QStringLiteral("Agents and MCP"));
}

void TstSettingsView::lastSectionIsRemembered()
{
    {
        app::SettingsView dialog(nullptr);
        dialog.findChild<QListWidget*>()->setCurrentRow(2);
    }
    app::SettingsView reopened(nullptr);
    QCOMPARE(reopened.findChild<QListWidget*>()->currentRow(), 2);
}

void TstSettingsView::escapeRequestsBack()
{
    app::SettingsView view(nullptr);
    view.resize(900, 600);
    view.show();
    QVERIFY(QTest::qWaitForWindowActive(&view));

    QSignalSpy back(&view, &app::SettingsView::backRequested);
    QTest::keyClick(&view, Qt::Key_Escape);
    QCOMPARE(back.count(), 1);
}

void TstSettingsView::showReloadsServerStatus()
{
    FakeBelkaBackend belka;
    app::SettingsView view(&belka, nullptr);
    QLabel* status = labelWithText(&view, QStringLiteral("Belka server: disconnected"));
    QVERIFY(status);

    belka.setConnectedSilently(true);
    view.show();
    QCOMPARE(status->text(), QStringLiteral("Belka server: connected"));
}

void TstSettingsView::showSectionSelectsRow()
{
    app::SettingsView view(nullptr);
    view.showSection(1);
    QCOMPARE(view.findChild<QListWidget*>()->currentRow(), 1);
    view.showSection(99);
    QCOMPARE(view.findChild<QListWidget*>()->currentRow(), 2);
}

void TstSettingsView::usesTwoIslands()
{
    app::SettingsView view(nullptr);
    QCOMPARE(view.findChildren<app::Island*>().size(), 2);
}

void TstSettingsView::rightTitleFollowsSection()
{
    app::SettingsView view(nullptr);
    const auto rightTitle = [&view] {
        for (QLabel* label : view.findChildren<QLabel*>(QStringLiteral("islandTitle"))) {
            if (label->text() != QStringLiteral("Settings"))
                return label->text();
        }
        return QString();
    };
    view.showSection(0);
    QCOMPARE(rightTitle(), QStringLiteral("Appearance"));
    view.showSection(1);
    QCOMPARE(rightTitle(), QStringLiteral("Terminal server"));
    view.showSection(2);
    QCOMPARE(rightTitle(), QStringLiteral("Agents and MCP"));
}

void TstSettingsView::narrowWindowUsesOneColumn()
{
    app::SettingsView view(nullptr);
    view.resize(1000, 800);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.showSection(0);
    QTest::qWait(20);
    QWidget* fontCard = labelWithText(&view, QStringLiteral("Font size"))->parentWidget();
    QWidget* splashCard = checkBoxWithText(&view, kSplashText)->parentWidget();
    QCOMPARE(splashCard->x(), fontCard->x());
    QVERIFY(splashCard->y() > fontCard->y());

    view.showSection(2);
    QTest::qWait(20);
    QWidget* statusCard = labelWithText(&view, QStringLiteral("Belka server: disconnected"))->parentWidget();
    QWidget* instructionsCard = labelWithText(&view, QStringLiteral("Agent instructions"))->parentWidget();
    QCOMPARE(instructionsCard->width(), statusCard->width());
}

void TstSettingsView::wideWindowUsesTwoColumns()
{
    app::SettingsView view(nullptr);
    view.resize(1600, 900);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.showSection(0);
    QTest::qWait(20);
    QWidget* fontCard = labelWithText(&view, QStringLiteral("Font size"))->parentWidget();
    QWidget* splashCard = checkBoxWithText(&view, kSplashText)->parentWidget();
    QCOMPARE(splashCard->y(), fontCard->y());
    QVERIFY(splashCard->x() > fontCard->x());

    view.showSection(2);
    QTest::qWait(20);
    QWidget* statusCard = labelWithText(&view, QStringLiteral("Belka server: disconnected"))->parentWidget();
    QWidget* instructionsCard = labelWithText(&view, QStringLiteral("Agent instructions"))->parentWidget();
    QCOMPARE(instructionsCard->width(), statusCard->width());
    QVERIFY(statusCard->width() > view.width() / 2);
}

void TstSettingsView::loneCardSpansFullWidth()
{
    app::SettingsView view(nullptr);
    view.resize(1600, 900);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.showSection(1);
    QTest::qWait(20);
    QWidget* serverCard = buttonWithText(&view, kImportText)->parentWidget();
    QVERIFY(serverCard->width() > view.width() / 2);
}

void TstSettingsView::commandBlockDoesNotWrap()
{
    app::SettingsView view(nullptr);
    view.resize(1280, 800);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.showSection(2);
    QTest::qWait(20);

    const QString command = app::mcp::claudeAddCommandText(app::mcp::launcher());
    QPlainTextEdit* box = nullptr;
    for (QPlainTextEdit* edit : view.findChildren<QPlainTextEdit*>()) {
        if (edit->toPlainText() == command)
            box = edit;
    }
    QVERIFY(box);
    QCOMPARE(box->lineWrapMode(), QPlainTextEdit::NoWrap);
    QCOMPARE(box->document()->blockCount(), 1);
    QCOMPARE(box->verticalScrollBar()->maximum(), 0);
}

void TstSettingsView::screenshotsWhenRequested()
{
    const QString dir = qEnvironmentVariable("BELKA_SCREENSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("BELKA_SCREENSHOT_DIR não definido");

    FakeBelkaBackend belka;
    app::SettingsView view(&belka, nullptr);
    view.resize(1280, 800);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QStringList names{QStringLiteral("aparencia"), QStringLiteral("servidor"), QStringLiteral("agentes-mcp")};
    for (int row = 0; row < names.size(); ++row) {
        view.showSection(row);
        QTest::qWait(50);
        QVERIFY(view.grab().save(QStringLiteral("%1/83-secao-%2.png").arg(dir, names.at(row))));
    }
}

void TstSettingsView::screenshotsFontSizes()
{
    const QString dir = qEnvironmentVariable("BELKA_SCREENSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("BELKA_SCREENSHOT_DIR não definido");

    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    FakeBelkaBackend belka;
    app::SettingsView view(&belka, nullptr);
    view.resize(1280, 800);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QList<QPair<theme::FontSize, QString>> sizes{
        {theme::FontSize::Small, QStringLiteral("pequena")},
        {theme::FontSize::Large, QStringLiteral("grande")}};
    for (const auto& [size, name] : sizes) {
        theme::setFontSize(size);
        view.showSection(0);
        QTest::qWait(50);
        QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("225-configuracoes-fonte-%1.png").arg(name))));
    }
}

void TstSettingsView::fontSizeGrowsItemsAndLabels()
{
    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    auto measure = [](app::SettingsView& view, double& item, double& label) {
        auto* sections = view.findChild<QListWidget*>(QStringLiteral("settingsSections"));
        QVERIFY(sections && sections->count() > 0);
        item = sections->font().pointSizeF();
        auto* card = view.findChild<QFrame*>(QStringLiteral("settingsCard"));
        QVERIFY(card);
        auto* text = card->findChild<QLabel*>();
        QVERIFY(text);
        label = text->font().pointSizeF();
    };

    FakeBelkaBackend belka;
    app::SettingsView view(&belka, nullptr);
    view.resize(1280, 800);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    double itemSmall = 0;
    double labelSmall = 0;
    measure(view, itemSmall, labelSmall);

    theme::setFontSize(theme::FontSize::Large);
    QTRY_VERIFY([&] { double i = 0; double l = 0; measure(view, i, l); return i > itemSmall; }());
    double itemLarge = 0;
    double labelLarge = 0;
    measure(view, itemLarge, labelLarge);
    QVERIFY2(itemLarge > itemSmall, qPrintable(QStringLiteral("item %1 -> %2").arg(itemSmall).arg(itemLarge)));
    QVERIFY2(labelLarge > labelSmall, qPrintable(QStringLiteral("label %1 -> %2").arg(labelSmall).arg(labelLarge)));
    theme::setFontSize(theme::FontSize::Small);
    QTRY_COMPARE(view.findChild<QListWidget*>(QStringLiteral("settingsSections"))->font().pointSizeF(), itemSmall);

    theme::setFontSize(theme::FontSize::Large);
    app::SettingsView opened(&belka, nullptr);
    opened.resize(1280, 800);
    opened.show();
    QVERIFY(QTest::qWaitForWindowExposed(&opened));
    double itemOpened = 0;
    double labelOpened = 0;
    measure(opened, itemOpened, labelOpened);
    QVERIFY2(itemOpened > itemSmall, qPrintable(QStringLiteral("opened item %1 vs small %2").arg(itemOpened).arg(itemSmall)));
    QVERIFY2(labelOpened > labelSmall, qPrintable(QStringLiteral("opened label %1 vs small %2").arg(labelOpened).arg(labelSmall)));
}

void TstSettingsView::instructionsInstallAndRemoveKeepRestOfFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("novo/AGENTS.md"));
    app::SettingsView view(nullptr);
    auto* target = view.findChild<QComboBox*>(QStringLiteral("instructionsTarget"));
    auto* state = view.findChild<QLabel*>(QStringLiteral("instructionsState"));
    auto* install = view.findChild<QPushButton*>(QStringLiteral("instructionsInstall"));
    auto* remove = view.findChild<QPushButton*>(QStringLiteral("instructionsRemove"));
    QVERIFY(target && state && install && remove);

    QCOMPARE(state->text(), QStringLiteral("choose a target"));
    QVERIFY(!install->isEnabled());
    target->setEditText(path);
    QCOMPARE(state->text(), QStringLiteral("not installed"));
    QVERIFY(!remove->isEnabled());

    confirmNextDialog();
    install->click();
    QCOMPARE(state->text(), QStringLiteral("installed"));
    QCOMPARE(app::agentinstructions::blockState(app::agentinstructions::readFile(path)),
             app::agentinstructions::BlockState::Installed);
    QVERIFY(remove->isEnabled());

    confirmNextDialog();
    install->click();
    QCOMPARE(app::agentinstructions::readFile(path).count(QStringLiteral("<!-- belka:begin -->")), 1);

    confirmNextDialog();
    remove->click();
    QCOMPARE(state->text(), QStringLiteral("not installed"));
    QVERIFY(!app::agentinstructions::readFile(path).contains(QStringLiteral("belka:begin")));
}

void TstSettingsView::instructionsOutdatedBlockIsReplaced()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("AGENTS.md"));
    const QString old = QStringLiteral("# Regras\n\n<!-- belka:begin -->\ntexto antigo\n<!-- belka:end -->\n");
    QString error;
    QVERIFY2(app::agentinstructions::writeFile(path, old, &error), qPrintable(error));

    app::SettingsView view(nullptr);
    auto* target = view.findChild<QComboBox*>(QStringLiteral("instructionsTarget"));
    auto* state = view.findChild<QLabel*>(QStringLiteral("instructionsState"));
    auto* install = view.findChild<QPushButton*>(QStringLiteral("instructionsInstall"));
    QVERIFY(target && state && install);

    target->setEditText(path);
    QCOMPARE(state->text(), QStringLiteral("outdated"));
    confirmNextDialog();
    install->click();
    QCOMPARE(state->text(), QStringLiteral("installed"));
    const QString content = app::agentinstructions::readFile(path);
    QVERIFY(content.startsWith(QStringLiteral("# Regras\n\n")));
    QVERIFY(!content.contains(QStringLiteral("texto antigo")));
}

void TstSettingsView::instructionsSpaceTargetFollowsSpaceFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    app::SettingsView view(nullptr);
    auto* target = view.findChild<QComboBox*>(QStringLiteral("instructionsTarget"));
    auto* state = view.findChild<QLabel*>(QStringLiteral("instructionsState"));
    QVERIFY(target && state);

    target->setCurrentIndex(target->findText(QStringLiteral("AGENTS.md in the current space folder")));
    QCOMPARE(state->text(), QStringLiteral("choose a space in the Console"));
    view.setSpaceFolder(dir.path());
    QCOMPARE(state->text(), QStringLiteral("not installed"));
    confirmNextDialog();
    view.findChild<QPushButton*>(QStringLiteral("instructionsInstall"))->click();
    QVERIFY(QFile::exists(dir.filePath(QStringLiteral("AGENTS.md"))));
    QCOMPARE(state->text(), QStringLiteral("installed"));
}

void TstSettingsView::instructionsTargetComboIsDark()
{
    theme::setAccent(theme::Accent::Yellow);
    app::SettingsView view(nullptr);
    view.resize(900, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto* target = view.findChild<QComboBox*>(QStringLiteral("instructionsTarget"));
    QVERIFY(target);
    target->setCurrentIndex(0);

    const QImage field = target->grab().toImage();
    QVERIFY(QColor(field.pixel(3, field.height() / 2)).red() < 0x40);

    QVERIFY(nearColor(comboFieldColor(target), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(target, target->count() - 1), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(target, 0), theme::accent()));

    theme::setAccent(theme::Accent::Blue);
    QVERIFY(nearColor(comboPopupColor(target, 0), QColor(0x35, 0x74, 0xF0)));
    theme::setAccent(theme::Accent::Yellow);
}

void TstSettingsView::instructionsSpaceTargetIsStoredByKind()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        app::SettingsView view(nullptr);
        auto* target = view.findChild<QComboBox*>(QStringLiteral("instructionsTarget"));
        QVERIFY(target);
        target->setCurrentIndex(target->findData(QStringLiteral("space")));
        view.setSpaceFolder(dir.path());
        confirmNextDialog();
        view.findChild<QPushButton*>(QStringLiteral("instructionsInstall"))->click();
    }
    QSettings stored(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    QCOMPARE(stored.value(QStringLiteral("agents/instructionsTarget")).toString(), QStringLiteral("space"));

    stored.setValue(QStringLiteral("agents/instructionsTarget"), QStringLiteral("AGENTS.md na pasta do space atual"));
    stored.sync();
    app::SettingsView view(nullptr);
    auto* target = view.findChild<QComboBox*>(QStringLiteral("instructionsTarget"));
    auto* state = view.findChild<QLabel*>(QStringLiteral("instructionsState"));
    QVERIFY(target && state);
    QCOMPARE(target->currentData().toString(), QStringLiteral("space"));
    view.setSpaceFolder(dir.path());
    QCOMPARE(state->text(), QStringLiteral("installed"));
}

void TstSettingsView::fontSizeScalesLayout()
{
    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    FakeBelkaBackend belka;
    app::SettingsView view(&belka, nullptr);
    view.resize(1280, 800);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto segmentMinWidth = [&view] {
        for (QPushButton* button : view.findChildren<QPushButton*>()) {
            if (button->property("kind").toString() == QLatin1String("segment"))
                return button->minimumWidth();
        }
        return -1;
    };
    const QList<app::Island*> islands = view.findChildren<app::Island*>();
    QVERIFY(!islands.isEmpty());
    QCOMPARE(islands.first()->width(), theme::px(200));
    QCOMPARE(segmentMinWidth(), theme::px(96));

    theme::setFontSize(theme::FontSize::Large);
    QCOMPARE(islands.first()->width(), theme::px(200));
    QTRY_COMPARE(segmentMinWidth(), theme::px(96));

    theme::setFontSize(theme::FontSize::Small);
    QTRY_COMPARE(segmentMinWidth(), 96);
}

void TstSettingsView::choiceButtonsFitTheirTextInAllSizes()
{
    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    for (const theme::FontSize size : {theme::FontSize::Small, theme::FontSize::Medium, theme::FontSize::Large}) {
        theme::setFontSize(size);
        verifySectionsFit();
        PortugueseScope scope;
        verifySectionsFit();
    }
}

void TstSettingsView::screenshotsPortugueseLarge()
{
    const QString dir = qEnvironmentVariable("BELKA_SCREENSHOT_DIR");
    if (dir.isEmpty())
        QSKIP("BELKA_SCREENSHOT_DIR não definido");

    struct FontReset {
        ~FontReset() { theme::setFontSize(theme::FontSize::Small); }
    } reset;

    theme::setFontSize(theme::FontSize::Large);
    PortugueseScope scope;
    FakeBelkaBackend belka;
    app::SettingsView view(&belka, nullptr);
    view.resize(1280, 800);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QCoreApplication::processEvents();
    QVERIFY(view.grab().save(QDir(dir).filePath(QStringLiteral("225-configuracoes-fonte-grande-ptbr.png"))));
}

QTEST_MAIN(TstSettingsView)
#include "tst_settingsview.moc"
