#include "boardview.h"

#include "backend/agentbackend.h"
#include "noteitem.h"
#include "noteread.h"
#include "app/dialogframe.h"
#include "app/markdown.h"
#include "theme/theme.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QEvent>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QHash>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSet>
#include <QSettings>
#include <QTextBlock>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace belka::app {

namespace {

constexpr int kStepX = protocol::kNoteWidth + protocol::kNoteGap;
constexpr int kStepY = protocol::kNoteHeight + protocol::kNoteGap;
constexpr int kDefaultPanelWidth = 340;
constexpr int kMinPanelWidth = 300;
constexpr int kMaxPanelPercent = 60;
constexpr int kDoneListMaxHeight = 420;
constexpr int kPanelHandleWidth = 6;
constexpr const char* kPanelWidthKey = "board/panelWidth";
constexpr int kUndoMs = 10000;
constexpr int kToastMs = 6000;
constexpr int kSaveDelayMs = 1500;
constexpr int kDotSpacing = 24;
constexpr int kChipsHeight = 30;
constexpr int kChipsMinWidth = 180;
constexpr int kStripMargin = 12;
constexpr int kStripScrollAllowance = 10;
constexpr const char* kUserAuthor = "user";

QString needsServerText()
{
    return QCoreApplication::translate("belka::app::BoardView", "The board needs the Belka server (Settings → Terminal server).");
}

QString generalBoardId()
{
    return QString::fromLatin1(protocol::kGeneralBoard);
}

QColor statusColor(model::AgentStatus status)
{
    switch (status) {
    case model::AgentStatus::Working: return theme::statusWorking;
    case model::AgentStatus::Blocked: return theme::statusBlocked;
    case model::AgentStatus::Done: return theme::statusDone;
    case model::AgentStatus::Idle:
    case model::AgentStatus::Unknown: return theme::statusIdle;
    }
    return theme::statusIdle;
}

QString postItCount(int count)
{
    if (count == 0)
        return QCoreApplication::translate("belka::app::BoardView", "0 post-its");
    return QCoreApplication::translate("belka::app::BoardView", "%n post-it(s)", nullptr, count);
}

bool sameContent(const protocol::Note& a, const protocol::Note& b)
{
    return a.title == b.title && a.body == b.body && a.color == b.color && a.tags == b.tags && a.links == b.links
        && a.assignee == b.assignee;
}

void clearLayout(QLayout* layout)
{
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget())
            widget->deleteLater();
        delete item;
    }
}

QToolButton* makeChip(const QString& text, const QString& objectName, QWidget* parent)
{
    auto* chip = new QToolButton(parent);
    chip->setText(text);
    chip->setObjectName(objectName);
    chip->setProperty("chip", true);
    chip->setCheckable(true);
    return chip;
}

QToolButton* makeTextButton(const QString& text, const QString& objectName, QWidget* parent)
{
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setObjectName(objectName);
    button->setProperty("textButton", true);
    return button;
}

QFrame* makeCapsule(const QString& objectName, const QList<QWidget*>& parts, QWidget* parent)
{
    auto* capsule = new QFrame(parent);
    capsule->setObjectName(objectName);
    auto* layout = new QHBoxLayout(capsule);
    layout->setContentsMargins(12, 7, 12, 7);
    layout->setSpacing(10);
    for (QWidget* part : parts)
        layout->addWidget(part);
    auto* shadow = new QGraphicsDropShadowEffect(capsule);
    shadow->setBlurRadius(16);
    shadow->setOffset(0, 6);
    shadow->setColor(QColor(0, 0, 0, 110));
    capsule->setGraphicsEffect(shadow);
    return capsule;
}

QString authorFilterText(const QString& filter)
{
    if (filter == QLatin1String("agents"))
        return QCoreApplication::translate("belka::app::BoardView", "author: agents");
    if (filter == QLatin1String(kUserAuthor))
        return QCoreApplication::translate("belka::app::BoardView", "author: person");
    return QCoreApplication::translate("belka::app::BoardView", "author: everyone");
}

QString formatStamp(const QString& iso)
{
    const QDateTime when = QDateTime::fromString(iso, Qt::ISODate);
    return when.isValid() ? when.toLocalTime().toString(QStringLiteral("dd/MM HH:mm")) : iso;
}

QString datesText(const protocol::Note& note)
{
    QStringList parts;
    if (!note.createdAt.isEmpty())
        parts << QCoreApplication::translate("belka::app::BoardView", "created %1").arg(formatStamp(note.createdAt));
    if (!note.updatedAt.isEmpty() && note.updatedAt != note.createdAt)
        parts << QCoreApplication::translate("belka::app::BoardView", "edited %1").arg(formatStamp(note.updatedAt));
    return parts.join(QStringLiteral(" · "));
}

QString boardStyleSheet()
{
    return QStringLiteral(R"(
        #boardBar { background: #2B2D30; border-bottom: 1px solid #393B40; }
        #chipsScroll, #chipsScroll > QWidget#qt_scrollarea_viewport, #chipRow,
        #tagScroll, #tagScroll > QWidget#qt_scrollarea_viewport, #tagRow { background: transparent; border: none; }
        QLineEdit, QPlainTextEdit {
            background: #1E1F22; color: #C8CCD4; border: 1px solid #393B40; border-radius: 4px;
            padding: 4px 8px; selection-background-color: %1; selection-color: %2;
        }
        QLabel, QCheckBox { color: #C8CCD4; background: transparent; }
        QToolButton[chip="true"] {
            border: 1px solid #393B40; border-radius: 10px; padding: 2px 9px; color: #7F8691;
            background: transparent; font-size: 12px;
        }
        QToolButton[chip="true"]:hover { color: #C8CCD4; }
        QToolButton[chip="true"]:checked { border-color: %1; color: #C8CCD4; }
        QToolButton[textButton="true"] {
            border: none; background: transparent; color: #C8CCD4; padding: 4px 6px; text-align: left;
        }
        QToolButton[textButton="true"]:hover { background: #393B40; border-radius: 4px; }
        #linkRows QToolButton[textButton="true"] { color: %1; }
        #addNote { background: %1; color: %2; border: none; border-radius: 4px; padding: 5px 12px;
                   font-weight: bold; }
        #addNote:disabled { background: #343B47; color: #7F8691; }
        #organizeNotes { background: #343B47; color: #C8CCD4; border: none; border-radius: 4px; padding: 5px 12px; }
        #organizeNotes:hover { background: #4A5466; }
        #boardScroll { background: #1E1F22; border: none; }
        #boardUnsupported { color: #7F8691; background: #1E1F22; padding: 24px; }
        #boardFooter { background: #2B2D30; border-top: 1px solid #393B40; }
        #sectionBar, #queueFrame { background: #1E1F22; border: none; }
        #queueScroll, #queueScroll > QWidget#qt_scrollarea_viewport { background: #23252A; }
        #queueScroll { border: 1px solid #393B40; border-radius: 8px; }
        #queueRow { background: #23252A; }
        QLabel#sectionTitle { color: #DFE1E5; font-weight: bold; font-size: 12.5px; }
        QLabel#sectionCount, QLabel#sectionHint { color: #7F8691; font-size: 11.5px; }
        QLabel#queueEmpty { color: #7F8691; font-size: 12px; }
        QLabel#queueSlot { color: %1; font-size: 12px; background: %3;
                           border: 2px dashed %1; border-radius: 4px; }
        QLabel#queueLabel { color: #C8CCD4; font-weight: bold; }
        #dequeueNote { background: #343B47; color: #C8CCD4; border: none; border-radius: 4px; padding: 5px 12px; }
        #dequeueNote:hover { background: #4A5466; }
        #undoCapsule, #toastCapsule { background: #3A3E46; border-radius: 6px; }
        #undoCapsule QLabel, #toastCapsule QLabel { color: #C8CCD4; background: transparent; }
        #toastDot { background: #73BD79; border-radius: 4px; }
        #undoButton { color: %1; font-weight: bold; background: transparent; border: none; padding: 0 2px; }
        #notePanel { background: #2B2D30; border-left: 1px solid #393B40; }
        #notePanelScroll, #notePanelScroll > QWidget, #notePanelContent { background: transparent; }
        QLabel#fieldLabel, QLabel#fieldHint, QLabel#noteAuthor, QLabel#noteDates { color: #7F8691; font-size: 11.5px; }
        #noteTitle { font-weight: bold; font-size: 14px; }
        #noteDoneButton { background: #2E5B3A; color: #FFFFFF; border: none; border-radius: 4px; padding: 6px 14px;
                          font-weight: bold; }
        #noteDoneButton:hover { background: #3A7049; }
        QLabel#saveStatus { color: #7F8691; font-size: 11.5px; }
        QLabel#saveStatus[error="true"] { color: #E06C6C; }
        #doneListButton { background: transparent; color: #7F8691; border: none; padding: 5px 4px; }
        #doneListButton:hover { color: #C8CCD4; }
        QFrame#doneRow { background: #23252A; border: 1px solid #393B40; border-radius: 6px; }
        QLabel#doneTitle { color: #DFE1E5; font-weight: bold; }
        QLabel#doneMeta { color: #7F8691; font-size: 11.5px; }
        QScrollBar:vertical { background: transparent; width: 8px; margin: 0; }
        QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; }
        QScrollBar::handle:vertical { background: #4A4D52; border-radius: 4px; min-height: 24px; }
        QScrollBar::handle:horizontal { background: #4A4D52; border-radius: 4px; min-width: 24px; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; border: none; background: none; }
        QScrollBar::add-page, QScrollBar::sub-page { background: none; }
    )")
        .arg(theme::accent().name())
        .arg(theme::accentText().name())
        .arg(theme::css(theme::accentSoft()))
        + theme::comboStyleSheet();
}

}

struct BoardView::Private {
    backend::AgentBackend* backend = nullptr;
    model::Snapshot snapshot;
    bool active = false;
    bool attention = false;
    QString boardId = generalBoardId();
    QList<protocol::Note> notes;
    QHash<QString, NoteItem*> items;
    QString selectedId;
    QString filterTag;
    QString filterAuthor;
    QString filterText;
    QString undoToken;
    QString undoTitle;

    QComboBox* boardBox = nullptr;
    QWidget* chips = nullptr;
    QButtonGroup* chipGroup = nullptr;
    QToolButton* authorChip = nullptr;
    QLineEdit* search = nullptr;
    QPushButton* addButton = nullptr;
    QPushButton* organizeButton = nullptr;
    QScrollArea* chipsScroll = nullptr;
    QScrollArea* scroll = nullptr;
    QWidget* mural = nullptr;
    QLabel* unsupported = nullptr;
    QFrame* footer = nullptr;
    QFrame* undoCapsule = nullptr;
    QLabel* undoLabel = nullptr;
    QPushButton* undoButton = nullptr;
    QFrame* toastCapsule = nullptr;
    QLabel* toastDot = nullptr;
    QLabel* toast = nullptr;
    QTimer* undoTimer = nullptr;
    QTimer* toastTimer = nullptr;
    QString pendingToast;
    int pendingToastCount = 0;

    QFrame* panel = nullptr;
    QWidget* panelHandle = nullptr;
    NoteReadView* readView = nullptr;
    int panelWidth = kDefaultPanelWidth;
    QLineEdit* titleEdit = nullptr;
    QPlainTextEdit* bodyEdit = nullptr;
    QButtonGroup* colorGroup = nullptr;
    QCheckBox* noteLocked = nullptr;
    QString lockPendingId;
    QPushButton* doneButton = nullptr;
    QWidget* tagChips = nullptr;
    QLineEdit* tagInput = nullptr;
    QWidget* linkRows = nullptr;
    QLineEdit* linkInput = nullptr;
    QComboBox* assigneeBox = nullptr;
    QLabel* authorLabel = nullptr;
    QLabel* datesLabel = nullptr;
    int dragStartX = 0;
    int dragStartWidth = 0;

    QWidget* queueHeader = nullptr;
    QLabel* queueCount = nullptr;
    QWidget* queueFrame = nullptr;
    QScrollArea* queueScroll = nullptr;
    QWidget* queueRow = nullptr;
    QLabel* queueEmpty = nullptr;
    QLabel* queueSlot = nullptr;
    QWidget* ideasHeader = nullptr;
    QLabel* ideasCount = nullptr;
    QString dragId;
    QPoint dragPointer;
    QPoint dragGrab;
    bool dragging = false;
    int dropGap = -1;
    bool queueHover = false;
    QLabel* queueLabel = nullptr;
    QPushButton* dequeueButton = nullptr;

    QLabel* saveStatus = nullptr;
    QTimer* saveTimer = nullptr;
    QString lastSaved;
    int savesInFlight = 0;
    QSet<QString> unsavedIds;
    QString freshNoteId;
    bool closeWatched = false;
    QPushButton* doneListButton = nullptr;
    QList<protocol::Note> doneNotes;
};

BoardView::BoardView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    buildUi();

    d->undoTimer = new QTimer(this);
    d->undoTimer->setSingleShot(true);
    d->undoTimer->setInterval(kUndoMs);
    connect(d->undoTimer, &QTimer::timeout, this, [this] { hideUndo(); });

    d->toastTimer = new QTimer(this);
    d->toastTimer->setSingleShot(true);
    d->toastTimer->setInterval(kToastMs);
    connect(d->toastTimer, &QTimer::timeout, this, [this] {
        d->toast->setVisible(false);
        updateFooter();
    });

    d->saveTimer = new QTimer(this);
    d->saveTimer->setSingleShot(true);
    d->saveTimer->setInterval(kSaveDelayMs);
    connect(d->saveTimer, &QTimer::timeout, this, [this] { commitPanel(); });

    setUnsupported(false);
    closePanel();

    d->readView = new NoteReadView(this);
    connect(d->readView, &NoteReadView::editRequested, this, [this](const QString& id) { openPanel(id, false); });
    connect(d->readView, &NoteReadView::doneRequested, this, [this](const QString& id) { doneNote(id); });
}

