#include "settingsview.h"

#include "theme/theme.h"

#include "agentinstructions.h"
#include "app/importdialog.h"
#include "app/island.h"
#include "app/language.h"
#include "app/messagedialog.h"
#include "app/mcpsetup.h"
#include "app/serverrestart.h"
#include "backend/agentbackend.h"
#include "backend/belkabackend.h"
#include "protocol/protocol.h"
#include "backend/herdr/herdrclient.h"
#include "backend/herdr/herdrprotocol.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QFontMetrics>
#include <QGridLayout>
#include <QGuiApplication>
#include <QClipboard>
#include <QKeySequence>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QShortcut>
#include <QShowEvent>
#include <QTabBar>
#include <QHBoxLayout>
#include <QLabel>
#include <QList>
#include <QPointer>
#include <QPushButton>
#include <QListWidget>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStackedWidget>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>

namespace belka::app {

namespace {

constexpr int kMargin = 24;
constexpr int kCardPaddingX = 14;
constexpr int kCardPaddingY = 12;
constexpr int kCardSpacing = 10;
constexpr int kGridSpacing = 12;
constexpr int kTwoColumnsWidth = 1100;

constexpr int kSectionsWidth = 200;
constexpr int kSnippetMaxLines = 14;
constexpr int kInstructionsPreviewHeight = 210;
constexpr auto kInstructionsTargetKey = "agents/instructionsTarget";
constexpr auto kSpaceTargetLabel = QT_TRANSLATE_NOOP("belka::app::SettingsView", "AGENTS.md in the current space folder");
constexpr auto kOtherTargetLabel = QT_TRANSLATE_NOOP("belka::app::SettingsView", "Other file…");
constexpr auto kSpaceTargetData = "space";
constexpr auto kOtherTargetData = "other";
constexpr auto kLegacySpaceTargetLabel = "AGENTS.md na pasta do space atual";
constexpr int kSnippetPadding = 28;
constexpr auto kSectionKey = "settings/section";

class CardGrid : public QWidget {
public:
    explicit CardGrid(QWidget* parent) : QWidget(parent), m_grid(new QGridLayout(this))
    {
        m_grid->setContentsMargins(0, 0, 0, 0);
        m_grid->setHorizontalSpacing(theme::px(kGridSpacing));
        m_grid->setVerticalSpacing(theme::px(kGridSpacing));
    }

    QVBoxLayout* addCard(bool wide)
    {
        auto* card = new QFrame(this);
        card->setObjectName(QStringLiteral("settingsCard"));
        card->setAttribute(Qt::WA_StyledBackground);
        auto* layout = new QVBoxLayout(card);
        layout->setContentsMargins(theme::px(kCardPaddingX), theme::px(kCardPaddingY), theme::px(kCardPaddingX), theme::px(kCardPaddingY));
        layout->setSpacing(theme::px(kCardSpacing));
        m_cards.append({card, wide});
        m_columns = 0;
        flow();
        return layout;
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        flow();
    }

private:
    struct Entry {
        QWidget* card;
        bool wide;
    };

    void flow()
    {
        const int columns = width() > theme::px(kTwoColumnsWidth) ? 2 : 1;
        if (columns == m_columns)
            return;
        m_columns = columns;
        m_grid->setColumnStretch(0, 1);
        m_grid->setColumnStretch(1, columns == 2 ? 1 : 0);
        for (const Entry& entry : m_cards)
            m_grid->removeWidget(entry.card);
        int row = 0;
        int column = 0;
        for (int i = 0; i < m_cards.size(); ++i) {
            const Entry& entry = m_cards.at(i);
            const bool last = i + 1 == m_cards.size();
            const bool alone = column == 0 && !entry.wide && (last || m_cards.at(i + 1).wide);
            const int span = (entry.wide || alone) ? columns : 1;
            if (column + span > columns) {
                ++row;
                column = 0;
            }
            m_grid->addWidget(entry.card, row, column, 1, span);
            column += span;
            if (column == columns) {
                ++row;
                column = 0;
            }
        }
    }

    QGridLayout* m_grid = nullptr;
    QList<Entry> m_cards;
    int m_columns = 0;
};

QWidget* islandHeader(QLabel* title, int leftMargin)
{
    auto* header = new QWidget;
    auto* layout = new QHBoxLayout(header);
    layout->setContentsMargins(leftMargin, 8, 6, 8);
    layout->addWidget(title);
    layout->addStretch();
    return header;
}

QWidget* islandSeparator()
{
    auto* holder = new QWidget;
    auto* layout = new QHBoxLayout(holder);
    layout->setContentsMargins(theme::px(6), 0, theme::px(6), 0);
    layout->setSpacing(0);
    auto* line = new QWidget;
    line->setObjectName(QStringLiteral("settingsSeparator"));
    line->setAttribute(Qt::WA_StyledBackground);
    line->setFixedHeight(1);
    layout->addWidget(line);
    return holder;
}

QWidget* withScroll(QWidget* page)
{
    auto* row = new QWidget;
    row->setObjectName(QStringLiteral("settingsContent"));
    row->setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(page, 1);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->viewport()->setObjectName(QStringLiteral("settingsContent"));
    scroll->viewport()->setAttribute(Qt::WA_StyledBackground);
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QWidget#settingsContent { background: %1; border: none; }")
                              .arg(theme::island.name()));
    scroll->setWidget(row);
    return scroll;
}

QPlainTextEdit* snippetBox(const QString& text, QWidget* parent)
{
    auto* box = new QPlainTextEdit(text, parent);
    box->setReadOnly(true);
    box->setFont(theme::monoFont(10));
    box->setLineWrapMode(QPlainTextEdit::NoWrap);
    const QFontMetrics metrics(box->font());
    const int lines = text.count(QLatin1Char('\n')) + 1;
    box->setFixedHeight(metrics.lineSpacing() * qMin(lines, kSnippetMaxLines) + theme::px(kSnippetPadding));
    box->setStyleSheet(QStringLiteral("QPlainTextEdit { background: #1E1F22; color: #BCBEC4; border: 1px solid #3C3E42; }"));
    return box;
}

QWidget* snippetBlock(const QString& description, const QString& text, QWidget* parent)
{
    auto* block = new QWidget(parent);
    auto* layout = new QVBoxLayout(block);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(theme::px(8));

    auto* label = new QLabel(description, block);
    label->setWordWrap(true);
    layout->addWidget(label);
    layout->addWidget(snippetBox(text, block));

    auto* row = new QHBoxLayout;
    row->addStretch(1);
    auto* copy = new QPushButton(QCoreApplication::translate("belka::app::SettingsView", "Copy"), block);
    copy->setCursor(Qt::PointingHandCursor);
    QObject::connect(copy, &QPushButton::clicked, copy, [text] { QGuiApplication::clipboard()->setText(text); });
    row->addWidget(copy);
    layout->addLayout(row);
    layout->addStretch(1);
    return block;
}

QWidget* mcpSnippetBlock(const QString& description, const QString& text, QWidget* parent)
{
    if (mcp::installNeeded())
        return snippetBlock(mcp::installNoticeText(), mcp::installCommandText(), parent);
    return snippetBlock(description, text, parent);
}

int storedSection()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    return settings.value(QLatin1String(kSectionKey), 0).toInt();
}

void setStoredSection(int row)
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.setValue(QLatin1String(kSectionKey), row);
}
constexpr int kHerdrWaitMs = 3000;

bool splashEnabled()
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    return settings.value(QStringLiteral("appearance/splash"), true).toBool();
}

void setSplashEnabled(bool enabled)
{
    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.setValue(QStringLiteral("appearance/splash"), enabled);
}

bool herdrImportAvailable()
{
#ifdef Q_OS_WIN
    return false;
#else
    return true;
#endif
}

void fetchHerdrSnapshot(QObject* parent, std::function<void(const std::optional<model::Snapshot>&)> done)
{
    auto* client = new herdr::HerdrClient(parent);
    auto* timer = new QTimer(client);
    timer->setSingleShot(true);
    auto settled = std::make_shared<bool>(false);
    auto settle = [client, done, settled](const std::optional<model::Snapshot>& snapshot) {
        if (*settled) {
            return;
        }
        *settled = true;
        client->stop();
        client->deleteLater();
        done(snapshot);
    };
    QObject::connect(client, &herdr::HerdrClient::snapshotChanged, client,
                     [client, settle] { settle(client->snapshot()); });
    QObject::connect(timer, &QTimer::timeout, client, [settle] { settle(std::nullopt); });
    timer->start(kHerdrWaitMs);
    client->start(herdr::HerdrClient::defaultSocketPath());
}

void importFromHerdr(QWidget* dialog, backend::AgentBackend* source, QPushButton* button)
{
    const QString title = QCoreApplication::translate("belka::app::SettingsView", "Import from herdr");
    const QString idle = button->text();
    button->setEnabled(false);
    button->setText(QCoreApplication::translate("belka::app::SettingsView", "Reading herdr…"));

    QPointer<QWidget> guard(dialog);
    QPointer<QPushButton> buttonGuard(button);
    fetchHerdrSnapshot(dialog, [guard, buttonGuard, source, title, idle](const std::optional<model::Snapshot>& snapshot) {
        if (buttonGuard) {
            buttonGuard->setText(idle);
            buttonGuard->setEnabled(source->isConnected());
        }
        if (!guard) {
            return;
        }
        if (!snapshot) {
            showNotice(guard, title, QCoreApplication::translate("belka::app::SettingsView", "herdr not found or stopped: nothing to import."));
            return;
        }
        ImportDialog importer(*snapshot, source, guard);
        importer.exec();
    });
}

void applyUiFont(QWidget* root)
{
    const QFont font = theme::uiFont(10);
    root->setFont(font);
    for (QWidget* child : root->findChildren<QWidget*>()) {
        if (!qobject_cast<QPlainTextEdit*>(child))
            child->setFont(font);
    }
}

QString settingsStyleSheet()
{
    return QStringLiteral(
               "#settingsView { background: %1; }"
               "QLabel#islandTitle { color: #DFE1E5; font-size: %2px; font-weight: bold; }"
               "QWidget#settingsSeparator { background: %3; }"
               "QFrame#settingsCard { background: %4; border: 1px solid %8; border-radius: 6px; }"
               "QListWidget#settingsSections { background: %5; color: #C8CCD4; border: none; outline: 0; }"
               "QListWidget#settingsSections::item { padding: %9px %10px; margin: %11px %12px; border-radius: 4px;"
               " background: transparent; }"
               "QListWidget#settingsSections::item:hover:!selected { background: %6; }"
               "QListWidget#settingsSections::item:selected { background: %7; color: #FFFFFF; }"
               "QPushButton { color: #C8CCD4; background: #3C3F41; border: none; border-radius: 4px; padding: %13px %14px; }"
               "QPushButton:hover { background: #4A4E55; }"
               "QPushButton:disabled { color: #7F8691; background: #35383D; }")
               .arg(theme::chrome.name())
               .arg(theme::px(13))
               .arg(theme::separator.name())
               .arg(theme::islandToolbar.name())
               .arg(theme::island.name())
               .arg(theme::hover.name())
               .arg(theme::sidebarSelection.name())
               .arg(theme::separator.name())
               .arg(theme::px(6))
               .arg(theme::px(12))
               .arg(theme::px(1))
               .arg(theme::px(6))
               .arg(theme::px(5))
               .arg(theme::px(14))
           + theme::comboStyleSheet();
}