BoardView::~BoardView() = default;

void BoardView::buildUi()
{
    setObjectName(QStringLiteral("boardView"));
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet(boardStyleSheet());
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this,
            [this] { setStyleSheet(boardStyleSheet()); });

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* column = new QWidget;
    auto* columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->setSpacing(0);

    auto* bar = new QWidget;
    bar->setObjectName(QStringLiteral("boardBar"));
    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(10, 6, 10, 6);
    barLayout->setSpacing(8);

    d->boardBox = new QComboBox;
    d->boardBox->setObjectName(QStringLiteral("boardSelect"));
    d->boardBox->setMinimumWidth(120);
    barLayout->addWidget(d->boardBox);
    connect(d->boardBox, &QComboBox::currentIndexChanged, this, [this](int) {
        const QString id = d->boardBox->currentData().toString();
        if (id.isEmpty() || id == d->boardId)
            return;
        closePanel();
        d->boardId = id;
        loadBoard();
    });

    d->chipsScroll = new QScrollArea;
    d->chipsScroll->setObjectName(QStringLiteral("chipsScroll"));
    d->chipsScroll->setWidgetResizable(true);
    d->chipsScroll->setFrameShape(QFrame::NoFrame);
    d->chipsScroll->setFixedHeight(kChipsHeight + kStripScrollAllowance);
    d->chipsScroll->setMinimumWidth(kChipsMinWidth);
    d->chipsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    d->chipsScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d->chips = new QWidget;
    d->chips->setObjectName(QStringLiteral("chipRow"));
    auto* chipsLayout = new QHBoxLayout(d->chips);
    chipsLayout->setContentsMargins(0, 0, 0, 0);
    chipsLayout->setSpacing(4);
    d->chipGroup = new QButtonGroup(this);
    d->chipGroup->setExclusive(true);
    d->chipsScroll->setWidget(d->chips);
    barLayout->addWidget(d->chipsScroll, 1);

    d->authorChip = makeChip(authorFilterText(QString()), QStringLiteral("authorFilter"), bar);
    barLayout->addWidget(d->authorChip);
    connect(d->authorChip, &QToolButton::clicked, this, [this] {
        const QStringList filters{QString(), QStringLiteral("agents"), QString::fromLatin1(kUserAuthor)};
        d->filterAuthor = filters.at((filters.indexOf(d->filterAuthor) + 1) % filters.size());
        d->authorChip->setText(authorFilterText(d->filterAuthor));
        d->authorChip->setChecked(!d->filterAuthor.isEmpty());
        applyFilters();
    });

    d->search = new QLineEdit;
    d->search->setObjectName(QStringLiteral("boardSearch"));
    d->search->setPlaceholderText(tr("Search"));
    d->search->setClearButtonEnabled(true);
    d->search->setMinimumWidth(120);
    barLayout->addWidget(d->search);
    connect(d->search, &QLineEdit::textChanged, this, [this](const QString& text) {
        d->filterText = text.trimmed();
        applyFilters();
    });

    d->doneListButton = new QPushButton(tr("Completed (0)"));
    d->doneListButton->setObjectName(QStringLiteral("doneListButton"));
    d->doneListButton->setCursor(Qt::PointingHandCursor);
    barLayout->addWidget(d->doneListButton);
    connect(d->doneListButton, &QPushButton::clicked, this, [this] { showDoneList(); });

    d->organizeButton = new QPushButton(tr("Organize"));
    d->organizeButton->setObjectName(QStringLiteral("organizeNotes"));
    barLayout->addWidget(d->organizeButton);
    connect(d->organizeButton, &QPushButton::clicked, this, [this] { organizeNotes(); });

    d->addButton = new QPushButton(tr("+ Post-it"));
    d->addButton->setObjectName(QStringLiteral("addNote"));
    barLayout->addWidget(d->addButton);
    connect(d->addButton, &QPushButton::clicked, this, [this] { addNote(); });
    columnLayout->addWidget(bar);

    auto makeHeader = [column](const QString& title, QLabel*& count, const QString& hint) {
        auto* header = new QWidget(column);
        header->setObjectName(QStringLiteral("sectionBar"));
        auto* row = new QHBoxLayout(header);
        row->setContentsMargins(14, 8, 14, 4);
        row->setSpacing(8);
        auto* titleLabel = new QLabel(title);
        titleLabel->setObjectName(QStringLiteral("sectionTitle"));
        row->addWidget(titleLabel);
        count = new QLabel;
        count->setObjectName(QStringLiteral("sectionCount"));
        row->addWidget(count);
        if (hint.isEmpty()) {
            row->addStretch(1);
        } else {
            auto* hintLabel = new QLabel(hint);
            hintLabel->setObjectName(QStringLiteral("sectionHint"));
            hintLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            hintLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            row->addWidget(hintLabel, 1);
        }
        return header;
    };

    d->queueHeader = makeHeader(tr("Prioritized"), d->queueCount,
                                tr("drag a post-it here: it goes to the end · inside the strip, it changes the order"));
    columnLayout->addWidget(d->queueHeader);

    d->queueRow = new QWidget;
    d->queueRow->setObjectName(QStringLiteral("queueRow"));
    d->queueRow->setFixedHeight(NoteItem::kHeight + 2 * kStripMargin);
    d->queueEmpty = new QLabel(tr("Drag a post-it here to prioritize it"), d->queueRow);
    d->queueEmpty->setObjectName(QStringLiteral("queueEmpty"));
    d->queueEmpty->setAlignment(Qt::AlignCenter);
    d->queueSlot = new QLabel(d->queueRow);
    d->queueSlot->setObjectName(QStringLiteral("queueSlot"));
    d->queueSlot->setAlignment(Qt::AlignCenter);
    d->queueSlot->hide();
    d->queueScroll = new QScrollArea;
    d->queueScroll->setObjectName(QStringLiteral("queueScroll"));
    d->queueScroll->setWidgetResizable(false);
    d->queueScroll->setFrameShape(QFrame::NoFrame);
    d->queueScroll->setFixedHeight(NoteItem::kHeight + 2 * kStripMargin + kStripScrollAllowance);
    d->queueScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    d->queueScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d->queueScroll->setWidget(d->queueRow);
    d->queueFrame = new QWidget;
    d->queueFrame->setObjectName(QStringLiteral("queueFrame"));
    auto* queueLayout = new QVBoxLayout(d->queueFrame);
    queueLayout->setContentsMargins(12, 0, 12, 8);
    queueLayout->addWidget(d->queueScroll);
    columnLayout->addWidget(d->queueFrame);

    d->ideasHeader = makeHeader(tr("Ideas"), d->ideasCount, QString());
    columnLayout->addWidget(d->ideasHeader);

    d->mural = new QWidget;
    d->mural->setObjectName(QStringLiteral("boardMural"));
    d->mural->installEventFilter(this);
    d->mural->resize(900, 600);
    d->scroll = new QScrollArea;
    d->scroll->setObjectName(QStringLiteral("boardScroll"));
    d->scroll->setWidgetResizable(false);
    d->scroll->setFrameShape(QFrame::NoFrame);
    d->scroll->setWidget(d->mural);
    d->scroll->viewport()->installEventFilter(this);
    columnLayout->addWidget(d->scroll, 1);

    d->unsupported = new QLabel(tr("The board needs the Belka server (Settings → Terminal server)."));
    d->unsupported->setObjectName(QStringLiteral("boardUnsupported"));
    d->unsupported->setAlignment(Qt::AlignCenter);
    d->unsupported->setWordWrap(true);
    columnLayout->addWidget(d->unsupported, 1);

    d->footer = new QFrame;
    d->footer->setObjectName(QStringLiteral("boardFooter"));
    auto* footerLayout = new QVBoxLayout(d->footer);
    footerLayout->setContentsMargins(0, 10, 0, 10);
    footerLayout->setSpacing(0);
    auto addCentered = [footerLayout](QWidget* capsule) {
        auto* row = new QHBoxLayout;
        row->addStretch(1);
        row->addWidget(capsule);
        row->addStretch(1);
        footerLayout->addLayout(row);
    };

    d->undoLabel = new QLabel;
    d->undoLabel->setObjectName(QStringLiteral("undoLabel"));
    d->undoLabel->setTextFormat(Qt::RichText);
    d->undoButton = new QPushButton(tr("Undo"));
    d->undoButton->setObjectName(QStringLiteral("undoButton"));
    d->undoButton->setFlat(true);
    connect(d->undoButton, &QPushButton::clicked, this, [this] { undoDone(); });
    d->undoCapsule = makeCapsule(QStringLiteral("undoCapsule"), {d->undoLabel, d->undoButton}, d->footer);
    addCentered(d->undoCapsule);

    d->toastDot = new QLabel;
    d->toastDot->setObjectName(QStringLiteral("toastDot"));
    d->toastDot->setFixedSize(8, 8);
    d->toast = new QLabel;
    d->toast->setObjectName(QStringLiteral("agentToast"));
    d->toastCapsule = makeCapsule(QStringLiteral("toastCapsule"), {d->toastDot, d->toast}, d->footer);
    addCentered(d->toastCapsule);

    d->undoLabel->hide();
    d->undoButton->hide();
    d->toast->hide();
    d->undoCapsule->hide();
    d->toastCapsule->hide();
    d->footer->hide();
    columnLayout->addWidget(d->footer);

    root->addWidget(column, 1);

    buildPanel();
    d->panelHandle = new QWidget;
    d->panelHandle->setObjectName(QStringLiteral("notePanelHandle"));
    d->panelHandle->setFixedWidth(kPanelHandleWidth);
    d->panelHandle->setCursor(Qt::SplitHCursor);
    d->panelHandle->installEventFilter(this);
    d->panelHandle->hide();
    root->addWidget(d->panelHandle);
    root->addWidget(d->panel);
    d->queueScroll->viewport()->installEventFilter(this);
    installEventFilter(this);
}