void styleSegment(QPushButton* button)
{
    button->setStyleSheet(QStringLiteral(
        "QPushButton { color: #DFE1E5; background: transparent; border: none; border-radius: 4px;"
        " padding: %2px %3px; }"
        "QPushButton:hover:!checked { background: #2E3034; }"
        "QPushButton:checked { background: %1; }")
                              .arg(theme::css(theme::accentSoft()))
                              .arg(theme::px(4))
                              .arg(theme::px(12)));
}

QFrame* makeSegmentedControl(QWidget* parent)
{
    auto* segmented = new QFrame(parent);
    segmented->setObjectName(QStringLiteral("segmentedControl"));
    segmented->setStyleSheet(QStringLiteral(
        "QFrame#segmentedControl { border: 1px solid #43454A; border-radius: 4px; }"));
    auto* layout = new QHBoxLayout(segmented);
    layout->setContentsMargins(theme::px(2), theme::px(2), theme::px(2), theme::px(2));
    layout->setSpacing(theme::px(2));
    return segmented;
}

QPushButton* makeSegment(const QString& text, QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setProperty("kind", QStringLiteral("segment"));
    styleSegment(button);
    return button;
}

void styleSwatch(QPushButton* button)
{
    button->setStyleSheet(QStringLiteral(
        "QPushButton { color: #DFE1E5; background: #2B2D30; border: 1px solid #43454A; border-radius: 4px;"
        " padding: %3px %4px; }"
        "QPushButton:hover:!checked { background: #2E3034; }"
        "QPushButton:checked { border: 1px solid %1; background: %2; }")
                              .arg(theme::accent().name(), theme::css(theme::accentSoft()))
                              .arg(theme::px(4))
                              .arg(theme::px(12)));
}

QIcon swatchIcon(const QColor& color)
{
    const int kSwatchSize = theme::px(12);
    QPixmap pixmap(kSwatchSize, kSwatchSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(QRectF(0, 0, kSwatchSize, kSwatchSize));
    return QIcon(pixmap);
}

QPushButton* makeSwatch(const char* text, theme::Accent choice, QWidget* parent)
{
    auto* button = new QPushButton(QCoreApplication::translate("belka::app::SettingsView", text), parent);
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setIcon(swatchIcon(theme::accentColor(choice)));
    button->setProperty("kind", QStringLiteral("swatch"));
    styleSwatch(button);
    return button;
}

void fitChoiceButtons(QWidget* root)
{
    for (QPushButton* button : root->findChildren<QPushButton*>()) {
        const QString kind = button->property("kind").toString();
        if (kind == QLatin1String("segment"))
            button->setMinimumWidth(std::max(theme::px(96), button->sizeHint().width()));
        else if (kind == QLatin1String("swatch"))
            button->setMinimumWidth(button->sizeHint().width());
    }
}

}

SettingsView::SettingsView(QWidget* parent) : SettingsView(nullptr, parent) {}

SettingsView::SettingsView(backend::AgentBackend* backend, QWidget* parent)
    : QWidget(parent), m_backend(backend)
{
    build();
}

void SettingsView::build()
{
    setObjectName(QStringLiteral("settingsView"));
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(settingsStyleSheet());
    setFont(theme::uiFont(10));
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this,
            [this] { setStyleSheet(settingsStyleSheet()); });

    auto* sidebarTitle = new QLabel(tr("Settings"));
    sidebarTitle->setObjectName(QStringLiteral("islandTitle"));
    auto* sidebar = new QWidget;
    auto* sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(0);
    sideLayout->addWidget(islandHeader(sidebarTitle, 12));
    sideLayout->addWidget(islandSeparator());

    m_sections = new QListWidget;
    m_sections->setObjectName(QStringLiteral("settingsSections"));
    m_sections->setFrameShape(QFrame::NoFrame);
    m_sections->addItem(tr("Appearance"));
    m_sections->addItem(tr("Terminal server"));
    m_sections->addItem(tr("Agents and MCP"));
    sideLayout->addWidget(m_sections, 1);

    auto* leftIsland = new Island(sidebar);
    leftIsland->setFixedWidth(theme::px(kSectionsWidth));
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged, this, [this, leftIsland] {
        leftIsland->setFixedWidth(theme::px(kSectionsWidth));
        setStyleSheet(settingsStyleSheet());
        applyUiFont(this);
        QTimer::singleShot(0, this, [this] {
            rebuildPages();
            refresh();
        });
    });

    m_pages = new QStackedWidget;
    rebuildPages();

    m_sectionTitle = new QLabel;
    m_sectionTitle->setObjectName(QStringLiteral("islandTitle"));
    auto* pane = new QWidget;
    auto* paneLayout = new QVBoxLayout(pane);
    paneLayout->setContentsMargins(0, 0, 0, 0);
    paneLayout->setSpacing(0);
    paneLayout->addWidget(islandHeader(m_sectionTitle, theme::px(kMargin)));
    paneLayout->addWidget(islandSeparator());
    paneLayout->addWidget(m_pages, 1);

    auto* rightIsland = new Island(pane);

    connect(m_sections, &QListWidget::currentRowChanged, this, [this](int row) {
        m_pages->setCurrentIndex(row);
        m_sectionTitle->setText(m_sections->item(row)->text());
        setStoredSection(row);
    });
    m_sections->setCurrentRow(std::clamp(storedSection(), 0, m_sections->count() - 1));

    auto* back = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    back->setContext(Qt::WidgetWithChildrenShortcut);
    connect(back, &QShortcut::activated, this, &SettingsView::backRequested);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(theme::islandGap, theme::islandGap, theme::islandGap, theme::islandGap);
    root->setSpacing(theme::islandGap);
    root->addWidget(leftIsland);
    root->addWidget(rightIsland, 1);
    applyUiFont(this);
    fitChoiceButtons(this);
}