void BoardView::buildPanel()
{
    d->panel = new QFrame;
    d->panel->setObjectName(QStringLiteral("notePanel"));
    d->panelWidth = QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide"))
                        .value(QLatin1String(kPanelWidthKey), kDefaultPanelWidth).toInt();
    d->panel->setFixedWidth(d->panelWidth);

    auto* panelLayout = new QVBoxLayout(d->panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    auto* panelScroll = new QScrollArea;
    panelScroll->setObjectName(QStringLiteral("notePanelScroll"));
    panelScroll->setWidgetResizable(true);
    panelScroll->setFrameShape(QFrame::NoFrame);
    panelScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panelLayout->addWidget(panelScroll);

    auto* content = new QWidget;
    content->setObjectName(QStringLiteral("notePanelContent"));
    panelScroll->setWidget(content);

    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);

    auto addLabel = [&](const QString& text) {
        auto* label = new QLabel(text);
        label->setObjectName(QStringLiteral("fieldLabel"));
        layout->addWidget(label);
    };

    addLabel(tr("Title"));
    d->titleEdit = new QLineEdit;
    d->titleEdit->setObjectName(QStringLiteral("noteTitle"));
    layout->addWidget(d->titleEdit);
    connect(d->titleEdit, &QLineEdit::editingFinished, this, [this] { commitPanel(); });

    addLabel(tr("Text"));
    d->bodyEdit = new QPlainTextEdit;
    d->bodyEdit->setObjectName(QStringLiteral("noteBody"));
    d->bodyEdit->setMinimumHeight(110);
    d->bodyEdit->installEventFilter(this);
    d->bodyEdit->viewport()->installEventFilter(this);
    d->bodyEdit->viewport()->setMouseTracking(true);
    layout->addWidget(d->bodyEdit, 1);
    connect(d->titleEdit, &QLineEdit::textChanged, this, [this] { onPanelEdited(); });
    connect(d->bodyEdit, &QPlainTextEdit::textChanged, this, [this] { onPanelEdited(); });

    addLabel(tr("Color"));
    auto* colorRow = new QHBoxLayout;
    colorRow->setSpacing(6);
    d->colorGroup = new QButtonGroup(this);
    d->colorGroup->setExclusive(true);
    for (const QString& name : noteColorNames()) {
        auto* swatch = new QToolButton;
        swatch->setObjectName(QStringLiteral("color-%1").arg(name));
        swatch->setCheckable(true);
        swatch->setFixedSize(22, 22);
        swatch->setStyleSheet(QStringLiteral(
            "QToolButton { background: %1; border: 1px solid #1E1F22; border-radius: 4px; }"
            "QToolButton:checked { border: 2px solid #FFFFFF; }")
                                  .arg(noteColorFor(name).name()));
        d->colorGroup->addButton(swatch);
        colorRow->addWidget(swatch);
        connect(swatch, &QToolButton::clicked, this, [this, name] {
            const protocol::Note* note = findNote(d->selectedId);
            if (!note)
                return;
            protocol::Note edited = *note;
            edited.color = name;
            saveNote(edited);
        });
    }
    colorRow->addStretch(1);
    layout->addLayout(colorRow);

    d->noteLocked = new QCheckBox(tr("Lock for agents"));
    d->noteLocked->setObjectName(QStringLiteral("noteLocked"));
    layout->addWidget(d->noteLocked);
    auto* lockHint = new QLabel(tr("Agents cannot read or change this post-it. Do not use it to store passwords."));
    lockHint->setObjectName(QStringLiteral("fieldHint"));
    lockHint->setWordWrap(true);
    layout->addWidget(lockHint);
    connect(d->noteLocked, &QCheckBox::clicked, this, [this](bool checked) { setNoteLocked(checked); });

    d->queueLabel = new QLabel;
    d->queueLabel->setObjectName(QStringLiteral("queueLabel"));
    d->queueLabel->hide();
    layout->addWidget(d->queueLabel);
    d->dequeueButton = new QPushButton(tr("Remove from queue"));
    d->dequeueButton->setObjectName(QStringLiteral("dequeueNote"));
    d->dequeueButton->hide();
    layout->addWidget(d->dequeueButton);
    connect(d->dequeueButton, &QPushButton::clicked, this, [this] {
        if (findNote(d->selectedId))
            dropFromQueue(d->selectedId, freePosition());
    });

    addLabel(tr("Tags"));
    auto* tagScroll = new QScrollArea;
    tagScroll->setWidgetResizable(true);
    tagScroll->setFrameShape(QFrame::NoFrame);
    tagScroll->setFixedHeight(kChipsHeight);
    tagScroll->setObjectName(QStringLiteral("tagScroll"));
    tagScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d->tagChips = new QWidget;
    d->tagChips->setObjectName(QStringLiteral("tagRow"));
    auto* tagChipsLayout = new QHBoxLayout(d->tagChips);
    tagChipsLayout->setContentsMargins(0, 0, 0, 0);
    tagChipsLayout->setSpacing(4);
    tagScroll->setWidget(d->tagChips);
    layout->addWidget(tagScroll);
    d->tagInput = new QLineEdit;
    d->tagInput->setObjectName(QStringLiteral("tagInput"));
    d->tagInput->setPlaceholderText(tr("+ tag"));
    layout->addWidget(d->tagInput);
    connect(d->tagInput, &QLineEdit::returnPressed, this, [this] {
        const QString text = d->tagInput->text().trimmed();
        d->tagInput->clear();
        const protocol::Note* note = findNote(d->selectedId);
        if (!note || text.isEmpty() || note->tags.contains(text))
            return;
        setTags(note->tags + QStringList{text});
    });

    addLabel(tr("Assignee"));
    d->assigneeBox = new QComboBox;
    d->assigneeBox->setObjectName(QStringLiteral("assigneeBox"));
    layout->addWidget(d->assigneeBox);
    connect(d->assigneeBox, &QComboBox::activated, this, [this](int index) {
        const protocol::Note* note = findNote(d->selectedId);
        if (!note)
            return;
        protocol::Note edited = *note;
        edited.assignee = d->assigneeBox->itemData(index).toString();
        saveNote(edited);
    });

    addLabel(tr("Links"));
    d->linkRows = new QWidget;
    auto* linkLayout = new QVBoxLayout(d->linkRows);
    linkLayout->setContentsMargins(0, 0, 0, 0);
    linkLayout->setSpacing(2);
    layout->addWidget(d->linkRows);
    d->linkInput = new QLineEdit;
    d->linkInput->setObjectName(QStringLiteral("linkInput"));
    d->linkInput->setPlaceholderText(tr("+ link (worktree:<path>, terminal:<id> or URL)"));
    layout->addWidget(d->linkInput);
    connect(d->linkInput, &QLineEdit::returnPressed, this, [this] {
        const QString text = d->linkInput->text().trimmed();
        d->linkInput->clear();
        const protocol::Note* note = findNote(d->selectedId);
        if (!note || text.isEmpty())
            return;
        setLinks(note->links + QStringList{text});
    });

    d->authorLabel = new QLabel;
    d->authorLabel->setObjectName(QStringLiteral("noteAuthor"));
    layout->addWidget(d->authorLabel);
    d->saveStatus = new QLabel;
    d->saveStatus->setObjectName(QStringLiteral("saveStatus"));
    d->saveStatus->hide();
    layout->addWidget(d->saveStatus);
    d->doneButton = new QPushButton(tr("Complete"));
    d->doneButton->setObjectName(QStringLiteral("noteDoneButton"));
    d->doneButton->setToolTip(tr("Marks it as done and removes the post-it from the board"));
    d->doneButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(d->doneButton);
    connect(d->doneButton, &QPushButton::clicked, this, [this] {
        const QString id = d->selectedId;
        if (!id.isEmpty())
            doneNote(id);
    });
    d->datesLabel = new QLabel;
    d->datesLabel->setObjectName(QStringLiteral("noteDates"));
    layout->addWidget(d->datesLabel);

    d->panel->hide();
}