void SettingsView::rebuildPages()
{
    const int row = std::max(m_pages->currentIndex(), 0);
    while (m_pages->count() > 0) {
        QWidget* old = m_pages->widget(0);
        m_pages->removeWidget(old);
        old->deleteLater();
    }
    m_pages->addWidget(withScroll(buildAppearancePage()));
    m_pages->addWidget(withScroll(buildServerPage()));
    m_pages->addWidget(withScroll(buildAgentsPage()));
    m_pages->setCurrentIndex(row);
    applyUiFont(this);
    fitChoiceButtons(this);
}

void SettingsView::showSection(int row)
{
    m_sections->setCurrentRow(std::clamp(row, 0, m_sections->count() - 1));
}

void SettingsView::refreshServerInfo()
{
    if (!m_serverVersion)
        return;
    const auto* belka = qobject_cast<const backend::BelkaBackend*>(m_backend);
    m_serverWindow->setText(QCoreApplication::applicationVersion());
    m_serverSocket->setText(protocol::defaultSocketPath());
    m_restart->setVisible(belka != nullptr);
    if (!belka || !belka->isConnected()) {
        m_serverVersion->setText(QStringLiteral("—"));
        m_serverLive->setText(QStringLiteral("—"));
        m_restart->setEnabled(false);
        return;
    }

    QString version = belka->serverVersion().isEmpty() ? tr("unknown") : belka->serverVersion();
    if (belka->outdated()) {
        version += tr(" <span style='color:#E5A23B'>\u25CF</span> older than this window");
    }
    m_serverVersion->setText(version);

    const LiveTerminals live = liveTerminals(belka->snapshot());
    m_serverLive->setText(tr("%1 (%2 working)").arg(live.alive).arg(live.working));
    m_restart->setEnabled(!belka->isRestarting());
}

void SettingsView::refresh()
{
    refreshServerStatus();
    refreshServerInfo();
    refreshMcpStatus();
    refreshAgents();

    m_importButton->setVisible(m_backend != nullptr && herdrImportAvailable());
    m_importButton->setEnabled(m_backend && m_backend->isConnected());
    m_shutdown->setVisible(m_backend != nullptr);
}

void SettingsView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
    m_sections->setFocus(Qt::OtherFocusReason);
}

QWidget* SettingsView::buildAppearancePage()
{
    auto* page = new QWidget;
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(theme::px(kMargin), theme::px(kMargin), theme::px(kMargin), theme::px(kMargin));
    auto* grid = new CardGrid(page);
    root->addWidget(grid);
    root->addStretch(1);

    auto* fontCard = grid->addCard(false);
    auto* row = new QHBoxLayout;
    auto* label = new QLabel(tr("Font size"), page);
    label->setStyleSheet(QStringLiteral("color: #C8CCD4;"));
    row->addWidget(label, 1);

    auto* segmented = makeSegmentedControl(page);
    auto* segmentLayout = static_cast<QHBoxLayout*>(segmented->layout());

    auto* group = new QButtonGroup(page);
    group->setExclusive(true);

    const struct {
        const char* text;
        theme::FontSize size;
    } options[] = {
        {QT_TR_NOOP("Small"), theme::FontSize::Small},
        {QT_TR_NOOP("Medium"), theme::FontSize::Medium},
        {QT_TR_NOOP("Large"), theme::FontSize::Large},
    };
    for (const auto& option : options) {
        QPushButton* button = makeSegment(tr(option.text), segmented);
        button->setChecked(theme::fontSize() == option.size);
        const theme::FontSize size = option.size;
        connect(button, &QPushButton::clicked, this, [size] { theme::setFontSize(size); });
        group->addButton(button);
        segmentLayout->addWidget(button);
    }

    row->addWidget(segmented);
    fontCard->addLayout(row);

    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, page, [page] {
        for (QPushButton* button : page->findChildren<QPushButton*>()) {
            const QString kind = button->property("kind").toString();
            if (kind == QLatin1String("swatch"))
                styleSwatch(button);
            else if (kind == QLatin1String("segment"))
                styleSegment(button);
        }
    });

    auto* splashCard = grid->addCard(false);
    auto* splash = new QCheckBox(tr("Show splash screen"), page);
    splash->setStyleSheet(QStringLiteral("color: #C8CCD4;"));
    splash->setChecked(splashEnabled());
    connect(splash, &QCheckBox::toggled, this, [](bool checked) { setSplashEnabled(checked); });
    splashCard->addWidget(splash);
    auto* accentCard = grid->addCard(false);
    auto* accentRow = new QHBoxLayout;
    auto* accentLabel = new QLabel(tr("Accent color"), page);
    accentLabel->setStyleSheet(QStringLiteral("color: #C8CCD4;"));
    accentRow->addWidget(accentLabel, 1);

    auto* swatches = new QWidget(page);
    auto* swatchLayout = new QHBoxLayout(swatches);
    swatchLayout->setContentsMargins(0, 0, 0, 0);
    swatchLayout->setSpacing(theme::px(6));
    auto* accentGroup = new QButtonGroup(page);
    accentGroup->setExclusive(true);
    const struct {
        const char* text;
        theme::Accent choice;
    } accents[] = {
        {QT_TR_NOOP("Yellow (default)"), theme::Accent::Yellow},
        {QT_TR_NOOP("Blue"), theme::Accent::Blue},
        {QT_TR_NOOP("Orange"), theme::Accent::Orange},
        {QT_TR_NOOP("Red"), theme::Accent::Red},
    };
    for (const auto& option : accents) {
        QPushButton* swatch = makeSwatch(option.text, option.choice, swatches);
        swatch->setChecked(theme::accentChoice() == option.choice);
        const theme::Accent choice = option.choice;
        connect(swatch, &QPushButton::clicked, this, [choice] { theme::setAccent(choice); });
        accentGroup->addButton(swatch);
        swatchLayout->addWidget(swatch);
    }

    accentRow->addWidget(swatches);
    accentCard->addLayout(accentRow);

    auto* languageCard = grid->addCard(false);
    auto* languageRow = new QHBoxLayout;
    auto* languageLabel = new QLabel(tr("Language"), page);
    languageLabel->setStyleSheet(QStringLiteral("color: #C8CCD4;"));
    languageRow->addWidget(languageLabel, 1);

    auto* languages = makeSegmentedControl(page);
    auto* languageLayout = static_cast<QHBoxLayout*>(languages->layout());
    auto* restartNote = new QLabel(tr("Restart Belka to apply"), page);
    restartNote->setStyleSheet(QStringLiteral("color: #7F8691;"));
    restartNote->setVisible(false);
    auto* languageGroup = new QButtonGroup(page);
    languageGroup->setExclusive(true);
    const struct {
        const char* text;
        const char* value;
    } languageOptions[] = {
        {QT_TR_NOOP("System"), "system"},
        {"Português (Brasil)", "pt_BR"},
        {"English", "en"},
    };
    const QString storedLanguage = language::storedSetting();
    for (const auto& option : languageOptions) {
        QPushButton* button = makeSegment(QCoreApplication::translate("belka::app::SettingsView", option.text), languages);
        button->setChecked(storedLanguage == QLatin1String(option.value)
                           || (option.value == QLatin1String("system") && storedLanguage != QLatin1String("pt_BR")
                               && storedLanguage != QLatin1String("en")));
        const QString value = QString::fromLatin1(option.value);
        connect(button, &QPushButton::clicked, this, [value, restartNote] {
            if (language::storedSetting() == value)
                return;
            language::setStoredSetting(value);
            restartNote->setVisible(true);
        });
        languageGroup->addButton(button);
        languageLayout->addWidget(button);
    }
    languageRow->addWidget(languages);
    languageCard->addLayout(languageRow);
    languageCard->addWidget(restartNote);
    return page;
}

QWidget* SettingsView::buildServerPage()
{
    auto* page = new QWidget;
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(theme::px(kMargin), theme::px(kMargin), theme::px(kMargin), theme::px(kMargin));
    root->setSpacing(theme::px(12));

    auto* grid = new CardGrid(page);
    root->addWidget(grid);

    auto* card = grid->addCard(false);
    auto* info = new QGridLayout;
    info->setHorizontalSpacing(14);
    info->setVerticalSpacing(8);
    const auto addInfoRow = [&](int row, const QString& key, QLabel*& value) {
        auto* keyLabel = new QLabel(key, page);
        keyLabel->setStyleSheet(QStringLiteral("color: #7F8691;"));
        value = new QLabel(page);
        value->setTextFormat(Qt::RichText);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        info->addWidget(keyLabel, row, 0);
        info->addWidget(value, row, 1);
    };
    addInfoRow(0, tr("Running version"), m_serverVersion);
    addInfoRow(1, tr("This window's version"), m_serverWindow);
    addInfoRow(2, tr("Live terminals"), m_serverLive);
    addInfoRow(3, tr("Socket"), m_serverSocket);
    info->setColumnStretch(1, 1);
    card->addLayout(info);

    auto* restartRow = new QHBoxLayout;
    m_restart = new QPushButton(tr("Restart server…"), page);
    m_restart->setCursor(Qt::PointingHandCursor);
    connect(m_restart, &QPushButton::clicked, this, [this] {
        if (auto* belka = qobject_cast<backend::BelkaBackend*>(m_backend))
            askRestartServer(this, belka);
    });
    restartRow->addWidget(m_restart);
    auto* restartHint = new QLabel(tr("Stops the open terminals; agents can be resumed later."), page);
    restartHint->setStyleSheet(QStringLiteral("color: #7F8691;"));
    restartRow->addWidget(restartHint);
    restartRow->addStretch(1);
    card->addLayout(restartRow);

    if (auto* belka = qobject_cast<backend::BelkaBackend*>(m_backend)) {
        connect(belka, &backend::BelkaBackend::serverStateChanged, page, [this] { refreshServerInfo(); });
        connect(belka, &backend::AgentBackend::snapshotChanged, page, [this] { refreshServerInfo(); });
        connect(belka, &backend::AgentBackend::terminalChanged, page, [this] { refreshServerInfo(); });
        connect(belka, &backend::AgentBackend::connectedChanged, page, [this](bool) { refreshServerInfo(); });
    }
    refreshServerInfo();

    auto* serverRow = new QHBoxLayout;
    m_importButton = new QPushButton(tr("Import from herdr…"), page);
    m_importButton->setCursor(Qt::PointingHandCursor);
    m_importButton->setVisible(m_backend != nullptr && herdrImportAvailable());
    m_importButton->setEnabled(m_backend && m_backend->isConnected());
    if (m_backend) {
        connect(m_backend, &backend::AgentBackend::connectedChanged, m_importButton,
                [importButton = m_importButton](bool connected) { importButton->setEnabled(connected); });
    }
    connect(m_importButton, &QPushButton::clicked, this, [this] {
        importFromHerdr(this, m_backend, m_importButton);
    });
    serverRow->addWidget(m_importButton);

    m_shutdown = new QPushButton(tr("Stop server"), page);
    m_shutdown->setCursor(Qt::PointingHandCursor);
    m_shutdown->setVisible(m_backend != nullptr);
    connect(m_shutdown, &QPushButton::clicked, this, [this] { confirmShutdown(); });
    serverRow->addWidget(m_shutdown);
    serverRow->addStretch(1);
    card->addLayout(serverRow);

    root->addStretch(1);
    return page;
}