void BoardView::setBackend(backend::AgentBackend* agentBackend)
{
    if (d->backend)
        disconnect(d->backend, nullptr, this, nullptr);
    d->backend = agentBackend;
    if (!d->backend)
        return;
    connectBackend();
    loadBoard();
}

void BoardView::connectBackend()
{
    connect(d->backend, &backend::AgentBackend::noteChanged, this, &BoardView::onNoteChanged);
    connect(d->backend, &backend::AgentBackend::noteDone, this, &BoardView::onNoteDone);
}

void BoardView::setSnapshot(const model::Snapshot& snapshot)
{
    d->snapshot = snapshot;
    rebuildBoardBox();
    rebuildItems();
    if (!d->selectedId.isEmpty())
        refreshPanel();
}

void BoardView::setAgentsChanged(const model::Snapshot& snapshot, const QSet<QString>& paneIds)
{
    d->snapshot = snapshot;
    for (const protocol::Note& note : d->notes) {
        const QString who = note.assignee.isEmpty() ? note.author : note.assignee;
        NoteItem* item = d->items.value(note.id);
        if (!item || !paneIds.contains(who))
            continue;
        QColor dot;
        item->setOwner(ownerText(note, &dot), dot);
    }
}

void BoardView::rebuildBoardBox()
{
    QSignalBlocker blocker(d->boardBox);
    const QString previous = d->boardId;
    d->boardBox->clear();
    d->boardBox->addItem(tr("General"), generalBoardId());
    for (const model::Workspace& workspace : d->snapshot.workspaces)
        d->boardBox->addItem(workspace.label.isEmpty() ? workspace.id : workspace.label, workspace.id);
    const int index = d->boardBox->findData(previous);
    d->boardBox->setCurrentIndex(index < 0 ? 0 : index);
    const QString current = d->boardBox->currentData().toString();
    if (current != previous) {
        closePanel();
        d->boardId = current;
        blocker.unblock();
        loadBoard();
    }
}

void BoardView::selectSpace(const QString& workspaceId)
{
    const int index = d->boardBox->findData(workspaceId);
    if (index >= 0)
        d->boardBox->setCurrentIndex(index);
}

void BoardView::setActive(bool active)
{
    d->active = active;
    if (!active) {
        flushEdits();
        return;
    }
    if (!d->closeWatched && window() != this) {
        window()->installEventFilter(this);
        d->closeWatched = true;
    }
    if (d->pendingToastCount > 0) {
        const int others = d->pendingToastCount - 1;
        showToast(others > 0 ? QStringLiteral("%1 (+%2)").arg(d->pendingToast).arg(others) : d->pendingToast);
        d->pendingToast.clear();
        d->pendingToastCount = 0;
    }
    if (d->attention) {
        d->attention = false;
        emit attentionChanged(false);
    }
    loadBoard();
}

bool BoardView::hasAttention() const
{
    return d->attention;
}

void BoardView::markAttention()
{
    if (d->active || d->attention)
        return;
    d->attention = true;
    emit attentionChanged(true);
}

void BoardView::loadBoard()
{
    if (!d->backend)
        return;
    if (!d->backend->supportsNotes()) {
        setUnsupported(true);
        return;
    }
    setUnsupported(false);

    const QString board = d->boardId;
    QPointer<BoardView> self(this);
    d->backend->listNotes(board, [self, board](bool ok, const QList<protocol::Note>& notes, const QString& error) {
        if (!self || self->d->boardId != board)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        self->applyNotes(notes);
    });
    refreshDone();
}

void BoardView::applyNotes(const QList<protocol::Note>& notes)
{
    d->notes = notes;
    if (!d->selectedId.isEmpty() && !findNote(d->selectedId))
        closePanel();
    rebuildItems();
    updateStatus();
    refreshReadView();
}

void BoardView::setUnsupported(bool unsupported)
{
    d->unsupported->setVisible(unsupported);
    d->scroll->setVisible(!unsupported);
    d->queueHeader->setVisible(!unsupported);
    d->queueFrame->setVisible(!unsupported);
    d->ideasHeader->setVisible(!unsupported);
    d->addButton->setEnabled(!unsupported);
    d->organizeButton->setEnabled(!unsupported);
    d->doneListButton->setEnabled(!unsupported);
    d->boardBox->setEnabled(!unsupported);
    d->search->setEnabled(!unsupported);
    d->authorChip->setEnabled(!unsupported);
    d->chipsScroll->setEnabled(!unsupported);
    if (unsupported) {
        d->footer->hide();
        closePanel();
        d->notes.clear();
        rebuildItems();
        refreshReadView();
        emit statusMessage(needsServerText());
    }
}

const protocol::Note* BoardView::findNote(const QString& noteId) const
{
    for (const protocol::Note& note : d->notes) {
        if (note.id == noteId)
            return &note;
    }
    return nullptr;
}

void BoardView::upsertNote(const protocol::Note& note)
{
    if (note.boardId != d->boardId)
        return;
    bool replaced = false;
    for (protocol::Note& existing : d->notes) {
        if (existing.id == note.id) {
            existing = note;
            replaced = true;
            break;
        }
    }
    if (!replaced)
        d->notes.append(note);
    rebuildItems();
    updateStatus();
    if (d->selectedId == note.id)
        refreshPanel();
    refreshReadView();
}

void BoardView::removeNote(const QString& noteId)
{
    const int before = d->notes.size();
    d->notes.erase(std::remove_if(d->notes.begin(), d->notes.end(),
                                  [&noteId](const protocol::Note& note) { return note.id == noteId; }),
                   d->notes.end());
    if (d->selectedId == noteId)
        closePanel();
    refreshReadView();
    if (d->notes.size() == before)
        return;
    rebuildItems();
    updateStatus();
}

void BoardView::rebuildItems()
{
    QSet<QString> present;
    for (const protocol::Note& note : d->notes) {
        present.insert(note.id);
        NoteItem* item = d->items.value(note.id);
        if (!item) {
            item = new NoteItem(note, d->mural);
            item->installEventFilter(this);
            connect(item, &NoteItem::readRequested, this, [this](const QString& id) { openReadView(id); });
            connect(item, &NoteItem::editRequested, this, [this](const QString& id) { openPanel(id, false); });
            connect(item, &NoteItem::doneRequested, this, [this](const QString& id) { doneNote(id); });
            connect(item, &NoteItem::dragStarted, this, [this](const QString& id) { beginItemDrag(id); });
            connect(item, &NoteItem::dragFinished, this,
                    [this](const QString& id, const QPoint& position) { finishItemDrag(id, position); });
            d->items.insert(note.id, item);
        }
        item->setNote(note);
        QWidget* area = note.queuePosition > 0 ? static_cast<QWidget*>(d->queueRow) : d->mural;
        if (item->parentWidget() != area && !item->isDragging())
            item->setParent(area);
        if (note.queuePosition == 0 && !item->isDragging())
            item->move(note.x, note.y);
        item->setSelected(note.id == d->selectedId);
        QColor dot;
        item->setOwner(ownerText(note, &dot), dot);
        item->show();
    }

    for (auto it = d->items.begin(); it != d->items.end();) {
        if (present.contains(it.key())) {
            ++it;
            continue;
        }
        if (it.key() == d->dragId)
            d->dragging = false;
        it.value()->hide();
        it.value()->deleteLater();
        it = d->items.erase(it);
    }

    refreshChips();
    applyFilters();
    resizeMural();
}

void BoardView::applyFilters()
{
    for (const protocol::Note& note : d->notes) {
        NoteItem* item = d->items.value(note.id);
        if (!item)
            continue;
        bool visible = d->filterTag.isEmpty() || note.tags.contains(d->filterTag);
        if (visible && d->filterAuthor == QLatin1String(kUserAuthor))
            visible = note.author == QLatin1String(kUserAuthor);
        else if (visible && d->filterAuthor == QLatin1String("agents"))
            visible = !note.author.isEmpty() && note.author != QLatin1String(kUserAuthor);
        if (visible && !d->filterText.isEmpty()) {
            visible = note.title.contains(d->filterText, Qt::CaseInsensitive)
                || note.body.contains(d->filterText, Qt::CaseInsensitive);
        }
        item->setVisible(visible);
    }
    layoutQueue();
    updateSectionCounts();
    updateStatus();
}

void BoardView::refreshChips()
{
    QStringList tags;
    for (const protocol::Note& note : d->notes) {
        for (const QString& tag : note.tags) {
            if (!tags.contains(tag))
                tags.append(tag);
        }
    }
    tags.sort(Qt::CaseInsensitive);
    if (!tags.contains(d->filterTag))
        d->filterTag.clear();

    for (QAbstractButton* button : d->chipGroup->buttons())
        d->chipGroup->removeButton(button);
    clearLayout(d->chips->layout());

    auto* layout = qobject_cast<QHBoxLayout*>(d->chips->layout());
    auto addChip = [this, layout](const QString& text, const QString& tag) {
        QToolButton* chip = makeChip(text, QStringLiteral("tagChip-%1").arg(tag.isEmpty() ? QStringLiteral("all") : tag), d->chips);
        chip->setChecked(d->filterTag == tag);
        d->chipGroup->addButton(chip);
        layout->addWidget(chip);
        connect(chip, &QToolButton::clicked, this, [this, tag] {
            d->filterTag = tag;
            applyFilters();
        });
    };
    addChip(tr("All"), QString());
    for (const QString& tag : tags)
        addChip(tag, tag);
    layout->addStretch(1);
}

void BoardView::resizeMural()
{
    int maxRight = 0;
    int maxBottom = 0;
    for (const protocol::Note& note : d->notes) {
        if (note.queuePosition > 0)
            continue;
        maxRight = std::max(maxRight, note.x + NoteItem::kWidth);
        maxBottom = std::max(maxBottom, note.y + NoteItem::kHeight);
    }
    const QSize viewport = d->scroll->viewport()->size();
    d->mural->resize(std::max(viewport.width(), maxRight + protocol::kBoardMargin),
                     std::max(viewport.height(), maxBottom + protocol::kBoardMargin));
}

void BoardView::organizeNotes()
{
    QList<protocol::Note> visible;
    for (const protocol::Note& note : d->notes) {
        const NoteItem* item = d->items.value(note.id);
        if (note.queuePosition == 0 && item && !item->isHidden())
            visible.append(note);
    }
    std::stable_sort(visible.begin(), visible.end(), [](const protocol::Note& a, const protocol::Note& b) {
        return QDateTime::fromString(a.createdAt, Qt::ISODate) < QDateTime::fromString(b.createdAt, Qt::ISODate);
    });
    const int columns = std::max(1, (d->mural->width() - protocol::kBoardMargin) / kStepX);
    for (int i = 0; i < visible.size(); ++i) {
        const QPoint spot(protocol::kBoardMargin + (i % columns) * kStepX, protocol::kBoardMargin + (i / columns) * kStepY);
        moveNote(visible.at(i).id, spot);
    }
}

void BoardView::updateSelection()
{
    for (const protocol::Note& note : d->notes) {
        if (NoteItem* item = d->items.value(note.id))
            item->setSelected(note.id == d->selectedId);
    }
}

void BoardView::updateStatus()
{
    int visible = 0;
    for (const protocol::Note& note : d->notes) {
        if (NoteItem* item = d->items.value(note.id)) {
            if (!item->isHidden())
                ++visible;
        }
    }
    if (d->active)
        emit statusMessage(postItCount(visible));
}

void BoardView::updateFooter()
{
    const bool undoShowing = !d->undoLabel->isHidden();
    const bool toastShowing = !d->toast->isHidden();
    d->undoCapsule->setVisible(undoShowing);
    d->toastCapsule->setVisible(toastShowing);
    d->footer->setVisible(undoShowing || toastShowing);
}

QString BoardView::terminalName(const QString& paneId) const
{
    const model::Agent* agent = d->snapshot.findAgent(paneId);
    if (!agent)
        return paneId;
    if (!agent->title.isEmpty())
        return agent->title;
    return agent->agent.isEmpty() ? paneId : agent->agent;
}

QString BoardView::ownerText(const protocol::Note& note, QColor* dot) const
{
    if (note.assignee.isEmpty() && (note.author.isEmpty() || note.author == QLatin1String(kUserAuthor)))
        return tr("person");
    const QString who = note.assignee.isEmpty() ? note.author : note.assignee;
    const model::Agent* agent = d->snapshot.findAgent(who);
    if (agent && dot)
        *dot = statusColor(agent->status);
    return terminalName(who);
}

int BoardView::clampedPanelWidth(int width) const
{
    const int maxWidth = std::max(kMinPanelWidth, this->width() * kMaxPanelPercent / 100);
    return std::clamp(width, kMinPanelWidth, maxWidth);
}

void BoardView::applyPanelWidth()
{
    d->panel->setFixedWidth(clampedPanelWidth(d->panelWidth));
}

QString BoardView::authorText(const protocol::Note& note) const
{
    if (note.author.isEmpty() || note.author == QLatin1String(kUserAuthor))
        return tr("you");
    return terminalName(note.author);
}

void BoardView::openPanel(const QString& noteId, bool focusTitle)
{
    if (!findNote(noteId))
        return;
    if (noteId != d->selectedId) {
        flushEdits();
        d->lastSaved.clear();
        setSaveStatus(QString());
    }
    d->selectedId = noteId;
    if (noteId != d->freshNoteId)
        d->freshNoteId.clear();
    applyPanelWidth();
    d->panelHandle->show();
    d->panel->show();
    refreshPanel();
    updateSelection();
    if (focusTitle) {
        d->titleEdit->setFocus();
        d->titleEdit->selectAll();
    }
}

void BoardView::openReadView(const QString& noteId)
{
    const protocol::Note* note = findNote(noteId);
    if (!note)
        return;
    d->readView->setGeometry(rect());
    d->readView->showNote(*note);
}

void BoardView::refreshReadView()
{
    if (!d->readView || !d->readView->isVisible())
        return;
    const protocol::Note* note = findNote(d->readView->noteId());
    if (note)
        d->readView->updateNote(*note);
    else
        d->readView->hide();
}

void BoardView::closePanel()
{
    flushEdits();
    d->selectedId.clear();
    d->freshNoteId.clear();
    d->lastSaved.clear();
    setSaveStatus(QString());
    if (d->panel) {
        d->panelHandle->hide();
        d->panel->hide();
        updateSelection();
    }
}