QWidget* SettingsView::buildAgentsPage()
{
    auto* page = new QWidget;
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(theme::px(kMargin), theme::px(kMargin), theme::px(kMargin), theme::px(kMargin));
    root->setSpacing(theme::px(12));

    auto* grid = new CardGrid(page);
    root->addWidget(grid);
    auto* statusCard = grid->addCard(false);
    m_serverStatus = new QLabel(page);
    if (m_backend) {
        connect(m_backend, &backend::AgentBackend::connectedChanged, page, [this](bool) { refreshServerStatus(); });
    }
    refreshServerStatus();
    statusCard->addWidget(m_serverStatus);

    m_mcpLine = new QLabel(page);
    m_mcpLine->setWordWrap(true);
    m_mcpLine->setTextInteractionFlags(Qt::TextSelectableByMouse);
    statusCard->addWidget(m_mcpLine);

    m_mcpMissing = new QLabel(tr("belka-mcp is not installed yet"), page);
    m_mcpMissing->setStyleSheet(QStringLiteral("color: #E5A23B;"));
    statusCard->addWidget(m_mcpMissing);
    refreshMcpStatus();

    auto* agentsTitle = new QLabel(tr("Agents in the space and MCP"), page);
    agentsTitle->setStyleSheet(QStringLiteral("color: #DFE1E5; font-weight: bold;"));
    statusCard->addWidget(agentsTitle);
    m_agentRows = new QWidget(page);
    auto* agentRowsLayout = new QVBoxLayout(m_agentRows);
    agentRowsLayout->setContentsMargins(0, 0, 0, 0);
    agentRowsLayout->setSpacing(theme::px(6));
    statusCard->addWidget(m_agentRows);
    if (m_backend) {
        const auto refreshWhenVisible = [this] {
            if (isVisible())
                refreshAgents();
        };
        connect(m_backend, &backend::AgentBackend::snapshotChanged, page, refreshWhenVisible);
        connect(m_backend, &backend::AgentBackend::terminalChanged, page, refreshWhenVisible);
    }
    refreshAgents();

    auto* snippetCard = grid->addCard(true);
    auto* tabBar = new QTabBar(page);
    tabBar->setExpanding(false);
    tabBar->setDrawBase(false);
    tabBar->setStyleSheet(QStringLiteral(
        "QTabBar::tab { background: #262A31; color: #C8CCD4; padding: 6px 14px; }"
        "QTabBar::tab:selected { background: #4A5466; }"));
    auto* panel = new QWidget(page);
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    QList<QWidget*> pages;
    const mcp::Launcher launcher = mcp::launcher();
    const auto addPage = [&](const QString& title, QWidget* content) {
        tabBar->addTab(title);
        pages.append(content);
        panelLayout->addWidget(content);
    };
    addPage(QStringLiteral("Claude Code"), buildClaudeTab(panel));
    addPage(QStringLiteral("Codex"), mcpSnippetBlock(tr("Paste this snippet into ~/.codex/config.toml:"),
                                                  mcp::codexSnippet(launcher), panel));
    addPage(QStringLiteral("Gemini"), mcpSnippetBlock(tr("Paste this snippet into ~/.gemini/settings.json. If the file already has mcpServers, add only belka inside it."),
                                                   mcp::geminiSnippet(launcher), panel));
    const auto showPage = [pages](int index) {
        for (int i = 0; i < pages.size(); ++i)
            pages.at(i)->setVisible(i == index);
    };
    showPage(tabBar->currentIndex());
    connect(tabBar, &QTabBar::currentChanged, panel, showPage);
    snippetCard->addWidget(tabBar);
    snippetCard->addWidget(panel);

    if (mcp::hooksAvailable()) {
        auto* hooksCard = grid->addCard(true);
        auto* hooksTitle = new QLabel(tr("Claude Code hooks (optional)"), page);
        hooksTitle->setStyleSheet(QStringLiteral("color: #DFE1E5; font-weight: bold;"));
        hooksCard->addWidget(hooksTitle);
        hooksCard->addWidget(snippetBlock(tr("Without hooks, Belka reads the terminal screen. With these, Claude Code tells Belka when it asks for permission, finishes or starts working again. Paste into ~/.claude/settings.json; Belka does not edit your files."),
                                          mcp::hooksSnippet(), page));
    }

    auto* instructionsCard = grid->addCard(true);
    auto* instructionsTitle = new QLabel(tr("Agent instructions"), page);
    instructionsTitle->setStyleSheet(QStringLiteral("color: #DFE1E5; font-weight: bold;"));
    instructionsCard->addWidget(instructionsTitle);
    auto* instructionsHelp = new QLabel(tr("A short block that tells the agent how to use Belka: worktree, activities and board. Write it to the file the agent reads when it starts. Belka only changes the part between the markers and leaves the rest as it is."),
        page);
    instructionsHelp->setWordWrap(true);
    instructionsCard->addWidget(instructionsHelp);
    auto* preview = snippetBox(agentinstructions::instructionsText(), page);
    preview->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    preview->setFixedHeight(theme::px(kInstructionsPreviewHeight));
    instructionsCard->addWidget(preview);
    auto* copyInstructions = new QPushButton(tr("Copy"), page);
    copyInstructions->setCursor(Qt::PointingHandCursor);
    connect(copyInstructions, &QPushButton::clicked, this,
            [] { QGuiApplication::clipboard()->setText(agentinstructions::instructionsText()); });
    auto* copyRow = new QHBoxLayout;
    copyRow->addStretch(1);
    copyRow->addWidget(copyInstructions);
    instructionsCard->addLayout(copyRow);

    m_instructionsTarget = new QComboBox(page);
    m_instructionsTarget->setObjectName(QStringLiteral("instructionsTarget"));
    m_instructionsTarget->setEditable(true);
    m_instructionsTarget->addItem(QStringLiteral("~/.codex/AGENTS.md"));
    m_instructionsTarget->addItem(QStringLiteral("~/.claude/CLAUDE.md"));
    m_instructionsTarget->addItem(QCoreApplication::translate("belka::app::SettingsView", kSpaceTargetLabel), QLatin1String(kSpaceTargetData));
    m_instructionsTarget->addItem(QCoreApplication::translate("belka::app::SettingsView", kOtherTargetLabel), QLatin1String(kOtherTargetData));
    QSettings stored(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    const QString lastTarget = stored.value(QLatin1String(kInstructionsTargetKey)).toString();
    int lastIndex = m_instructionsTarget->findData(lastTarget);
    if (lastIndex < 0 && lastTarget == QLatin1String(kLegacySpaceTargetLabel))
        lastIndex = m_instructionsTarget->findData(QLatin1String(kSpaceTargetData));
    if (lastIndex < 0)
        lastIndex = m_instructionsTarget->findText(lastTarget);
    m_instructionsTarget->setCurrentIndex(lastIndex);
    if (lastIndex < 0)
        m_instructionsTarget->setEditText(lastTarget);
    m_instructionsState = new QLabel(page);
    m_instructionsState->setObjectName(QStringLiteral("instructionsState"));
    auto* targetRow = new QHBoxLayout;
    targetRow->addWidget(m_instructionsTarget, 1);
    targetRow->addWidget(m_instructionsState);
    instructionsCard->addLayout(targetRow);

    m_instructionsRemove = new QPushButton(tr("Remove"), page);
    m_instructionsRemove->setObjectName(QStringLiteral("instructionsRemove"));
    m_instructionsRemove->setCursor(Qt::PointingHandCursor);
    m_instructionsInstall = new QPushButton(tr("Install"), page);
    m_instructionsInstall->setObjectName(QStringLiteral("instructionsInstall"));
    m_instructionsInstall->setCursor(Qt::PointingHandCursor);
    auto* buttonRow = new QHBoxLayout;
    buttonRow->addStretch(1);
    buttonRow->addWidget(m_instructionsRemove);
    buttonRow->addWidget(m_instructionsInstall);
    instructionsCard->addLayout(buttonRow);
    connect(m_instructionsInstall, &QPushButton::clicked, this, [this] { installInstructions(); });
    connect(m_instructionsRemove, &QPushButton::clicked, this, [this] { removeInstructions(); });
    connect(m_instructionsTarget, &QComboBox::activated, this, [this](int index) {
        if (m_instructionsTarget->itemData(index).toString() == QLatin1String(kOtherTargetData))
            chooseOtherInstructionsFile();
    });
    connect(m_instructionsTarget, &QComboBox::currentTextChanged, this, [this] { refreshInstructions(); });
    connect(m_instructionsTarget, &QComboBox::currentIndexChanged, this, [this] { refreshInstructions(); });
    refreshInstructions();

    auto* note = new QLabel(tr("Belka's MCP only works inside a Belka terminal, and each agent only sees the board of its own space."),
                            page);
    note->setProperty("dim", true);
    note->setWordWrap(true);
    root->addWidget(note);
    root->addStretch(1);
    return page;
}

QWidget* SettingsView::buildClaudeTab(QWidget* parent)
{
    return mcpSnippetBlock(tr("Run this command once, or ask the agent using the list above. It applies to all your projects."),
                        mcp::claudeAddCommandText(mcp::launcher()), parent);
}

void SettingsView::refreshServerStatus()
{
    if (!m_serverStatus)
        return;
    const bool connected = m_backend && m_backend->name() == QLatin1String("belka") && m_backend->isConnected();
    m_serverStatus->setText(connected ? tr("Belka server: connected")
                                      : tr("Belka server: disconnected"));
    m_serverStatus->setStyleSheet(connected ? QStringLiteral("color: #73BD79;")
                                            : QStringLiteral("color: #8A919C;"));
}

void SettingsView::refreshMcpStatus()
{
    if (mcp::installNeeded()) {
        m_mcpLine->setText(tr("MCP: not installed by install.sh yet"));
        m_mcpMissing->setVisible(true);
        return;
    }
    const mcp::Launcher launcher = mcp::launcher();
    m_mcpLine->setText(tr("MCP: %1").arg(mcp::commandText(launcher)));
    m_mcpMissing->setVisible(!mcp::isInstalled(launcher));
}

void SettingsView::refreshAgents()
{
    if (!m_agentRows)
        return;
    QLayout* rows = m_agentRows->layout();
    while (QLayoutItem* item = rows->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    if (!m_backend) {
        rows->addWidget(new QLabel(tr("No Belka server."), m_agentRows));
        return;
    }

    const model::Snapshot& snapshot = m_backend->snapshot();
    int shown = 0;
    for (const model::Agent& agent : snapshot.agents) {
        if (!agent.alive || agent.agent.isEmpty())
            continue;
        QString space = agent.workspaceId;
        for (const model::Workspace& workspace : snapshot.workspaces) {
            if (workspace.id == agent.workspaceId)
                space = workspace.label;
        }

        auto* row = new QWidget(m_agentRows);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        auto* name = new QLabel(QStringLiteral("%1 · %2").arg(space, agent.agent), row);
        auto* state = new QLabel(agent.mcpConnected ? tr("MCP connected")
                                                    : tr("MCP not connected"),
                                 row);
        state->setStyleSheet(agent.mcpConnected ? QStringLiteral("color: #73BD79;")
                                                : QStringLiteral("color: #E5A23B;"));
        line->addWidget(name, 1);
        line->addWidget(state);
        if (!agent.mcpConnected) {
            auto* send = new QPushButton(tr("Send to agent"), row);
            send->setCursor(Qt::PointingHandCursor);
            send->setEnabled(agent.status != model::AgentStatus::Blocked);
            const QString paneId = agent.paneId;
            connect(send, &QPushButton::clicked, this, [this, paneId] { emit mcpPromptRequested(paneId); });
            line->addWidget(send);
        }
        rows->addWidget(row);
        ++shown;
    }
    if (shown == 0)
        rows->addWidget(new QLabel(tr("No agent is open. The agents in the space appear here."), m_agentRows));
}

void SettingsView::setSpaceFolder(const QString& folder)
{
    if (m_spaceFolder == folder)
        return;
    m_spaceFolder = folder;
    refreshInstructions();
}

QString SettingsView::instructionsPath() const
{
    if (!m_instructionsTarget)
        return {};
    const int index = m_instructionsTarget->currentIndex();
    const QString text = m_instructionsTarget->currentText().trimmed();
    if (index >= 0 && text == m_instructionsTarget->itemText(index)) {
        const QString kind = m_instructionsTarget->itemData(index).toString();
        if (kind == QLatin1String(kOtherTargetData))
            return {};
        if (kind == QLatin1String(kSpaceTargetData))
            return m_spaceFolder.isEmpty() ? QString() : m_spaceFolder + QStringLiteral("/AGENTS.md");
    }
    return text.isEmpty() ? QString() : agentinstructions::expandHome(text);
}

void SettingsView::refreshInstructions()
{
    if (!m_instructionsState)
        return;
    const QString path = instructionsPath();
    const bool hasPath = !path.isEmpty();
    const agentinstructions::BlockState state = hasPath ? agentinstructions::blockState(agentinstructions::readFile(path))
                                                        : agentinstructions::BlockState::NotInstalled;
    m_instructionsInstall->setEnabled(hasPath);
    m_instructionsRemove->setEnabled(hasPath && state != agentinstructions::BlockState::NotInstalled);
    QString text;
    QString color;
    switch (state) {
    case agentinstructions::BlockState::Installed:
        text = tr("installed");
        color = QStringLiteral("#73BD79");
        break;
    case agentinstructions::BlockState::Outdated:
        text = tr("outdated");
        color = QStringLiteral("#E5A23B");
        break;
    case agentinstructions::BlockState::NotInstalled:
        text = hasPath ? tr("not installed") : tr("choose a target");
        color = QStringLiteral("#8A919C");
        break;
    }
    if (!hasPath && m_instructionsTarget->currentIndex() >= 0
        && m_instructionsTarget->itemData(m_instructionsTarget->currentIndex()).toString() == QLatin1String(kSpaceTargetData))
        text = tr("choose a space in the Console");
    m_instructionsState->setText(text);
    m_instructionsState->setStyleSheet(QStringLiteral("color: %1;").arg(color));
}

void SettingsView::installInstructions()
{
    const QString path = instructionsPath();
    if (path.isEmpty())
        return;
    const QString next = agentinstructions::installBlock(agentinstructions::readFile(path));
    if (!confirmInstructions(tr("Write Belka's instructions to %1?"), path,
                             agentinstructions::blockText()))
        return;
    writeInstructions(path, next);
}

void SettingsView::removeInstructions()
{
    const QString path = instructionsPath();
    if (path.isEmpty())
        return;
    const QString current = agentinstructions::readFile(path);
    if (agentinstructions::blockState(current) == agentinstructions::BlockState::NotInstalled)
        return;
    if (!confirmInstructions(tr("Remove Belka's block from %1?"), path,
                             agentinstructions::blockText()))
        return;
    writeInstructions(path, agentinstructions::removeBlock(current));
}

void SettingsView::writeInstructions(const QString& path, const QString& content)
{
    QString error;
    if (!agentinstructions::writeFile(path, content, &error)) {
        showNotice(this, tr("Agent instructions"), error, DialogTone::Warning);
        return;
    }
    QSettings stored(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    const int index = m_instructionsTarget->currentIndex();
    const QString text = m_instructionsTarget->currentText().trimmed();
    const QString kind = index >= 0 && text == m_instructionsTarget->itemText(index)
        ? m_instructionsTarget->itemData(index).toString()
        : QString();
    stored.setValue(QLatin1String(kInstructionsTargetKey), kind.isEmpty() ? text : kind);
    refreshInstructions();
}

bool SettingsView::confirmInstructions(const QString& question, const QString& path, const QString& preview)
{
    ConfirmRequest request;
    request.title = tr("Agent instructions");
    request.text = question.arg(path);
    request.informative = tr("Only the part between Belka's markers changes. The rest of the file stays as it is.");
    request.detail = preview;
    request.confirmText = tr("Confirm");
    request.tone = DialogTone::Warning;
    return askConfirmation(this, request);
}

void SettingsView::chooseOtherInstructionsFile()
{
    const QString chosen = QFileDialog::getSaveFileName(this, tr("Choose the instructions file"),
                                                        QDir::homePath() + QStringLiteral("/AGENTS.md"),
                                                        tr("Markdown (*.md);;All files (*)"));
    if (!chosen.isEmpty())
        m_instructionsTarget->setEditText(chosen);
}

void SettingsView::confirmShutdown()
{
    const QString title = tr("Stop server");
    ConfirmRequest request;
    request.title = title;
    request.text = tr("All server terminals will be closed.");
    request.confirmText = title;
    request.tone = DialogTone::Danger;
    if (!askConfirmation(this, request))
        return;
    QPointer<SettingsView> guard(this);
    m_backend->shutdownServer([guard, title](bool ok, const QString&, const QString& error) {
        if (!ok && guard)
            showNotice(guard, title, error, DialogTone::Warning);
    });
}

}