void BoardView::refreshPanel()
{
    const protocol::Note* note = findNote(d->selectedId);
    if (!note) {
        closePanel();
        return;
    }

    if (!d->titleEdit->hasFocus()) {
        const QSignalBlocker blocker(d->titleEdit);
        d->titleEdit->setText(note->title);
    }
    if (!d->bodyEdit->hasFocus() && d->bodyEdit->toPlainText() != note->body) {
        const QSignalBlocker blocker(d->bodyEdit);
        d->bodyEdit->setPlainText(note->body);
    }

    {
        const QSignalBlocker blocker(d->colorGroup);
        for (QAbstractButton* button : d->colorGroup->buttons())
            button->setChecked(button->objectName() == QStringLiteral("color-%1").arg(note->color));
    }
    if (d->lockPendingId != note->id) {
        const QSignalBlocker blocker(d->noteLocked);
        d->noteLocked->setChecked(note->locked);
    }

    clearLayout(d->tagChips->layout());
    auto* tagLayout = qobject_cast<QHBoxLayout*>(d->tagChips->layout());
    for (const QString& tag : note->tags) {
        QToolButton* chip = makeChip(tag + QStringLiteral("  ×"), QStringLiteral("tagChip-%1").arg(tag), d->tagChips);
        chip->setChecked(true);
        tagLayout->addWidget(chip);
        connect(chip, &QToolButton::clicked, this, [this, tag] {
            const protocol::Note* current = findNote(d->selectedId);
            if (!current)
                return;
            QStringList tags = current->tags;
            tags.removeAll(tag);
            setTags(tags);
        });
    }
    tagLayout->addStretch(1);

    clearLayout(d->linkRows->layout());
    auto* linkLayout = qobject_cast<QVBoxLayout*>(d->linkRows->layout());
    for (int i = 0; i < note->links.size(); ++i) {
        const QString link = note->links.at(i);
        auto* row = new QWidget(d->linkRows);
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(4);
        QToolButton* open = makeTextButton(link, QStringLiteral("link-open-%1").arg(i), row);
        rowLayout->addWidget(open, 1);
        QToolButton* remove = makeTextButton(QStringLiteral("×"), QStringLiteral("link-remove-%1").arg(i), row);
        rowLayout->addWidget(remove);
        linkLayout->addWidget(row);
        connect(open, &QToolButton::clicked, this, [this, link] { openLink(link); });
        connect(remove, &QToolButton::clicked, this, [this, i] {
            const protocol::Note* current = findNote(d->selectedId);
            if (!current || i >= current->links.size())
                return;
            QStringList links = current->links;
            links.removeAt(i);
            setLinks(links);
        });
    }

    {
        const QSignalBlocker blocker(d->assigneeBox);
        d->assigneeBox->clear();
        d->assigneeBox->addItem(tr("nobody"), QString());
        const bool general = note->boardId == generalBoardId();
        for (const model::Agent& agent : d->snapshot.agents) {
            if (!general && agent.workspaceId != note->boardId)
                continue;
            d->assigneeBox->addItem(terminalName(agent.paneId), agent.paneId);
        }
        int index = d->assigneeBox->findData(note->assignee);
        if (index < 0 && !note->assignee.isEmpty()) {
            d->assigneeBox->addItem(terminalName(note->assignee), note->assignee);
            index = d->assigneeBox->count() - 1;
        }
        d->assigneeBox->setCurrentIndex(index < 0 ? 0 : index);
    }

    d->authorLabel->setText(tr("author: %1").arg(authorText(*note)));
    d->datesLabel->setText(datesText(*note));
    d->queueLabel->setText(tr("Prioritized: %1").arg(note->queuePosition));
    d->queueLabel->setVisible(note->queuePosition > 0);
    d->dequeueButton->setVisible(note->queuePosition > 0);
    d->doneButton->setVisible(note->id != d->freshNoteId);
}

void BoardView::commitPanel()
{
    d->saveTimer->stop();
    const protocol::Note* note = findNote(d->selectedId);
    if (!note)
        return;
    protocol::Note edited = *note;
    const QString title = d->titleEdit->text().trimmed();
    if (!title.isEmpty())
        edited.title = title;
    edited.body = d->bodyEdit->toPlainText();
    saveNote(edited);
}

void BoardView::setNoteLocked(bool locked)
{
    const QString noteId = d->selectedId;
    if (noteId.isEmpty() || !d->backend)
        return;
    d->lockPendingId = noteId;
    commitPanel();
    QPointer<BoardView> self(this);
    d->backend->setNoteLocked(noteId, locked, [self, noteId](bool ok, const protocol::Note& saved, const QString& error) {
        if (!self)
            return;
        if (self->d->lockPendingId == noteId)
            self->d->lockPendingId.clear();
        const bool shown = self->d->selectedId == noteId;
        if (!ok) {
            emit self->statusMessage(error);
            if (shown) {
                const protocol::Note* current = self->findNote(noteId);
                const QSignalBlocker blocker(self->d->noteLocked);
                self->d->noteLocked->setChecked(current && current->locked);
                self->setSaveStatus(tr("Not saved: %1").arg(error), true);
            }
            return;
        }
        self->upsertNote(saved);
        if (shown) {
            const QSignalBlocker blocker(self->d->noteLocked);
            self->d->noteLocked->setChecked(saved.locked);
        }
    });
}

void BoardView::flushEdits()
{
    if (!d->selectedId.isEmpty())
        commitPanel();
}

void BoardView::onPanelEdited()
{
    if (d->selectedId.isEmpty())
        return;
    setSaveStatus(tr("saving…"));
    d->saveTimer->start();
}

void BoardView::setSaveStatus(const QString& text, bool error)
{
    d->saveStatus->setText(text);
    d->saveStatus->setProperty("error", error);
    d->saveStatus->style()->unpolish(d->saveStatus);
    d->saveStatus->style()->polish(d->saveStatus);
    d->saveStatus->setVisible(!text.isEmpty());
}

void BoardView::saveNote(protocol::Note edited)
{
    const protocol::Note* current = findNote(edited.id);
    if (!current || !d->backend)
        return;
    if (sameContent(*current, edited) && !d->unsavedIds.contains(edited.id)) {
        if (d->savesInFlight == 0 && edited.id == d->selectedId)
            setSaveStatus(d->lastSaved);
        return;
    }
    upsertNote(edited);
    ++d->savesInFlight;
    if (edited.id == d->selectedId)
        setSaveStatus(tr("saving…"));

    QPointer<BoardView> self(this);
    const QString noteId = edited.id;
    d->backend->updateNote(edited, [self, noteId](bool ok, const protocol::Note& saved, const QString& error) {
        if (!self)
            return;
        --self->d->savesInFlight;
        const bool shown = self->d->selectedId == noteId;
        if (!ok) {
            self->d->unsavedIds.insert(noteId);
            emit self->statusMessage(error);
            if (shown)
                self->setSaveStatus(tr("Not saved: %1").arg(error), true);
            return;
        }
        self->d->unsavedIds.remove(noteId);
        self->upsertNote(saved);
        if (!shown || self->d->savesInFlight > 0 || self->d->saveTimer->isActive())
            return;
        self->d->lastSaved = tr("Changes saved at %1")
                                 .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
        self->setSaveStatus(self->d->lastSaved);
    });
}

void BoardView::setTags(const QStringList& tags)
{
    const protocol::Note* note = findNote(d->selectedId);
    if (!note)
        return;
    protocol::Note edited = *note;
    edited.tags = tags;
    saveNote(edited);
}

void BoardView::setLinks(const QStringList& links)
{
    const protocol::Note* note = findNote(d->selectedId);
    if (!note)
        return;
    protocol::Note edited = *note;
    edited.links = links;
    saveNote(edited);
}

void BoardView::openLink(const QString& link)
{
    if (link.startsWith(QStringLiteral("worktree:"))) {
        emit worktreeRequested(link.mid(QStringLiteral("worktree:").size()));
        return;
    }
    if (link.startsWith(QStringLiteral("terminal:"))) {
        emit terminalRequested(link.mid(QStringLiteral("terminal:").size()));
        return;
    }
    QDesktopServices::openUrl(QUrl(link));
}

QPoint BoardView::freePosition() const
{
    for (int row = 0; row < protocol::kBoardRows; ++row) {
        for (int column = 0; column < protocol::kBoardColumns; ++column) {
            const QRect candidate(protocol::kBoardMargin + column * kStepX, protocol::kBoardMargin + row * kStepY, NoteItem::kWidth,
                                  NoteItem::kHeight);
            const bool taken = std::any_of(d->notes.cbegin(), d->notes.cend(), [&candidate](const protocol::Note& note) {
                return note.queuePosition == 0
                    && QRect(note.x, note.y, NoteItem::kWidth, NoteItem::kHeight).intersects(candidate);
            });
            if (!taken)
                return candidate.topLeft();
        }
    }
    return QPoint(protocol::kBoardMargin, protocol::kBoardMargin);
}

void BoardView::addNote()
{
    if (!d->backend || !d->backend->supportsNotes())
        return;
    protocol::Note note;
    note.boardId = d->boardId;
    note.title = tr("New post-it");
    note.author = QString::fromLatin1(kUserAuthor);
    note.color = QStringLiteral("yellow");
    const QPoint spot = freePosition();
    note.x = spot.x();
    note.y = spot.y();

    QPointer<BoardView> self(this);
    d->backend->createNote(note, [self](bool ok, const protocol::Note& created, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        self->upsertNote(created);
        self->openPanel(created.id, true);
        self->d->freshNoteId = created.id;
        self->refreshPanel();
    });
}

void BoardView::doneNote(const QString& noteId)
{
    if (!d->backend)
        return;
    QPointer<BoardView> self(this);
    d->backend->doneNote(noteId, [self, noteId](bool ok, const QString& undoToken, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        const protocol::Note* note = self->findNote(noteId);
        const QString title = note ? note->title : QString();
        self->removeNote(noteId);
        self->refreshDone();
        self->d->undoToken = undoToken;
        self->showUndo(title);
    });
}

void BoardView::refreshDone()
{
    if (!d->backend || !d->backend->supportsNotes())
        return;
    const QString board = d->boardId;
    QPointer<BoardView> self(this);
    d->backend->listDoneNotes(board, [self, board](bool ok, const QList<protocol::Note>& notes, const QString& error) {
        if (!self || self->d->boardId != board)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        self->d->doneNotes = notes;
        self->d->doneListButton->setText(tr("Completed (%1)").arg(notes.size()));
    });
}

void BoardView::showDoneList()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Completed"));
    dialog.setMinimumWidth(460);
    auto* layout = new QVBoxLayout(&dialog);

    auto* heading = new QLabel(tr("Completed post-its on this board. Reopen returns the post-it to Ideas."));
    heading->setWordWrap(true);
    layout->addWidget(heading);
    if (d->doneNotes.isEmpty())
        layout->addWidget(new QLabel(tr("No completed post-its.")));

    auto* rows = new QWidget;
    auto* rowsLayout = new QVBoxLayout(rows);
    rowsLayout->setContentsMargins(0, 0, 0, 0);

    QPointer<BoardView> self(this);
    for (const protocol::Note& note : std::as_const(d->doneNotes)) {
        auto* row = new QFrame;
        row->setObjectName(QStringLiteral("doneRow"));
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(10, 8, 10, 8);
        auto* text = new QVBoxLayout;
        auto* title = new QLabel(note.title);
        title->setObjectName(QStringLiteral("doneTitle"));
        title->setWordWrap(true);
        auto* meta = new QLabel(tr("completed by %1 on %2").arg(doneByText(note), formatStamp(note.doneAt)));
        meta->setObjectName(QStringLiteral("doneMeta"));
        text->addWidget(title);
        text->addWidget(meta);
        rowLayout->addLayout(text, 1);
        auto* reopen = new QPushButton(tr("Reopen"));
        reopen->setObjectName(QStringLiteral("primary"));
        rowLayout->addWidget(reopen);
        rowsLayout->addWidget(row);

        const QString noteId = note.id;
        QPointer<QFrame> rowPointer(row);
        connect(reopen, &QPushButton::clicked, &dialog, [self, noteId, rowPointer] {
            if (!self || !self->d->backend)
                return;
            self->d->backend->reopenNote(noteId, [self, rowPointer](bool ok, const protocol::Note& restored, const QString& error) {
                if (!self)
                    return;
                if (!ok) {
                    emit self->statusMessage(error);
                    return;
                }
                self->upsertNote(restored);
                if (rowPointer)
                    rowPointer->hide();
                self->refreshDone();
            });
        });
    }

    rowsLayout->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setObjectName(QStringLiteral("doneScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(rows);
    scroll->setFixedHeight(std::min(rows->sizeHint().height(), kDoneListMaxHeight));
    layout->addWidget(scroll, 1);

    auto* close = new QPushButton(tr("Close"));
    layout->addWidget(close, 0, Qt::AlignRight);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    applyDialogFrame(&dialog, DialogSizing::Content);
    dialog.exec();
}

QString BoardView::doneByText(const protocol::Note& note) const
{
    if (note.doneBy.isEmpty() || note.doneBy == QLatin1String(kUserAuthor))
        return tr("you");
    return terminalName(note.doneBy);
}

void BoardView::showUndo(const QString& title)
{
    d->undoTitle = title;
    d->undoLabel->setText(tr("Post-it removed: <b>%1</b>").arg(title.toHtmlEscaped()));
    d->undoLabel->show();
    d->undoButton->show();
    d->undoTimer->start();
    updateFooter();
}

void BoardView::hideUndo()
{
    d->undoTimer->stop();
    d->undoToken.clear();
    d->undoLabel->hide();
    d->undoButton->hide();
    updateFooter();
}

void BoardView::undoDone()
{
    if (d->undoToken.isEmpty() || !d->backend)
        return;
    const QString token = d->undoToken;
    QPointer<BoardView> self(this);
    d->backend->undoNote(token, [self](bool ok, const protocol::Note& restored, const QString& error) {
        if (!self)
            return;
        self->hideUndo();
        if (!ok) {
            emit self->statusMessage(error);
            return;
        }
        self->upsertNote(restored);
        self->refreshDone();
    });
}

void BoardView::moveNote(const QString& noteId, const QPoint& position)
{
    for (protocol::Note& note : d->notes) {
        if (note.id == noteId) {
            note.x = position.x();
            note.y = position.y();
            break;
        }
    }
    resizeMural();
    if (!d->backend)
        return;
    QPointer<BoardView> self(this);
    d->backend->moveNote(noteId, position.x(), position.y(), [self](bool ok, const protocol::Note& moved, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            self->loadBoard();
            return;
        }
        self->upsertNote(moved);
    });
}

void BoardView::beginItemDrag(const QString& noteId)
{
    const protocol::Note* note = findNote(noteId);
    NoteItem* item = d->items.value(noteId);
    if (!note || !item)
        return;
    d->dragging = true;
    d->dragId = noteId;
    const QPoint onBoard = mapFromGlobal(item->mapToGlobal(QPoint(0, 0)));
    item->setParent(this);
    item->move(onBoard);
    item->show();
    item->raise();
    item->grabMouse();
    updateQueueDrag();
}

void BoardView::finishItemDrag(const QString& noteId, const QPoint& position)
{
    d->dragging = false;
    d->queueHover = false;
    d->dropGap = -1;
    NoteItem* item = d->items.value(noteId);
    if (item)
        item->releaseMouse();
    const protocol::Note* note = findNote(noteId);
    if (!note || !item) {
        rebuildItems();
        return;
    }
    const QPoint spot = item->parentWidget() ? d->mural->mapFrom(item->parentWidget(), position) : position;
    const bool wasQueued = note->queuePosition > 0;
    const bool overQueue = pointerOverQueue(d->dragPointer);
    if (overQueue && !wasQueued) {
        queueNote(noteId);
    } else if (overQueue) {
        const int target = finalPosition(*note, queueSlotAt(d->dragPointer, noteId));
        if (target != note->queuePosition)
            reorderQueued(noteId, target);
    } else if (wasQueued) {
        dropFromQueue(noteId, spot);
    } else {
        moveNote(noteId, spot);
    }
    rebuildItems();
}

bool BoardView::handleItemEvent(NoteItem* item, QEvent* event)
{
    if (event->type() == QEvent::MouseButtonPress) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        d->dragId = item->note().id;
        d->dragGrab = mouse->position().toPoint();
        d->dragPointer = mouse->globalPosition().toPoint();
    } else if (event->type() == QEvent::MouseMove) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        d->dragPointer = mouse->globalPosition().toPoint();
        if (item->isDragging())
            updateQueueDrag();
    } else if (event->type() == QEvent::MouseButtonRelease) {
        d->dragPointer = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
    }
    return false;
}

void BoardView::updateQueueDrag()
{
    const protocol::Note* note = findNote(d->dragId);
    if (!d->dragging || !note)
        return;
    const bool inside = pointerOverQueue(d->dragPointer);
    if (note->queuePosition > 0) {
        d->dropGap = inside ? queueSlotAt(d->dragPointer, note->id) : -1;
        layoutQueue();
        return;
    }
    if (inside != d->queueHover) {
        d->queueHover = inside;
        layoutQueue();
    }
}

bool BoardView::pointerOverQueue(const QPoint& pointer) const
{
    const QWidget* viewport = d->queueScroll->viewport();
    return QRect(viewport->mapToGlobal(QPoint(0, 0)), viewport->size()).contains(pointer);
}

int BoardView::queueSlotAt(const QPoint& pointer, const QString& draggedId) const
{
    const QPoint local = d->queueRow->mapFromGlobal(pointer);
    const int centerX = local.x() - d->dragGrab.x() + NoteItem::kWidth / 2;
    const QList<const protocol::Note*> others = queuedNotes(draggedId);
    int slot = 0;
    for (int i = 0; i < others.size(); ++i) {
        if (kStripMargin + i * kStepX + NoteItem::kWidth / 2 < centerX)
            slot = i + 1;
    }
    return slot;
}

int BoardView::finalPosition(const protocol::Note& dragged, int slot) const
{
    const QList<const protocol::Note*> others = queuedNotes(dragged.id);
    if (slot <= 0 || others.isEmpty())
        return 1;
    const int before = others.at(std::min(slot, static_cast<int>(others.size())) - 1)->queuePosition;
    return before - (dragged.queuePosition < before ? 1 : 0) + 1;
}

QList<const protocol::Note*> BoardView::queuedNotes(const QString& excludeId) const
{
    QList<const protocol::Note*> queued;
    for (const protocol::Note& note : d->notes) {
        const NoteItem* item = d->items.value(note.id);
        if (note.queuePosition <= 0 || note.id == excludeId || !item || item->isHidden())
            continue;
        queued.append(&note);
    }
    std::sort(queued.begin(), queued.end(), [](const protocol::Note* a, const protocol::Note* b) {
        return a->queuePosition < b->queuePosition;
    });
    return queued;
}

void BoardView::layoutQueue()
{
    if (!d->queueRow)
        return;
    const protocol::Note* dragged = d->dragging ? findNote(d->dragId) : nullptr;
    const bool draggedQueued = dragged && dragged->queuePosition > 0;
    const QList<const protocol::Note*> others = queuedNotes(draggedQueued ? dragged->id : QString());
    int total = 0;
    for (const protocol::Note& note : d->notes) {
        if (note.queuePosition > 0)
            ++total;
    }
    const int gapIndex = draggedQueued ? d->dropGap : -1;
    for (int i = 0; i < others.size(); ++i) {
        const int slot = gapIndex >= 0 && i >= gapIndex ? i + 1 : i;
        d->items.value(others.at(i)->id)->move(kStripMargin + slot * kStepX, kStripMargin);
    }

    const int count = others.size();
    const bool showSlot = d->queueHover && !draggedQueued;
    const int slotCount = count + (showSlot || draggedQueued ? 1 : 0);
    const int viewportWidth = d->queueScroll->viewport()->width();

    d->queueSlot->setVisible(showSlot);
    if (showSlot) {
        d->queueSlot->setText(tr("drop here: %1").arg(total + 1));
        d->queueSlot->setGeometry(kStripMargin + count * kStepX, kStripMargin, NoteItem::kWidth, NoteItem::kHeight);
    }
    d->queueEmpty->setVisible(total == 0 && !showSlot);
    d->queueEmpty->setGeometry(kStripMargin, kStripMargin, viewportWidth - 2 * kStripMargin, NoteItem::kHeight);

    const int contentRight = slotCount > 0 ? kStripMargin + (slotCount - 1) * kStepX + NoteItem::kWidth + kStripMargin : 0;
    d->queueRow->resize(std::max(viewportWidth, contentRight), d->queueRow->height());
}

void BoardView::updateSectionCounts()
{
    int queued = 0;
    int ideas = 0;
    for (const protocol::Note& note : d->notes) {
        const NoteItem* item = d->items.value(note.id);
        if (!item || item->isHidden())
            continue;
        if (note.queuePosition > 0)
            ++queued;
        else
            ++ideas;
    }
    d->queueCount->setText(tr("· %1 in implementation order").arg(queued));
    d->ideasCount->setText(tr("· %1 loose").arg(ideas));
}

void BoardView::applyQueueMove(const QString& noteId, int to, const QPoint& spot)
{
    const protocol::Note* dragged = findNote(noteId);
    if (!dragged)
        return;
    const int from = dragged->queuePosition;
    for (protocol::Note& note : d->notes) {
        if (note.id == noteId || from == 0)
            continue;
        if (to == 0) {
            if (note.queuePosition > from)
                --note.queuePosition;
        } else if (to < from) {
            if (note.queuePosition >= to && note.queuePosition < from)
                ++note.queuePosition;
        } else if (note.queuePosition > from && note.queuePosition <= to) {
            --note.queuePosition;
        }
    }
    for (protocol::Note& note : d->notes) {
        if (note.id != noteId)
            continue;
        note.queuePosition = to;
        if (to == 0) {
            note.x = spot.x();
            note.y = spot.y();
        }
        break;
    }
}

void BoardView::queueNote(const QString& noteId)
{
    int total = 0;
    for (const protocol::Note& note : d->notes) {
        if (note.queuePosition > 0)
            ++total;
    }
    applyQueueMove(noteId, total + 1, QPoint());
    if (!d->backend)
        return;
    QPointer<BoardView> self(this);
    d->backend->enqueueNote(noteId, [self](bool ok, const QList<protocol::Note>& notes, const QString& error) {
        if (self)
            self->queueReply(ok, notes, error);
    });
}

void BoardView::reorderQueued(const QString& noteId, int position)
{
    applyQueueMove(noteId, position, QPoint());
    if (!d->backend)
        return;
    QPointer<BoardView> self(this);
    d->backend->reorderNote(noteId, position, [self](bool ok, const QList<protocol::Note>& notes, const QString& error) {
        if (self)
            self->queueReply(ok, notes, error);
    });
}

void BoardView::dropFromQueue(const QString& noteId, const QPoint& position)
{
    const QPoint spot(std::max(0, position.x()), std::max(0, position.y()));
    applyQueueMove(noteId, 0, spot);
    if (!d->backend)
        return;
    QPointer<BoardView> self(this);
    d->backend->dequeueNote(noteId, spot.x(), spot.y(), [self](bool ok, const QList<protocol::Note>& notes, const QString& error) {
        if (self)
            self->queueReply(ok, notes, error);
    });
}

void BoardView::queueReply(bool ok, const QList<protocol::Note>& notes, const QString& error)
{
    if (!ok) {
        emit statusMessage(error);
        loadBoard();
        return;
    }
    for (const protocol::Note& note : notes)
        upsertNote(note);
}

void BoardView::showToast(const QString& text)
{
    d->toast->setText(text);
    d->toast->show();
    d->toastTimer->start();
    updateFooter();
}

void BoardView::onNoteChanged(const protocol::Note& note)
{
    if (!note.author.isEmpty() && note.author != QLatin1String(kUserAuthor))
        markAttention();
    upsertNote(note);
    const bool wasDone = std::any_of(d->doneNotes.cbegin(), d->doneNotes.cend(),
                                     [&note](const protocol::Note& done) { return done.id == note.id; });
    if (wasDone && note.doneAt.isEmpty())
        refreshDone();
}

void BoardView::onNoteDone(const QString& noteId, const QString& boardId, const QString& title,
                           const QString& byTerminalId)
{
    if (!byTerminalId.isEmpty()) {
        const QString text = tr("%1 completed: %2").arg(terminalName(byTerminalId), title);
        emit agentNoteDone(text);
        if (d->active) {
            showToast(text);
        } else {
            d->pendingToast = text;
            ++d->pendingToastCount;
        }
        markAttention();
    }
    if (boardId == d->boardId) {
        removeNote(noteId);
        refreshDone();
    }
}

namespace {

QString urlAtCursor(const QPlainTextEdit* edit, const QPoint& viewportPos)
{
    static const QRegularExpression url(QStringLiteral(R"(https?://\S+)"));
    const QTextCursor cursor = edit->cursorForPosition(viewportPos);
    const QString line = cursor.block().text();
    const int column = cursor.positionInBlock();
    auto matches = url.globalMatch(line);
    while (matches.hasNext()) {
        const auto match = matches.next();
        QString candidate = match.captured(0);
        while (candidate.endsWith(QLatin1Char('.')) || candidate.endsWith(QLatin1Char(','))
               || candidate.endsWith(QLatin1Char(';')) || candidate.endsWith(QLatin1Char(':'))
               || candidate.endsWith(QLatin1Char('!')) || candidate.endsWith(QLatin1Char('?'))
               || candidate.endsWith(QLatin1Char(')')))
            candidate.chop(1);
        if (column >= match.capturedStart() && column <= match.capturedStart() + candidate.size())
            return candidate;
    }
    return {};
}

}

bool BoardView::eventFilter(QObject* watched, QEvent* event)
{
    if (auto* item = qobject_cast<NoteItem*>(watched))
        return handleItemEvent(item, event);
    if (d->bodyEdit && watched == d->bodyEdit->viewport()
        && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove)) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        const QString url = mouse->modifiers() & Qt::ControlModifier
                                ? urlAtCursor(d->bodyEdit, mouse->position().toPoint())
                                : QString();
        if (event->type() == QEvent::MouseMove) {
            d->bodyEdit->viewport()->setCursor(url.isEmpty() ? Qt::IBeamCursor : Qt::PointingHandCursor);
            return false;
        }
        if (mouse->button() == Qt::LeftButton && !url.isEmpty() && markdown::openLink(QUrl(url)))
            return true;
    }
    if (watched == this && event->type() == QEvent::Resize) {
        if (d->panel && d->panel->isVisible())
            applyPanelWidth();
        return false;
    }
    if (watched == d->panelHandle) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            d->dragStartX = mouse->globalPosition().toPoint().x();
            d->dragStartWidth = d->panel->width();
            return true;
        }
        if (event->type() == QEvent::MouseMove) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            const int dx = mouse->globalPosition().toPoint().x() - d->dragStartX;
            d->panelWidth = clampedPanelWidth(d->dragStartWidth - dx);
            applyPanelWidth();
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease) {
            QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide"))
                .setValue(QLatin1String(kPanelWidthKey), d->panelWidth);
            return true;
        }
    }
    if (watched == d->mural) {
        if (event->type() == QEvent::Paint) {
            QPainter painter(d->mural);
            painter.fillRect(d->mural->rect(), theme::editorBackground);
            painter.setPen(QColor(0x3A, 0x3D, 0x42));
            for (int y = kDotSpacing; y < d->mural->height(); y += kDotSpacing) {
                for (int x = kDotSpacing; x < d->mural->width(); x += kDotSpacing)
                    painter.drawPoint(x, y);
            }
            return false;
        }
        if (event->type() == QEvent::MouseButtonPress && d->panel && d->panel->isVisible()) {
            closePanel();
            return false;
        }
    }
    if (watched == d->queueScroll->viewport() && event->type() == QEvent::Resize) {
        layoutQueue();
        return false;
    }
    if (watched == d->scroll->viewport() && event->type() == QEvent::Resize) {
        resizeMural();
        return false;
    }
    if (watched == d->bodyEdit && event->type() == QEvent::FocusOut) {
        commitPanel();
        return false;
    }
    if (d->closeWatched && watched == window() && event->type() == QEvent::Close)
        flushEdits();
    return QWidget::eventFilter(watched, event);
}

void BoardView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (d->panel) {
        applyPanelWidth();
    }
    if (d->readView)
        d->readView->setGeometry(rect());
}

void BoardView::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && d->readView->isVisible()) {
        d->readView->hide();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && d->panel->isVisible()) {
        closePanel();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

}
