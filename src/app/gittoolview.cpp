#include "gittoolview.h"

#include "diff/sidebysidediffview.h"
#include "diff/unifieddiffview.h"
#include "git/documentbuilder.h"
#include "git/repository.h"
#include "agentinstructions.h"
#include "icons.h"
#include "island.h"
#include "theme/theme.h"

#include <QAbstractButton>
#include <QAction>
#include <QButtonGroup>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QRectF>
#include <QPixmap>
#include <QGuiApplication>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QFontMetrics>

#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QHideEvent>
#include <QLabel>
#include <QMenu>
#include "app/menustyle.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QSvgRenderer>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QtConcurrent>

#include <algorithm>
#include <functional>
#include <vector>

#include "perf/perflog.h"

namespace belka::app {

namespace {

constexpr int kSideView = 0;
constexpr int kUnifiedView = 1;
constexpr int kMessageView = 2;
constexpr int kEmptyView = 3;
constexpr int kNameColumn = 0;
constexpr int kPathRole = Qt::UserRole;
constexpr int kKindRole = Qt::UserRole + 1;
constexpr int kAddedRole = Qt::UserRole + 2;
constexpr int kRemovedRole = Qt::UserRole + 3;
constexpr int kFolderRole = Qt::UserRole + 4;
constexpr int kCountRole = Qt::UserRole + 5;
constexpr int kDirRole = Qt::UserRole + 6;
constexpr int kRootRole = Qt::UserRole + 7;
constexpr int kChevronSize = 12;
constexpr int kFolderSize = 14;
constexpr int kFileSize = 14;
constexpr int kToolButtonWidth = 26;
constexpr int kToolButtonHeight = 22;
constexpr int kViewButtonSize = 24;
constexpr char kFileViewKey[] = "git/fileView";
constexpr char kFolderSvg[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/></svg>)";
constexpr char kFileSvg[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8z"/><path d="M14 3v5h5"/></svg>)";
constexpr char kTreeSvg[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M4 5h6M8 12h8M8 19h8M6 5v14M6 12h2M6 19h2"/></svg>)";
constexpr char kListSvg[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M8 6h12M8 12h12M8 18h12M4 6h.01M4 12h.01M4 18h.01"/></svg>)";
constexpr char kExpandSvg[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M7 5l5 5 5-5M7 13l5 5 5-5"/></svg>)";
constexpr char kCollapseSvg[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M7 11l5-5 5 5M7 19l5-5 5 5"/></svg>)";
constexpr char kSideBySideSvg[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="4" width="18" height="16" rx="2"/><path d="M12 4v16"/></svg>)";
constexpr char kUnifiedSvg[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="4" width="18" height="16" rx="2"/></svg>)";
constexpr int kPanelMinWidth = 220;
constexpr int kPanelMaxWidth = 600;
constexpr int kPanelDefaultWidth = 300;
constexpr char kPanelWidthKey[] = "git/panelWidth";
constexpr int kPollIntervalMs = 5000;
constexpr int kMaxPollIntervalMs = 30000;
constexpr int kPollLoadFactor = 10;

int pollIntervalAfter(qint64 loadMs)
{
    return int(std::clamp<qint64>(loadMs * kPollLoadFactor, kPollIntervalMs, kMaxPollIntervalMs));
}

QSettings panelSettings()
{
    return QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
}

const QColor kAddedColor{0x73, 0xBD, 0x79};
const QColor kModifiedColor{0x6F, 0x9F, 0xF5};
const QColor kRemovedColor{0xE0, 0x6C, 0x75};
const QColor kIconColor{0xC9, 0xCB, 0xD1};
const QColor kIconDisabledColor{0x5A, 0x5D, 0x63};
const QColor kBranchIconColor{0x9D, 0xA0, 0xA8};
const QColor kCheckBorder{0x5A, 0x5D, 0x63};
const QColor kTitleColor{0xDF, 0xE1, 0xE5};

QString hex(const QColor& color)
{
    return color.name(QColor::HexRgb);
}

QString gitToolStyleSheet()
{
    return QStringLiteral(R"(
        QWidget#gitTool { background: %1; }
        QWidget#gitSidebar, QWidget#gitDiffArea { background: %2; border-radius: %3px; }
        QWidget#gitToolbar { background: %4; }
        QWidget#gitSeparator, QWidget#gitBarSeparator { background: %5; }
        QLabel { color: %6; }
        QLabel[dim="true"] { color: %7; }
        QLabel#gitPanelTitle { color: %8; }
        QLabel#gitTab { background: %9; color: %8; border: 1px solid %10; border-radius: 4px; padding: 0 10px; }
        QToolButton#agentSelector { background: transparent; border: 1px solid #43454A; border-radius: 4px; }
        QToolButton#agentSelector:hover { background: %11; }
        QToolButton#agentSelector:disabled { border-color: #393B40; }
        QToolButton#agentSelector::menu-indicator { image: none; width: 0px; }
        QMenu#agentMenu { background: #2B2D30; border: 1px solid #43454A; border-radius: 6px; padding: 4px; }
        QMenu#agentMenu::item { padding: 0px; background: transparent; }
        QMenu#agentMenu::item:selected { background: transparent; }
        QLabel#worktreeName { color: #C8CCD4; }
        QToolButton#worktreeRemove { background: transparent; border: none; color: #7F8691; padding: 0px; }
        QToolButton#worktreeRemove:hover { color: #C8CCD4; }
        QPushButton#footerButton { background: %10; color: %12; border: none; border-radius: 4px; padding: 5px 12px; }
        QPushButton#footerButton:disabled { background: #393B40; color: %7; }
        QPushButton#approveButton { background: transparent; color: %8; border: 1px solid #4E5157; border-radius: 4px; padding: 5px 12px; }
        QPushButton[viewButton="true"] { background: transparent; border: none; border-radius: 4px; padding: 0; }
        QPushButton[viewButton="true"]:hover { background: %11; }
        QPushButton[viewButton="true"]:checked { background: #45484D; }
        QTreeWidget#gitTree { background: %2; color: %6; border: none; selection-background-color: transparent; selection-color: %6; }
        QTreeWidget#gitTree::branch { image: none; border-image: none; background: transparent; }
        QTreeWidget#gitTree::branch:selected { background: %9; }
        QTreeWidget#gitTree QScrollBar:vertical { background: transparent; width: 8px; margin: 0; border: none; }
        QTreeWidget#gitTree QScrollBar::handle:vertical { background: #45484D; border-radius: 4px; min-height: 24px; }
        QTreeWidget#gitTree QScrollBar::add-line:vertical, QTreeWidget#gitTree QScrollBar::sub-line:vertical { height: 0px; border: none; background: transparent; }
        QTreeWidget#gitTree QScrollBar::add-page:vertical, QTreeWidget#gitTree QScrollBar::sub-page:vertical { background: transparent; }
        QToolButton#backToConsoleButton { background: transparent; color: %6; border: none; border-radius: 4px; padding: 2px 8px; }
        QToolButton#backToConsoleButton:hover { background: %11; }
    )")
        .arg(hex(theme::chrome), hex(theme::island), QString::number(theme::islandRadius), hex(theme::islandToolbar),
             hex(theme::separator), hex(theme::text), hex(theme::textDim), hex(kTitleColor), theme::css(theme::accentSoft()),
             theme::accent().name(), hex(theme::hover), theme::accentText().name())
        + theme::comboStyleSheet();
}

int rowHeight()
{
    return theme::px(24);
}

QFont panelTitleFont()
{
    QFont font = theme::uiFont();
    font.setBold(true);
    font.setPixelSize(theme::px(13));
    return font;
}

// Labels and buttons do not follow the view font once the stylesheet is set, so they get it explicitly.
void applyChromeFont(QWidget* root)
{
    const QFont font = theme::uiFont();
    for (QWidget* child : root->findChildren<QWidget*>()) {
        if ((qobject_cast<QLabel*>(child) || qobject_cast<QAbstractButton*>(child) || qobject_cast<QComboBox*>(child) || qobject_cast<QTreeWidget*>(child))
            && !child->property("monoText").toBool())
            child->setFont(font);
    }
}

QLabel* makeLabel(const QString& text, bool dim = false)
{
    auto* label = new QLabel(text);
    if (dim)
        label->setProperty("dim", true);
    return label;
}

QPushButton* makeButton(const QString& text, const QString& name, bool checkable = false)
{
    auto* button = new QPushButton(text);
    button->setObjectName(name);
    button->setCheckable(checkable);
    return button;
}

QIcon stateIcon(icons::Icon which, int size)
{
    QIcon result;
    result.addPixmap(icons::icon(which, kIconColor, size).pixmap(size), QIcon::Normal);
    result.addPixmap(icons::icon(which, kIconDisabledColor, size).pixmap(size), QIcon::Disabled);
    return result;
}

QPushButton* makeIconButton(icons::Icon which, const QString& name, const QString& tooltip,
                            QSize box = QSize(kToolButtonWidth, kToolButtonHeight), int iconSize = 16)
{
    auto* button = makeButton(QString(), name);
    button->setProperty("viewButton", true);
    button->setToolTip(tooltip);
    const auto restyle = [button, which, box, iconSize] {
        button->setIcon(stateIcon(which, theme::px(iconSize)));
        button->setIconSize(QSize(theme::px(iconSize), theme::px(iconSize)));
        button->setFixedSize(theme::px(box.width()), theme::px(box.height()));
    };
    restyle();
    QObject::connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged, button, restyle);
    return button;
}

QWidget* makeSeparator(QWidget* parent)
{
    auto* line = new QWidget(parent);
    line->setObjectName(QStringLiteral("gitSeparator"));
    line->setAttribute(Qt::WA_StyledBackground);
    line->setFixedHeight(1);
    return line;
}

QWidget* makeVerticalSeparator(QWidget* parent)
{
    auto* line = new QWidget(parent);
    line->setObjectName(QStringLiteral("gitBarSeparator"));
    line->setAttribute(Qt::WA_StyledBackground);
    line->setFixedSize(1, 16);
    return line;
}

QPixmap svgPixmap(const char* markup, const QColor& color, int size)
{
    static QHash<QString, QPixmap> cache;
    const QString key = QString::fromLatin1(markup) + hex(color) + QString::number(size);
    if (cache.contains(key))
        return cache.value(key);
    QByteArray svg(markup);
    svg.replace("currentColor", hex(color).toLatin1());
    QSvgRenderer renderer(svg);
    QPixmap pixmap(size * 2, size * 2);
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(2);
    QPainter painter(&pixmap);
    renderer.render(&painter, QRectF(0, 0, size, size));
    painter.end();
    cache.insert(key, pixmap);
    return pixmap;
}

QPushButton* makeSvgButton(const QString& name, const char* svg, const QString& tooltip, QSize size, bool checkable)
{
    auto* button = makeButton(QString(), name, checkable);
    button->setProperty("viewButton", true);
    button->setToolTip(tooltip);
    const auto restyle = [button, svg, size] {
        button->setIcon(QIcon(svgPixmap(svg, kIconColor, theme::px(16))));
        button->setIconSize(QSize(theme::px(16), theme::px(16)));
        button->setFixedSize(theme::px(size.width()), theme::px(size.height()));
    };
    restyle();
    QObject::connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged, button, restyle);
    return button;
}

constexpr int kMaxSideLines = 5000;
constexpr int kCheckSize = 14;
constexpr int kRowPadding = 8;
constexpr int kSideGap = 6;

struct TargetResult {
    bool opened = false;
    QString error;
    QString branch;
    QString shortBase;
    QList<git::FileChange> changes;
};

struct FileResult {
    QString error;
    bool listStale = false;
    bool binary = false;
    int lines = 0;
    diff::DiffDocument document;
};

TargetResult loadTarget(const QString& worktree, const QString& baseRef)
{
    perf::Span span(QStringLiteral("loadTarget"), worktree);
    TargetResult result;
    QString error;
    auto repo = git::Repository::open(worktree, &error);
    if (!repo) {
        result.error = error;
        return result;
    }
    result.opened = true;
    result.branch = repo->currentBranch();
    if (const auto base = repo->mergeBase(baseRef))
        result.shortBase = base->left(7);
    error.clear();
    result.changes = repo->changes(baseRef, &error);
    result.error = error;
    return result;
}

FileResult loadFileDiff(const QString& worktree, const QString& baseRef, const QString& path)
{
    perf::Span span(QStringLiteral("loadFileDiff"), path);
    FileResult result;
    QString error;
    auto repo = git::Repository::open(worktree, &error);
    if (!repo) {
        result.error = error.isEmpty() ? QCoreApplication::translate("belka::app::GitToolView", "Repository unavailable") : error;
        return result;
    }
    const auto fileDiff = repo->fileDiff(baseRef, path, &error);
    if (!fileDiff) {
        result.error = error.isEmpty() ? QCoreApplication::translate("belka::app::GitToolView", "File unavailable") : error;
        result.listStale = true;
        return result;
    }
    if (fileDiff->change.binary) {
        result.binary = true;
        return result;
    }
    diff::DiffDocument document = git::toDocument(*fileDiff);
    result.lines = qMax(document.leftLines.size(), document.rightLines.size());
    if (result.lines > kMaxSideLines)
        return result;
    result.document = std::move(document);
    return result;
}

const git::FileChange* findChange(const QList<git::FileChange>& list, const QString& path)
{
    for (const auto& change : list)
        if (change.path == path)
            return &change;
    return nullptr;
}

bool sameChange(const git::FileChange& a, const git::FileChange& b)
{
    return a.path == b.path && a.kind == b.kind && a.additions == b.additions && a.deletions == b.deletions;
}

bool sameChanges(const QList<git::FileChange>& a, const QList<git::FileChange>& b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (!sameChange(a.at(i), b.at(i)))
            return false;
    return true;
}

QString directoryOf(const QString& path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : path.left(slash);
}

QString fileNameOf(const QString& path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? path : path.mid(slash + 1);
}

QString fileCountText(int count)
{
    if (count == 0)
        return QCoreApplication::translate("belka::app::GitToolView", "0 files");
    return QCoreApplication::translate("belka::app::GitToolView", "%n file(s)", nullptr, count);
}

QString agentCountText(int count)
{
    if (count == 0)
        return QCoreApplication::translate("belka::app::GitToolView", "0 agents");
    return QCoreApplication::translate("belka::app::GitToolView", "%n agent(s)", nullptr, count);
}

bool isFolder(const QTreeWidgetItem* item)
{
    return item->data(kNameColumn, kFolderRole).toBool();
}

bool isRoot(const QTreeWidgetItem* item)
{
    return item->data(kNameColumn, kRootRole).toBool();
}

int indexIn(const QList<QTreeWidgetItem*>& items, const QString& path)
{
    for (int i = 0; i < items.size(); ++i)
        if (items.at(i)->data(kNameColumn, kPathRole).toString() == path)
            return i;
    return -1;
}

void collectFiles(const QTreeWidgetItem* parent, QList<QTreeWidgetItem*>& out)
{
    for (int i = 0; i < parent->childCount(); ++i) {
        QTreeWidgetItem* child = parent->child(i);
        if (isFolder(child))
            collectFiles(child, out);
        else if (!child->data(kNameColumn, kPathRole).toString().isEmpty())
            out.append(child);
    }
}

void setDescendantsExpanded(QTreeWidgetItem* parent, bool expanded)
{
    for (int i = 0; i < parent->childCount(); ++i) {
        QTreeWidgetItem* child = parent->child(i);
        if (isFolder(child) && !isRoot(child))
            child->setExpanded(expanded);
        setDescendantsExpanded(child, expanded);
    }
}

struct DirNode {
    QString name;
    QString key;
    std::vector<DirNode> folders;
    std::vector<const git::FileChange*> files;
};

DirNode& childDir(DirNode& parent, const QString& name)
{
    for (DirNode& folder : parent.folders)
        if (folder.name == name)
            return folder;
    const QString key = parent.key.isEmpty() ? name : parent.key + QLatin1Char('/') + name;
    parent.folders.push_back(DirNode{name, key, {}, {}});
    return parent.folders.back();
}

void sortDirs(DirNode& dir)
{
    std::sort(dir.folders.begin(), dir.folders.end(), [](const DirNode& a, const DirNode& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    std::sort(dir.files.begin(), dir.files.end(), [](const git::FileChange* a, const git::FileChange* b) {
        return fileNameOf(a->path).compare(fileNameOf(b->path), Qt::CaseInsensitive) < 0;
    });
    for (DirNode& folder : dir.folders)
        sortDirs(folder);
}

DirNode buildDirTree(const QList<git::FileChange>& changes)
{
    DirNode root;
    for (const auto& change : changes) {
        DirNode* node = &root;
        const QStringList parts = change.path.split(QLatin1Char('/'));
        for (qsizetype i = 0; i + 1 < parts.size(); ++i)
            node = &childDir(*node, parts.at(i));
        node->files.push_back(&change);
    }
    sortDirs(root);
    return root;
}

int countFiles(const DirNode& dir)
{
    int count = static_cast<int>(dir.files.size());
    for (const DirNode& folder : dir.folders)
        count += countFiles(folder);
    return count;
}

QTreeWidgetItem* addRootItem(QTreeWidgetItem* parent, int count)
{
    auto* item = new QTreeWidgetItem(parent);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    item->setText(kNameColumn, QCoreApplication::translate("belka::app::GitToolView", "Changes"));
    item->setData(kNameColumn, kFolderRole, true);
    item->setData(kNameColumn, kRootRole, true);
    item->setData(kNameColumn, kCountRole, count);
    item->setCheckState(kNameColumn, Qt::Unchecked);
    item->setSizeHint(kNameColumn, QSize(0, rowHeight()));
    return item;
}

QTreeWidgetItem* addFileItem(QTreeWidgetItem* parent, const git::FileChange& change, const QSet<QString>& reviewed,
                             bool showDir)
{
    auto* item = new QTreeWidgetItem(parent);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    item->setText(kNameColumn, change.path);
    item->setData(kNameColumn, kPathRole, change.path);
    item->setData(kNameColumn, kKindRole, static_cast<int>(change.kind));
    item->setData(kNameColumn, kAddedRole, change.additions);
    item->setData(kNameColumn, kRemovedRole, change.deletions);
    item->setData(kNameColumn, kDirRole, showDir ? directoryOf(change.path) : QString());
    item->setToolTip(kNameColumn, change.path);
    item->setCheckState(kNameColumn, reviewed.contains(change.path) ? Qt::Checked : Qt::Unchecked);
    item->setSizeHint(kNameColumn, QSize(0, rowHeight()));
    return item;
}

void addChildren(QTreeWidgetItem* parent, const DirNode& dir, const QSet<QString>& reviewed);

void addDirectory(QTreeWidgetItem* parent, const DirNode& dir, const QSet<QString>& reviewed)
{
    const DirNode* node = &dir;
    QString name = dir.name;
    while (node->files.empty() && node->folders.size() == 1) {
        node = &node->folders.front();
        name += QLatin1Char('/') + node->name;
    }
    auto* item = new QTreeWidgetItem(parent);
    item->setFlags(Qt::ItemIsEnabled);
    item->setText(kNameColumn, name);
    item->setData(kNameColumn, kFolderRole, true);
    item->setData(kNameColumn, kPathRole, node->key);
    item->setData(kNameColumn, kCountRole, countFiles(*node));
    item->setSizeHint(kNameColumn, QSize(0, rowHeight()));
    addChildren(item, *node, reviewed);
    item->setExpanded(true);
}

void addChildren(QTreeWidgetItem* parent, const DirNode& dir, const QSet<QString>& reviewed)
{
    for (const DirNode& folder : dir.folders)
        addDirectory(parent, folder, reviewed);
    for (const git::FileChange* change : dir.files)
        addFileItem(parent, *change, reviewed, false);
}

void resizeRows(QTreeWidgetItem* parent)
{
    for (int i = 0; i < parent->childCount(); ++i) {
        QTreeWidgetItem* child = parent->child(i);
        child->setSizeHint(kNameColumn, QSize(0, rowHeight()));
        resizeRows(child);
    }
}

class ElidedLabel : public QLabel {
public:
    explicit ElidedLabel(QWidget* parent) : QLabel(parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }

    void setFullText(const QString& text)
    {
        fullText = text;
        setToolTip(text);
        refreshElision();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        refreshElision();
    }

private:
    void refreshElision()
    {
        QLabel::setText(fontMetrics().elidedText(fullText, Qt::ElideMiddle, contentsRect().width()));
    }

    QString fullText;
};

constexpr int kMenuRowHeight = 28;
constexpr int kMenuMinWidth = 360;
constexpr int kMenuRadius = 4;
const QColor kMenuHoverColor{0x39, 0x3B, 0x40};
const QColor kMenuDetailColor{0x7F, 0x86, 0x91};

QString shortPath(const QString& path)
{
    const QString home = QDir::homePath();
    return path.startsWith(home) ? QString(path).replace(0, home.size(), QStringLiteral("~")) : path;
}

class MenuRow : public QWidget {
public:
    explicit MenuRow(QWidget* parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("worktreeRow"));
        setFixedHeight(theme::px(kMenuRowHeight));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(theme::px(10), 0, theme::px(6), 0);
        layout->setSpacing(theme::px(8));
        marker = new QLabel(this);
        marker->setObjectName(QStringLiteral("worktreeMarker"));
        marker->setFixedSize(theme::px(14), theme::px(14));
        marker->setAlignment(Qt::AlignCenter);
        marker->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(marker);
        name = new QLabel(this);
        name->setObjectName(QStringLiteral("worktreeName"));
        QFont font = name->font();
        font.setWeight(QFont::DemiBold);
        name->setFont(font);
        name->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(name);
        detail = new ElidedLabel(this);
        detail->setObjectName(QStringLiteral("worktreeDetail"));
        detail->setProperty("dim", true);
        detail->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(detail, 1);
    }

    void setDot(const QColor& color)
    {
        QPixmap pixmap(marker->size() * devicePixelRatioF());
        pixmap.setDevicePixelRatio(devicePixelRatioF());
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(QRectF(marker->width() / 2.0 - 4, marker->height() / 2.0 - 4, 8, 8));
        marker->setPixmap(pixmap);
    }

    void setPlus()
    {
        marker->setText(QStringLiteral("+"));
        marker->setStyleSheet(QStringLiteral("color: %1;").arg(kIconColor.name()));
    }

    void setTitle(const QString& text, const QString& detailText)
    {
        name->setText(text);
        detail->setFullText(detailText);
    }

    QToolButton* addRemoveButton()
    {
        remove = new QToolButton(this);
        remove->setObjectName(QStringLiteral("worktreeRemove"));
        remove->setText(QStringLiteral("×"));
        remove->setToolTip(QCoreApplication::translate("belka::app::GitToolView", "Remove this worktree"));
        remove->setAutoRaise(true);
        remove->setFixedSize(theme::px(20), theme::px(20));
        QSizePolicy policy = remove->sizePolicy();
        policy.setRetainSizeWhenHidden(true);
        remove->setSizePolicy(policy);
        remove->hide();
        layout()->addWidget(remove);
        return remove;
    }

    void setCurrent(bool current)
    {
        isCurrent = current;
        setProperty("current", current);
        update();
    }

    void setActivated(std::function<void()> callback)
    {
        activated = std::move(callback);
    }

protected:
    void enterEvent(QEnterEvent*) override
    {
        setHovered(true);
    }

    void leaveEvent(QEvent*) override
    {
        if (!rect().contains(mapFromGlobal(QCursor::pos())))
            setHovered(false);
    }

    void paintEvent(QPaintEvent*) override
    {
        const QColor fill = hovered ? kMenuHoverColor : isCurrent ? theme::sidebarSelection : QColor();
        if (!fill.isValid())
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(QRectF(rect()).adjusted(4, 1, -4, -1), kMenuRadius, kMenuRadius);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()) && activated)
            activated();
    }

private:
    void setHovered(bool value)
    {
        hovered = value;
        if (remove)
            remove->setVisible(value);
        update();
    }

    QLabel* marker = nullptr;
    QLabel* name = nullptr;
    ElidedLabel* detail = nullptr;
    QToolButton* remove = nullptr;
    std::function<void()> activated;
    bool hovered = false;
    bool isCurrent = false;
};

class FileRowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const QRect row = option.rect;
        painter->save();
        if (option.state & QStyle::State_Selected)
            fillRow(painter, row, theme::accentSoft());
        else if (option.state & QStyle::State_MouseOver)
            fillRow(painter, row, theme::hover);

        if (index.data(kRootRole).toBool())
            paintRoot(painter, option, index);
        else if (index.data(kFolderRole).toBool())
            paintFolder(painter, option, index);
        else
            paintFile(painter, option, index);
        painter->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override
    {
        if (event->type() != QEvent::MouseButtonRelease)
            return QStyledItemDelegate::editorEvent(event, model, option, index);
        const bool root = index.data(kRootRole).toBool();
        if (index.data(kFolderRole).toBool() && !root)
            return false;
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (!checkRect(option.rect, root).contains(mouse->position().toPoint()))
            return false;
        const bool checked = index.data(Qt::CheckStateRole).toInt() == Qt::Checked;
        return model->setData(index, static_cast<int>(checked ? Qt::Unchecked : Qt::Checked), Qt::CheckStateRole);
    }

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override
    {
        return QSize(0, rowHeight());
    }

private:
    static void fillRow(QPainter* painter, const QRect& row, const QColor& color)
    {
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(color);
        painter->drawRoundedRect(QRectF(0, row.top(), row.right() + 1, row.height()), 4, 4);
    }

    static QRect checkRect(const QRect& row, bool root)
    {
        const int left = row.left() + kRowPadding + (root ? kChevronSize + kSideGap : 0);
        return QRect(left, row.top() + (row.height() - kCheckSize) / 2, kCheckSize, kCheckSize);
    }

    static void paintChevron(QPainter* painter, const QRect& row, bool open)
    {
        const int centerY = row.top() + row.height() / 2;
        const int chevronLeft = row.left() + kRowPadding;
        const QPixmap chevron = icons::icon(icons::Icon::ChevronDown, kIconColor, kChevronSize).pixmap(kChevronSize);
        painter->save();
        painter->translate(chevronLeft + kChevronSize / 2.0, centerY);
        if (!open)
            painter->rotate(-90);
        painter->drawPixmap(QPointF(-kChevronSize / 2.0, -kChevronSize / 2.0), chevron);
        painter->restore();
    }

    void paintFile(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
    {
        const QRect row = option.rect;
        const QRect box = checkRect(row, false);
        paintCheckBox(painter, box, static_cast<Qt::CheckState>(index.data(Qt::CheckStateRole).toInt()));

        const int iconLeft = box.right() + kSideGap;
        painter->drawPixmap(iconLeft, row.top() + (row.height() - kFileSize) / 2,
                            svgPixmap(kFileSvg, kBranchIconColor, kFileSize));
        const int textLeft = iconLeft + kFileSize + kSideGap;

        const auto kind = static_cast<git::ChangeKind>(index.data(kKindRole).toInt());
        const QString name = fileNameOf(index.data(kPathRole).toString());
        const QString dir = index.data(kDirRole).toString();

        QFont nameFont = option.font;
        QFont dirFont = option.font;
        if (dirFont.pointSizeF() > 0)
            dirFont.setPointSizeF(dirFont.pointSizeF() * 0.9);
        QColor nameColor = theme::text;
        if (kind == git::ChangeKind::Added || kind == git::ChangeKind::Untracked) {
            nameColor = kAddedColor;
        } else if (kind == git::ChangeKind::Modified || kind == git::ChangeKind::Renamed) {
            nameColor = kModifiedColor;
        } else if (kind == git::ChangeKind::Deleted) {
            nameFont.setStrikeOut(true);
            nameColor = theme::textDim;
        }

        const QFontMetrics statsMetrics(option.font);
        const QString added = QStringLiteral("+%1").arg(index.data(kAddedRole).toInt());
        const QString removed = QStringLiteral("−%1").arg(index.data(kRemovedRole).toInt());
        const int addedWidth = statsMetrics.horizontalAdvance(added);
        const int removedWidth = statsMetrics.horizontalAdvance(removed);
        const int statsLeft = row.right() - kRowPadding - (addedWidth + kSideGap + removedWidth);
        const int available = qMax(0, statsLeft - kRowPadding - textLeft);

        const QFontMetrics nameMetrics(nameFont);
        const QString shownName = nameMetrics.elidedText(name, Qt::ElideRight, available);
        const int nameWidth = nameMetrics.horizontalAdvance(shownName);
        painter->setFont(nameFont);
        painter->setPen(nameColor);
        painter->drawText(QRect(textLeft, row.top(), available, row.height()), Qt::AlignVCenter | Qt::AlignLeft,
                          shownName);

        const int dirAvailable = available - nameWidth - kRowPadding;
        if (!dir.isEmpty() && dirAvailable > kRowPadding * 4) {
            const int dirLeft = textLeft + nameWidth + kRowPadding;
            painter->setFont(dirFont);
            painter->setPen(theme::textDim);
            painter->drawText(QRect(dirLeft, row.top(), dirAvailable, row.height()), Qt::AlignVCenter | Qt::AlignLeft,
                              QFontMetrics(dirFont).elidedText(dir, Qt::ElideMiddle, dirAvailable));
        }

        painter->setFont(option.font);
        painter->setPen(kAddedColor);
        painter->drawText(QRect(statsLeft, row.top(), addedWidth, row.height()), Qt::AlignVCenter | Qt::AlignLeft, added);
        painter->setPen(kRemovedColor);
        painter->drawText(QRect(statsLeft + addedWidth + kSideGap, row.top(), removedWidth, row.height()),
                          Qt::AlignVCenter | Qt::AlignLeft, removed);
    }

    void paintFolder(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
    {
        const QRect row = option.rect;
        const int centerY = row.top() + row.height() / 2;
        const int chevronLeft = row.left() + kRowPadding;
        paintChevron(painter, row, option.state & QStyle::State_Open);

        const int iconLeft = chevronLeft + kChevronSize + kSideGap;
        painter->drawPixmap(iconLeft, centerY - kFolderSize / 2, svgPixmap(kFolderSvg, kBranchIconColor, kFolderSize));

        painter->setFont(option.font);
        const QString count = QString::number(index.data(kCountRole).toInt());
        const int countWidth = QFontMetrics(option.font).horizontalAdvance(count);
        const int countLeft = row.right() - kRowPadding - countWidth;
        painter->setPen(theme::textDim);
        painter->drawText(QRect(countLeft, row.top(), countWidth, row.height()), Qt::AlignVCenter | Qt::AlignLeft, count);

        const int nameLeft = iconLeft + kFolderSize + kSideGap;
        const int nameWidth = qMax(0, countLeft - kSideGap * 2 - nameLeft);
        painter->setPen(theme::text);
        painter->drawText(QRect(nameLeft, row.top(), nameWidth, row.height()), Qt::AlignVCenter | Qt::AlignLeft,
                          QFontMetrics(option.font).elidedText(index.data(Qt::DisplayRole).toString(),
                                                               Qt::ElideMiddle, nameWidth));
    }

    void paintRoot(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
    {
        const QRect row = option.rect;
        paintChevron(painter, row, option.state & QStyle::State_Open);
        const QRect box = checkRect(row, true);
        paintCheckBox(painter, box, static_cast<Qt::CheckState>(index.data(Qt::CheckStateRole).toInt()));

        const int nameLeft = box.right() + kSideGap;
        const QString count = fileCountText(index.data(kCountRole).toInt());
        const int countWidth = QFontMetrics(option.font).horizontalAdvance(count);
        const int countLeft = row.right() - kRowPadding - countWidth;
        painter->setFont(option.font);
        painter->setPen(theme::textDim);
        painter->drawText(QRect(countLeft, row.top(), countWidth, row.height()), Qt::AlignVCenter | Qt::AlignLeft, count);

        QFont titleFont = option.font;
        titleFont.setBold(true);
        const int nameWidth = qMax(0, countLeft - kSideGap * 2 - nameLeft);
        painter->setFont(titleFont);
        painter->setPen(kTitleColor);
        painter->drawText(QRect(nameLeft, row.top(), nameWidth, row.height()), Qt::AlignVCenter | Qt::AlignLeft,
                          QFontMetrics(titleFont).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight,
                                                             nameWidth));
    }

    static void paintCheckBox(QPainter* painter, const QRect& box, Qt::CheckState state)
    {
        painter->setRenderHint(QPainter::Antialiasing);
        if (state == Qt::Unchecked) {
            painter->setPen(QPen(kCheckBorder, 1));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            return;
        }
        painter->setPen(Qt::NoPen);
        painter->setBrush(theme::accent());
        painter->drawRoundedRect(box, 3, 3);
        if (state == Qt::PartiallyChecked) {
            painter->setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(box.left() + 4, box.center().y(), box.right() - 4, box.center().y());
            return;
        }
        const QPixmap mark = icons::icon(icons::Icon::Check, Qt::white, 10).pixmap(10);
        painter->drawPixmap(box.center() - QPoint(mark.width() / 2, mark.height() / 2), mark);
    }
};

class SplitterHandle : public QSplitterHandle {
public:
    SplitterHandle(Qt::Orientation orientation, QSplitter* parent) : QSplitterHandle(orientation, parent) {}

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (!hovered)
            return;
        QPainter painter(this);
        painter.fillRect(QRect(width() / 2 - 1, 0, 2, height()), theme::accent());
    }

    void enterEvent(QEnterEvent*) override
    {
        hovered = true;
        update();
    }

    void leaveEvent(QEvent*) override
    {
        hovered = false;
        update();
    }

private:
    bool hovered = false;
};

class Splitter : public QSplitter {
public:
    using QSplitter::QSplitter;

protected:
    QSplitterHandle* createHandle() override { return new SplitterHandle(orientation(), this); }
};

}

struct GitToolView::Private {
    explicit Private(GitToolView* owner) : q(owner) {}

    GitToolView* q;
    QList<ReviewTarget> targets;
    QHash<QString, QSet<QString>> reviewed;
    QString currentPane;
    QString currentFile;
    QString branch;
    QString shortBase;
    bool documentShown = false;
    bool loading = false;
    int targetGeneration = 0;
    int fileGeneration = 0;
    bool fileClosedByUser = false;
    QList<git::FileChange> changes;
    bool treeMode = true;
    QTimer* pollTimer = nullptr;
    QFutureWatcher<TargetResult>* pollWatcher = nullptr;

    QToolButton* agentSelector = nullptr;
    ElidedLabel* agentName = nullptr;
    QLabel* agentCountLabel = nullptr;
    QMenu* agentMenu = nullptr;
    QHash<QString, MenuRow*> rowLabels;
    bool unsupported = false;
    QWidget* emptyPage = nullptr;
    QLabel* emptyTitle = nullptr;
    QLabel* emptyCommand = nullptr;
    QPushButton* emptyAddButton = nullptr;
    QWidget* promptRow = nullptr;
    QComboBox* promptAgentBox = nullptr;
    QPushButton* sendPromptButton = nullptr;
    QPushButton* copyPromptButton = nullptr;
    QLabel* promptHint = nullptr;
    QList<PromptAgent> promptAgents;
    ElidedLabel* branchLabel = nullptr;
    QLabel* worktreeLabel = nullptr;
    QTreeWidget* tree = nullptr;
    QLabel* tabLabel = nullptr;
    QPushButton* closeFileButton = nullptr;
    QLabel* pathLabel = nullptr;
    QLabel* fileCountLabel = nullptr;
    QLabel* chunkLabel = nullptr;
    QLabel* messageLabel = nullptr;
    QLabel* pendingLabel = nullptr;
    QPushButton* sendButton = nullptr;
    QPushButton* prevChunkButton = nullptr;
    QPushButton* nextChunkButton = nullptr;
    QPushButton* prevFileButton = nullptr;
    QPushButton* nextFileButton = nullptr;
    QPushButton* treeButton = nullptr;
    QPushButton* flatButton = nullptr;
    QPushButton* expandButton = nullptr;
    QPushButton* collapseButton = nullptr;
    QPushButton* sideButton = nullptr;
    QPushButton* markButton = nullptr;
    QStackedWidget* stack = nullptr;
    diff::SideBySideDiffView* sideView = nullptr;
    diff::UnifiedDiffView* unifiedView = nullptr;
    diff::DiffDocument shownDocument;
    bool sideStale = false;
    bool unifiedStale = false;
    int shownChunk = -1;

    const ReviewTarget* findTarget(const QString& paneId) const
    {
        for (const auto& target : targets)
            if (target.paneId == paneId)
                return &target;
        return nullptr;
    }

    const ReviewTarget* currentTarget() const
    {
        return findTarget(currentPane);
    }

    void rebuildAgentMenu()
    {
        agentMenu->clear();
        rowLabels.clear();
        agentMenu->setMinimumWidth(qMax(theme::px(kMenuMinWidth), agentSelector->width()));
        for (const auto& target : targets) {
            const QString paneId = target.paneId;
            auto* row = new MenuRow(agentMenu);
            row->setDot(statusColor(paneId));
            row->setTitle(target.name, QStringLiteral("%1  ·  %2").arg(shortPath(target.worktree), target.baseRef));
            row->setActivated([this, paneId] {
                agentMenu->close();
                if (paneId != currentPane)
                    openTarget(paneId, false);
            });
            QToolButton* remove = row->addRemoveButton();
            QObject::connect(remove, &QToolButton::clicked, q, [this, paneId] {
                agentMenu->close();
                emit q->clearWorktreeRequested(paneId);
            });
            auto* action = new QWidgetAction(agentMenu);
            action->setDefaultWidget(row);
            agentMenu->addAction(action);
            rowLabels.insert(paneId, row);
        }
        if (!unsupported) {
            if (!targets.isEmpty())
                agentMenu->addSeparator();
            auto* row = new MenuRow(agentMenu);
            row->setObjectName(QStringLiteral("worktreeAdd"));
            row->setPlus();
            row->setTitle(QCoreApplication::translate("belka::app::GitToolView", "Add worktree…"), QString());
            row->setActivated([this] {
                agentMenu->close();
                emit q->addWorktreeRequested();
            });
            auto* action = new QWidgetAction(agentMenu);
            action->setDefaultWidget(row);
            agentMenu->addAction(action);
        }
        updateAgentSelector();
    }

    QColor statusColor(const QString& paneId) const
    {
        for (const PromptAgent& agent : promptAgents)
            if (agent.paneId == paneId && agent.blocked)
                return theme::statusBlocked;
        return theme::statusIdle;
    }

    void updateAgentSelector()
    {
        const ReviewTarget* target = currentTarget();
        agentName->setFullText(target ? target->name : QString());
        agentSelector->setToolTip(target ? target->name : QString());
        agentSelector->setEnabled(!targets.isEmpty());
        agentCountLabel->setText(agentCountText(targets.size()));
        for (auto it = rowLabels.constBegin(); it != rowLabels.constEnd(); ++it)
            it.value()->setCurrent(it.key() == currentPane);
    }

    void updateBranch()
    {
        const ReviewTarget* target = currentTarget();
        if (!target) {
            branchLabel->setFullText(QString());
            worktreeLabel->clear();
            return;
        }
        branchLabel->setFullText(QStringLiteral("%1 → %2").arg(branch, target->baseRef));
        worktreeLabel->setText(target->worktree);
    }

    void showLoading()
    {
        const QSignalBlocker blocker(tree);
        tree->clear();
        auto* item = new QTreeWidgetItem(tree);
        item->setText(kNameColumn, QCoreApplication::translate("belka::app::GitToolView", "Loading…"));
        item->setFlags(Qt::NoItemFlags);
        item->setForeground(kNameColumn, theme::textDim);
    }

    void openTarget(const QString& paneId, bool keepFile)
    {
        const ReviewTarget* target = findTarget(paneId);
        if (!target)
            return;
        if (!keepFile && loading && paneId == currentPane)
            return;

        const QString previousFile = keepFile ? currentFile : QString();
        fileClosedByUser = false;
        const bool changed = paneId != currentPane;
        currentPane = paneId;
        updateAgentSelector();

        const int generation = ++targetGeneration;
        branch = QStringLiteral("…");
        shortBase.clear();
        currentFile.clear();
        loading = true;
        updateBranch();
        showLoading();
        updateControls();
        if (changed)
            emit q->currentTargetChanged(paneId);

        auto* watcher = new QFutureWatcher<TargetResult>(q);
        QObject::connect(watcher, &QFutureWatcher<TargetResult>::finished, q,
                         [this, watcher, generation, previousFile] {
                             if (generation == targetGeneration)
                                 applyTarget(watcher->result(), previousFile);
                             watcher->deleteLater();
                         });
        const QString worktree = target->worktree;
        const QString baseRef = target->baseRef;
        watcher->setFuture(QtConcurrent::run([worktree, baseRef] { return loadTarget(worktree, baseRef); }));
    }

    void applyTarget(const TargetResult& result, const QString& previousFile)
    {
        loading = false;
        branch = result.opened ? result.branch : QStringLiteral("—");
        shortBase = result.shortBase;
        updateBranch();
        changes = result.changes;
        populateTree();
        currentFile.clear();
        if (!result.opened || !result.error.isEmpty())
            showMessage(result.error.isEmpty() ? QCoreApplication::translate("belka::app::GitToolView", "Repository unavailable") : result.error);
        else if (changes.isEmpty())
            showMessage(QCoreApplication::translate("belka::app::GitToolView", "No changes"));
        else
            selectPathOrFirst(previousFile);
        updateControls();
    }

    void showNoFileSelected()
    {
        showMessage(QCoreApplication::translate("belka::app::GitToolView", "Select a file to see the diff"));
    }

    void closeFile()
    {
        if (currentFile.isEmpty())
            return;
        fileClosedByUser = true;
        currentFile.clear();
        ++fileGeneration;
        {
            const QSignalBlocker blocker(tree);
            tree->setCurrentIndex(QModelIndex());
            tree->clearSelection();
        }
        showNoFileSelected();
        updateControls();
    }

    void pollNow()
    {
        const ReviewTarget* target = currentTarget();
        if (!target || loading || pollWatcher)
            return;
        const int generation = targetGeneration;
        auto* watcher = new QFutureWatcher<TargetResult>(q);
        pollWatcher = watcher;
        QElapsedTimer loadTimer;
        loadTimer.start();
        QObject::connect(watcher, &QFutureWatcher<TargetResult>::finished, q,
                         [this, watcher, generation, loadTimer] {
                             if (pollWatcher == watcher)
                                 pollWatcher = nullptr;
                             pollTimer->setInterval(pollIntervalAfter(loadTimer.elapsed()));
                             if (generation == targetGeneration && !loading)
                                 applyRefresh(watcher->result());
                             watcher->deleteLater();
                         });
        const QString worktree = target->worktree;
        const QString baseRef = target->baseRef;
        watcher->setFuture(QtConcurrent::run([worktree, baseRef] { return loadTarget(worktree, baseRef); }));
    }

    void applyRefresh(const TargetResult& result)
    {
        if (!result.opened || !result.error.isEmpty())
            return;
        if (result.branch == branch && result.shortBase == shortBase && sameChanges(result.changes, changes))
            return;

        const QString previousFile = currentFile;
        const git::FileChange* before = findChange(changes, previousFile);
        const git::FileChange* after = findChange(result.changes, previousFile);
        const bool fileChanged = before ? !after || !sameChange(*before, *after) : after != nullptr;
        const int scroll = tree->verticalScrollBar()->value();

        branch = result.branch;
        shortBase = result.shortBase;
        changes = result.changes;
        updateBranch();
        populateTree();
        tree->verticalScrollBar()->setValue(scroll);

        QTreeWidgetItem* item = fileItem(previousFile);
        if (changes.isEmpty()) {
            currentFile.clear();
            showMessage(QCoreApplication::translate("belka::app::GitToolView", "No changes"));
        } else if (fileClosedByUser) {
            currentFile.clear();
            showNoFileSelected();
        } else if (!item) {
            selectPathOrFirst(previousFile);
        } else {
            revealItem(item);
            {
                const QSignalBlocker blocker(tree);
                tree->setCurrentItem(item);
            }
            if (fileChanged)
                loadFile(previousFile);
        }
        updateControls();
    }

    void clear()
    {
        currentPane.clear();
        currentFile.clear();
        shortBase.clear();
        branch.clear();
        ++targetGeneration;
        loading = false;
        changes.clear();
        populateTree();
        updateBranch();
        showMessage(QCoreApplication::translate("belka::app::GitToolView", "No changes"));
        updateControls();
    }

    void populateTree()
    {
        const QSignalBlocker blocker(tree);
        tree->clear();
        if (changes.isEmpty())
            return;
        const QSet<QString> files = reviewed.value(currentPane);
        QTreeWidgetItem* root = addRootItem(tree->invisibleRootItem(), static_cast<int>(changes.size()));
        if (treeMode)
            addChildren(root, buildDirTree(changes), files);
        else
            for (const auto& change : changes)
                addFileItem(root, change, files, true);
        root->setExpanded(true);
        syncRootCheck();
    }

    QTreeWidgetItem* rootItem() const
    {
        if (tree->topLevelItemCount() == 0)
            return nullptr;
        QTreeWidgetItem* first = tree->topLevelItem(0);
        return isRoot(first) ? first : nullptr;
    }

    void syncRootCheck()
    {
        QTreeWidgetItem* root = rootItem();
        if (!root)
            return;
        const QList<QTreeWidgetItem*> items = fileItems();
        int marked = 0;
        for (const QTreeWidgetItem* item : items)
            if (item->checkState(kNameColumn) == Qt::Checked)
                ++marked;
        Qt::CheckState state = Qt::Unchecked;
        if (marked > 0)
            state = marked == items.size() ? Qt::Checked : Qt::PartiallyChecked;
        const QSignalBlocker blocker(tree);
        root->setCheckState(kNameColumn, state);
    }

    void setAllMarked(bool marked)
    {
        const Qt::CheckState wanted = marked ? Qt::Checked : Qt::Unchecked;
        for (QTreeWidgetItem* item : fileItems())
            if (item->checkState(kNameColumn) != wanted)
                item->setCheckState(kNameColumn, wanted);
        syncRootCheck();
    }

    void setFoldersExpanded(bool expanded)
    {
        setDescendantsExpanded(tree->invisibleRootItem(), expanded);
    }

    QList<QTreeWidgetItem*> fileItems() const
    {
        QList<QTreeWidgetItem*> items;
        collectFiles(tree->invisibleRootItem(), items);
        return items;
    }

    QTreeWidgetItem* fileItem(const QString& path) const
    {
        for (QTreeWidgetItem* item : fileItems())
            if (item->data(kNameColumn, kPathRole).toString() == path)
                return item;
        return nullptr;
    }

    void revealItem(QTreeWidgetItem* item)
    {
        for (QTreeWidgetItem* parent = item->parent(); parent; parent = parent->parent())
            parent->setExpanded(true);
    }

    void selectItem(QTreeWidgetItem* item)
    {
        revealItem(item);
        {
            const QSignalBlocker blocker(tree);
            tree->setCurrentItem(item);
        }
        tree->scrollToItem(item);
        loadFile(item->data(kNameColumn, kPathRole).toString());
    }

    void selectPathOrFirst(const QString& path)
    {
        const QList<QTreeWidgetItem*> items = fileItems();
        if (!items.isEmpty())
            selectItem(items.at(std::max(0, indexIn(items, path))));
    }

    void stepFile(int step)
    {
        const QList<QTreeWidgetItem*> items = fileItems();
        const int row = indexIn(items, currentFile);
        if (row < 0) {
            if (step > 0 && !items.isEmpty())
                selectItem(items.first());
            return;
        }
        const int target = row + step;
        if (target >= 0 && target < items.size())
            selectItem(items.at(target));
    }

    void advanceToUnreviewed()
    {
        const QList<QTreeWidgetItem*> items = fileItems();
        const QSet<QString> files = reviewed.value(currentPane);
        for (int row = indexIn(items, currentFile) + 1; row < items.size(); ++row) {
            if (!files.contains(items.at(row)->data(kNameColumn, kPathRole).toString())) {
                selectItem(items.at(row));
                return;
            }
        }
    }

    void setTreeMode(bool useTree)
    {
        treeMode = useTree;
        panelSettings().setValue(QLatin1String(kFileViewKey), QLatin1String(useTree ? "tree" : "flat"));
        treeButton->setChecked(useTree);
        flatButton->setChecked(!useTree);
        expandButton->setEnabled(useTree);
        collapseButton->setEnabled(useTree);
        if (loading)
            return;
        const QString keep = currentFile;
        populateTree();
        if (QTreeWidgetItem* item = fileItem(keep)) {
            revealItem(item);
            const QSignalBlocker blocker(tree);
            tree->setCurrentItem(item);
            tree->scrollToItem(item);
        }
        updateControls();
    }

    void toggleReviewed()
    {
        QTreeWidgetItem* item = fileItem(currentFile);
        if (!item)
            return;
        const bool marked = item->checkState(kNameColumn) != Qt::Checked;
        item->setCheckState(kNameColumn, marked ? Qt::Checked : Qt::Unchecked);
        if (marked)
            advanceToUnreviewed();
        updateControls();
    }

    void loadFile(const QString& path)
    {
        fileClosedByUser = false;
        currentFile = path;
        const int fileGen = ++fileGeneration;
        const int targetGen = targetGeneration;
        const ReviewTarget* target = currentTarget();
        if (!target || path.isEmpty()) {
            showMessage(QCoreApplication::translate("belka::app::GitToolView", "No changes"));
            updateControls();
            return;
        }

        updateControls();
        const QString worktree = target->worktree;
        const QString baseRef = target->baseRef;
        auto* watcher = new QFutureWatcher<FileResult>(q);
        QObject::connect(watcher, &QFutureWatcher<FileResult>::finished, q,
                         [this, watcher, targetGen, fileGen] {
                             if (targetGen == targetGeneration && fileGen == fileGeneration)
                                 applyFile(watcher->result());
                             watcher->deleteLater();
                         });
        watcher->setFuture(QtConcurrent::run([worktree, baseRef, path] { return loadFileDiff(worktree, baseRef, path); }));
    }

    void applyFile(const FileResult& result)
    {
        if (!result.error.isEmpty()) {
            showMessage(result.error);
            if (result.listStale)
                pollNow();
        } else if (result.binary) {
            showMessage(QCoreApplication::translate("belka::app::GitToolView", "Binary file"));
        } else if (result.lines > kMaxSideLines) {
            showMessage(QCoreApplication::translate("belka::app::GitToolView", "File too large for the side-by-side diff (%1 lines)").arg(result.lines));
        } else {
            shownDocument = result.document;
            sideStale = true;
            unifiedStale = true;
            mountActiveView();
            documentShown = true;
            showDocument();
            if (!shownDocument.chunks.isEmpty())
                goToChunk(0);
        }
        updateControls();
    }

    void mountActiveView()
    {
        if (sideActive()) {
            if (sideStale) {
                sideView->setDocument(shownDocument);
                sideStale = false;
            }
        } else if (unifiedStale) {
            unifiedView->setDocument(shownDocument);
            unifiedStale = false;
        }
    }

    void goToChunk(int index)
    {
        if (sideActive())
            sideView->goToChunk(index);
        else
            unifiedView->goToChunk(index);
    }

    void showMessage(const QString& text)
    {
        documentShown = false;
        messageLabel->setText(text);
        stack->setCurrentIndex(kMessageView);
    }

    void showNoTargets()
    {
        clear();
        emptyTitle->setText(unsupported ? QCoreApplication::translate("belka::app::GitToolView", "Review needs the Belka server.")
                                        : QCoreApplication::translate("belka::app::GitToolView", "No agent has reported the worktree it is working in."));
        emptyCommand->setVisible(!unsupported);
        promptRow->setVisible(!unsupported);
        emptyAddButton->setVisible(!unsupported);
        updatePromptControls();
        stack->setCurrentIndex(kEmptyView);
    }

    void rebuildPromptAgents(const QList<PromptAgent>& agents)
    {
        const QString previous = promptAgentBox->currentData().toString();
        promptAgents = agents;
        const QSignalBlocker blocker(promptAgentBox);
        promptAgentBox->clear();
        for (const PromptAgent& agent : agents) {
            const QString label = agent.blocked ? QCoreApplication::translate("belka::app::GitToolView", "%1 (blocked)").arg(agent.name) : agent.name;
            promptAgentBox->addItem(label, agent.paneId);
        }
        const int restored = promptAgentBox->findData(previous);
        if (restored >= 0)
            promptAgentBox->setCurrentIndex(restored);
        updatePromptControls();
    }

    const PromptAgent* selectedPromptAgent() const
    {
        const int index = promptAgentBox->currentIndex();
        return index >= 0 && index < promptAgents.size() ? &promptAgents.at(index) : nullptr;
    }

    void updatePromptControls()
    {
        const PromptAgent* agent = selectedPromptAgent();
        const bool canSend = agent && !agent->blocked;
        promptAgentBox->setEnabled(!promptAgents.isEmpty());
        sendPromptButton->setEnabled(canSend);
        copyPromptButton->setEnabled(!unsupported);
        QString hint;
        if (promptAgents.isEmpty())
            hint = QCoreApplication::translate("belka::app::GitToolView", "No agent in this space.");
        else if (agent && agent->blocked)
            hint = QCoreApplication::translate("belka::app::GitToolView", "This agent is at a permission dialog. Answer in its terminal first.");
        promptHint->setText(hint);
        promptHint->setVisible(!hint.isEmpty());
    }

    bool sideActive() const
    {
        return sideButton->isChecked();
    }

    void showDocument()
    {
        stack->setCurrentIndex(sideActive() ? kSideView : kUnifiedView);
    }

    void showMode()
    {
        if (documentShown) {
            const int chunk = shownChunk;
            showDocument();
            mountActiveView();
            if (chunk >= 0 && chunk < chunkCount())
                goToChunk(chunk);
        }
        updateControls();
    }

    int chunkCount() const
    {
        return sideActive() ? sideView->chunkCount() : unifiedView->chunkCount();
    }

    int currentChunk() const
    {
        return sideActive() ? sideView->currentChunk() : unifiedView->currentChunk();
    }

    void stepChunk(int step)
    {
        if (sideActive()) {
            if (step > 0)
                sideView->nextChunk();
            else
                sideView->previousChunk();
        } else {
            if (step > 0)
                unifiedView->nextChunk();
            else
                unifiedView->previousChunk();
        }
    }

    void nextChunkOrFile()
    {
        if (documentShown && currentChunk() < chunkCount() - 1)
            stepChunk(1);
        else
            stepFile(1);
    }

    void previousChunk()
    {
        if (documentShown && currentChunk() > 0)
            stepChunk(-1);
    }

    void updateControls()
    {
        const ReviewTarget* target = currentTarget();
        const QList<QTreeWidgetItem*> items = fileItems();
        const int count = loading ? 0 : items.size();
        const int row = loading ? -1 : indexIn(items, currentFile);

        if (!target || currentFile.isEmpty())
            tabLabel->setText(QCoreApplication::translate("belka::app::GitToolView", "Review"));
        else
            tabLabel->setText(QCoreApplication::translate("belka::app::GitToolView", "Review: %1").arg(fileNameOf(currentFile)));

        if (currentFile.isEmpty())
            pathLabel->clear();
        else if (shortBase.isEmpty())
            pathLabel->setText(currentFile);
        else
            pathLabel->setText(QCoreApplication::translate("belka::app::GitToolView", "%1 · base %2").arg(currentFile, shortBase));

        fileCountLabel->setText(QCoreApplication::translate("belka::app::GitToolView", "<span style=\"color:%1\">%2/%3</span> files")
                                    .arg(theme::accent().name())
                                    .arg(row < 0 ? 0 : row + 1)
                                    .arg(count));
        closeFileButton->setVisible(!currentFile.isEmpty());
        prevFileButton->setEnabled(row > 0);
        nextFileButton->setEnabled(row < count - 1);
        markButton->setEnabled(row >= 0);
        nextChunkButton->setEnabled(row >= 0);
        prevChunkButton->setEnabled(documentShown && currentChunk() > 0);

        if (!documentShown)
            chunkLabel->clear();
        else if (chunkCount() == 0)
            chunkLabel->setText(QCoreApplication::translate("belka::app::GitToolView", "No differences"));
        else
            chunkLabel->setText(QCoreApplication::translate("belka::app::GitToolView", "%n difference(s)", nullptr, chunkCount()));
    }
};

GitToolView::GitToolView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>(this))
{
    setObjectName(QStringLiteral("gitTool"));
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(gitToolStyleSheet());
    d->treeMode = panelSettings().value(QLatin1String(kFileViewKey), QStringLiteral("tree")).toString() != QLatin1String("flat");
    d->pollTimer = new QTimer(this);
    d->pollTimer->setInterval(kPollIntervalMs);
    connect(d->pollTimer, &QTimer::timeout, this, [this] { d->pollNow(); });

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(theme::islandGap, theme::islandGap, theme::islandGap, theme::islandGap);
    layout->setSpacing(0);

    auto* sidebar = new QWidget(this);
    sidebar->setObjectName(QStringLiteral("gitSidebar"));
    sidebar->setAttribute(Qt::WA_StyledBackground);
    auto* sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(0);

    auto* header = new QWidget(sidebar);
    auto* headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(12, 10, 12, 10);
    headerLayout->setSpacing(8);

    auto* titleRow = new QHBoxLayout;
    titleRow->setSpacing(8);
    auto* title = makeLabel(tr("Changes"));
    title->setObjectName(QStringLiteral("gitPanelTitle"));
    title->setFont(panelTitleFont());
    titleRow->addWidget(title);
    titleRow->addStretch(1);
    d->agentCountLabel = makeLabel(QString(), true);
    titleRow->addWidget(d->agentCountLabel);
    headerLayout->addLayout(titleRow);

    auto* viewRow = new QHBoxLayout;
    viewRow->setSpacing(4);
    d->treeButton = makeSvgButton(QStringLiteral("treeViewButton"), kTreeSvg, tr("Folder tree"),
                                  QSize(kViewButtonSize, kViewButtonSize), true);
    d->flatButton = makeSvgButton(QStringLiteral("flatViewButton"), kListSvg, tr("File list"),
                                  QSize(kViewButtonSize, kViewButtonSize), true);
    auto* viewGroup = new QButtonGroup(header);
    viewGroup->addButton(d->treeButton);
    viewGroup->addButton(d->flatButton);
    d->treeButton->setChecked(d->treeMode);
    d->flatButton->setChecked(!d->treeMode);
    d->expandButton = makeSvgButton(QStringLiteral("expandAllButton"), kExpandSvg, tr("Expand all"),
                                    QSize(kViewButtonSize, kViewButtonSize), false);
    d->collapseButton = makeSvgButton(QStringLiteral("collapseAllButton"), kCollapseSvg, tr("Collapse all"),
                                      QSize(kViewButtonSize, kViewButtonSize), false);
    d->expandButton->setEnabled(d->treeMode);
    d->collapseButton->setEnabled(d->treeMode);
    viewRow->addWidget(d->treeButton);
    viewRow->addWidget(d->flatButton);
    viewRow->addWidget(d->expandButton);
    viewRow->addWidget(d->collapseButton);
    viewRow->addStretch(1);
    headerLayout->addLayout(viewRow);

    d->agentMenu = new QMenu(header);
    d->agentMenu->setObjectName(QStringLiteral("agentMenu"));
    d->agentSelector = new QToolButton(header);
    d->agentSelector->setObjectName(QStringLiteral("agentSelector"));
    d->agentSelector->setPopupMode(QToolButton::InstantPopup);
    d->agentSelector->setMenu(d->agentMenu);
    d->agentSelector->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    d->agentSelector->setFixedHeight(theme::px(kViewButtonSize));
    auto* selectorLayout = new QHBoxLayout(d->agentSelector);
    selectorLayout->setContentsMargins(theme::px(8), 0, theme::px(8), 0);
    selectorLayout->setSpacing(6);
    d->agentName = new ElidedLabel(d->agentSelector);
    d->agentName->setAttribute(Qt::WA_TransparentForMouseEvents);
    selectorLayout->addWidget(d->agentName, 1);
    auto* chevron = makeLabel(QString());
    chevron->setAttribute(Qt::WA_TransparentForMouseEvents);
    chevron->setPixmap(icons::icon(icons::Icon::ChevronDown, kIconColor, 14).pixmap(14));
    selectorLayout->addWidget(chevron);
    headerLayout->addWidget(d->agentSelector);

    d->branchLabel = new ElidedLabel(header);
    d->worktreeLabel = makeLabel(QString(), true);
    d->worktreeLabel->setWordWrap(true);
    auto* branchRow = new QHBoxLayout;
    branchRow->setSpacing(6);
    auto* branchIcon = makeLabel(QString());
    branchIcon->setPixmap(icons::icon(icons::Icon::Branch, kBranchIconColor, 14).pixmap(14));
    branchRow->addWidget(branchIcon);
    branchRow->addWidget(d->branchLabel, 1);
    headerLayout->addLayout(branchRow);
    headerLayout->addWidget(d->worktreeLabel);
    sideLayout->addWidget(header);
    sideLayout->addWidget(makeSeparator(sidebar));

    d->tree = new QTreeWidget(sidebar);
    d->tree->setObjectName(QStringLiteral("gitTree"));
    d->tree->setColumnCount(1);
    d->tree->setHeaderHidden(true);
    d->tree->setRootIsDecorated(false);
    d->tree->setIndentation(16);
    d->tree->setExpandsOnDoubleClick(false);
    d->tree->setContextMenuPolicy(Qt::CustomContextMenu);
    d->tree->setSelectionMode(QAbstractItemView::SingleSelection);
    d->tree->setItemDelegate(new FileRowDelegate(d->tree));
    d->tree->header()->setStretchLastSection(true);
    d->tree->header()->setSectionResizeMode(kNameColumn, QHeaderView::Stretch);
    sideLayout->addWidget(d->tree, 1);
    sideLayout->addWidget(makeSeparator(sidebar));

    auto* footerArea = new QWidget(sidebar);
    auto* footerLayout = new QVBoxLayout(footerArea);
    footerLayout->setContentsMargins(12, 10, 12, 10);
    footerLayout->setSpacing(8);
    d->pendingLabel = makeLabel(tr("Pending comments: 0"));
    footerLayout->addWidget(d->pendingLabel);

    auto* footer = new QHBoxLayout;
    auto* sendButton = makeButton(tr("Send review (0)"), QStringLiteral("footerButton"));
    d->sendButton = sendButton;
    sendButton->setEnabled(false);
    auto* approveButton = makeButton(tr("Approve"), QStringLiteral("approveButton"));
    footer->addWidget(sendButton);
    footer->addWidget(approveButton);
    footerLayout->addLayout(footer);
    sideLayout->addWidget(footerArea);

    auto* diffArea = new QWidget(this);
    diffArea->setObjectName(QStringLiteral("gitDiffArea"));
    diffArea->setAttribute(Qt::WA_StyledBackground);
    auto* areaLayout = new QVBoxLayout(diffArea);
    areaLayout->setContentsMargins(0, 0, 0, 0);
    areaLayout->setSpacing(0);

    d->tabLabel = makeLabel(QString());
    d->tabLabel->setObjectName(QStringLiteral("gitTab"));
    d->tabLabel->setFixedHeight(theme::px(26));
    d->closeFileButton = makeIconButton(icons::Icon::WindowClose, QStringLiteral("closeFileButton"),
                                        tr("Close file (Ctrl+F4)"), QSize(22, 22), 14);
    d->closeFileButton->setVisible(false);
    auto* backButton = new QToolButton(diffArea);
    backButton->setObjectName(QStringLiteral("backToConsoleButton"));
    backButton->setText(tr("Terminal"));
    backButton->setIcon(stateIcon(icons::Icon::ArrowLeft, theme::px(14)));
    backButton->setIconSize(QSize(theme::px(14), theme::px(14)));
    backButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    backButton->setToolTip(tr("Back to the agent's terminal (Esc)"));
    auto* tabRow = new QHBoxLayout;
    tabRow->setContentsMargins(8, 8, 8, 6);
    tabRow->addWidget(backButton);
    tabRow->addSpacing(6);
    tabRow->addWidget(d->tabLabel);
    tabRow->addSpacing(4);
    tabRow->addWidget(d->closeFileButton);
    tabRow->addStretch(1);
    areaLayout->addLayout(tabRow);

    d->prevChunkButton = makeIconButton(icons::Icon::ArrowUp, QStringLiteral("prevChunkButton"), tr("Previous difference"));
    d->nextChunkButton = makeIconButton(icons::Icon::ArrowDown, QStringLiteral("nextChunkButton"), tr("Next difference"));
    d->prevFileButton = makeIconButton(icons::Icon::ArrowLeft, QStringLiteral("prevFileButton"), tr("Previous file"));
    d->nextFileButton = makeIconButton(icons::Icon::ArrowRight, QStringLiteral("nextFileButton"), tr("Next file"));
    d->fileCountLabel = makeLabel(QString());
    d->chunkLabel = makeLabel(QString(), true);
    d->sideButton = makeSvgButton(QStringLiteral("sideButton"), kSideBySideSvg, tr("Side by side"),
                                  QSize(kToolButtonWidth, kToolButtonHeight), true);
    auto* unifiedButton = makeSvgButton(QStringLiteral("unifiedButton"), kUnifiedSvg, tr("Unified"),
                                        QSize(kToolButtonWidth, kToolButtonHeight), true);
    d->markButton = makeIconButton(icons::Icon::Check, QStringLiteral("markReviewedButton"), tr("Mark as reviewed"));

    auto* modeGroup = new QButtonGroup(diffArea);
    modeGroup->addButton(d->sideButton);
    modeGroup->addButton(unifiedButton);
    d->sideButton->setChecked(true);

    auto* toolbar = new QWidget(diffArea);
    toolbar->setObjectName(QStringLiteral("gitToolbar"));
    toolbar->setAttribute(Qt::WA_StyledBackground);
    auto* bar = new QHBoxLayout(toolbar);
    bar->setContentsMargins(8, 4, 8, 4);
    bar->setSpacing(4);
    bar->addWidget(d->prevChunkButton);
    bar->addWidget(d->nextChunkButton);
    bar->addSpacing(8);
    bar->addWidget(makeVerticalSeparator(toolbar));
    bar->addSpacing(8);
    bar->addWidget(d->prevFileButton);
    bar->addWidget(d->fileCountLabel);
    bar->addWidget(d->nextFileButton);
    bar->addStretch(1);
    bar->addWidget(d->chunkLabel);
    bar->addSpacing(8);
    bar->addWidget(makeVerticalSeparator(toolbar));
    bar->addSpacing(8);
    bar->addWidget(d->sideButton);
    bar->addWidget(unifiedButton);
    bar->addSpacing(8);
    bar->addWidget(makeVerticalSeparator(toolbar));
    bar->addSpacing(8);
    bar->addWidget(d->markButton);
    areaLayout->addWidget(toolbar);

    d->pathLabel = makeLabel(QString(), true);
    d->pathLabel->setContentsMargins(8, 6, 8, 6);
    areaLayout->addWidget(d->pathLabel);

    d->stack = new QStackedWidget(diffArea);
    d->sideView = new diff::SideBySideDiffView(d->stack);
    d->unifiedView = new diff::UnifiedDiffView(d->stack);
    d->messageLabel = makeLabel(QString());
    d->messageLabel->setObjectName(QStringLiteral("gitMessage"));
    d->messageLabel->setAlignment(Qt::AlignCenter);
    d->messageLabel->setWordWrap(true);
    d->stack->addWidget(d->sideView);
    d->stack->addWidget(d->unifiedView);
    d->stack->addWidget(d->messageLabel);
    d->emptyPage = new QWidget(d->stack);
    d->emptyPage->setObjectName(QStringLiteral("gitEmpty"));
    auto* emptyLayout = new QVBoxLayout(d->emptyPage);
    emptyLayout->setAlignment(Qt::AlignCenter);
    emptyLayout->setSpacing(12);
    d->emptyTitle = makeLabel(QString());
    d->emptyTitle->setAlignment(Qt::AlignCenter);
    d->emptyTitle->setWordWrap(true);
    d->emptyCommand = makeLabel(tr("Ask the agent: set_worktree(\"<worktree path>\")"), true);
    d->emptyCommand->setFont(theme::monoFont());
    d->emptyCommand->setProperty("monoText", true);
    d->emptyCommand->setAlignment(Qt::AlignCenter);
    d->emptyCommand->setTextInteractionFlags(Qt::TextSelectableByMouse);
    d->emptyAddButton = makeButton(tr("Add worktree…"), QStringLiteral("addWorktree"));
    d->promptRow = new QWidget(d->emptyPage);
    auto* promptLayout = new QHBoxLayout(d->promptRow);
    promptLayout->setContentsMargins(0, 0, 0, 0);
    d->promptAgentBox = new QComboBox(d->promptRow);
    d->promptAgentBox->setObjectName(QStringLiteral("gitPromptAgent"));
    d->sendPromptButton = makeButton(tr("Send to agent"), QStringLiteral("sendPrompt"));
    d->copyPromptButton = makeButton(tr("Copy"), QStringLiteral("copyPrompt"));
    promptLayout->addWidget(d->promptAgentBox, 1);
    promptLayout->addWidget(d->sendPromptButton);
    promptLayout->addWidget(d->copyPromptButton);
    d->promptHint = makeLabel(QString(), true);
    d->promptHint->setAlignment(Qt::AlignCenter);
    d->promptHint->setWordWrap(true);
    emptyLayout->addWidget(d->emptyTitle);
    emptyLayout->addWidget(d->emptyCommand);
    emptyLayout->addWidget(d->promptRow);
    emptyLayout->addWidget(d->promptHint);
    emptyLayout->addWidget(d->emptyAddButton, 0, Qt::AlignHCenter);
    connect(d->emptyAddButton, &QPushButton::clicked, this, &GitToolView::addWorktreeRequested);
    connect(d->promptAgentBox, &QComboBox::currentIndexChanged, this, [this] { d->updatePromptControls(); });
    connect(d->sendPromptButton, &QPushButton::clicked, this, [this] {
        if (const PromptAgent* agent = d->selectedPromptAgent(); agent && !agent->blocked)
            emit setWorktreePromptRequested(agent->paneId);
    });
    connect(d->copyPromptButton, &QPushButton::clicked, this,
            [] { QGuiApplication::clipboard()->setText(agentinstructions::promptText()); });
    d->stack->addWidget(d->emptyPage);
    areaLayout->addWidget(d->stack, 1);

    auto* sideIsland = new Island(sidebar, this);
    sideIsland->setMinimumWidth(theme::px(kPanelMinWidth));
    sideIsland->setMaximumWidth(theme::px(kPanelMaxWidth));
    auto* diffIsland = new Island(diffArea, this);

    auto* splitter = new Splitter(Qt::Horizontal, this);
    splitter->setHandleWidth(theme::islandGap);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(sideIsland);
    splitter->addWidget(diffIsland);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    const int panelWidth = panelSettings().value(QLatin1String(kPanelWidthKey), theme::px(kPanelDefaultWidth)).toInt();
    splitter->setSizes({qBound(theme::px(kPanelMinWidth), panelWidth, theme::px(kPanelMaxWidth)), 1});
    layout->addWidget(splitter);
    applyChromeFont(this);
    connect(splitter, &QSplitter::splitterMoved, this, [sideIsland] {
        panelSettings().setValue(QLatin1String(kPanelWidthKey), sideIsland->width());
    });

    const auto requestBack = [this] {
        if (!d->currentPane.isEmpty())
            emit backToConsoleRequested(d->currentPane);
    };
    connect(backButton, &QToolButton::clicked, this, requestBack);
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, requestBack);
    connect(d->closeFileButton, &QPushButton::clicked, this, [this] { d->closeFile(); });
    auto* closeShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_F4), this);
    closeShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(closeShortcut, &QShortcut::activated, this, [this] { d->closeFile(); });

    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::fontSizeChanged, this,
            [this, title, sideIsland, backButton] {
                setFont(theme::uiFont());
                title->setFont(panelTitleFont());
                d->tree->setFont(theme::uiFont());
                d->sideView->setFont(theme::monoFont(10));
                d->unifiedView->setFont(theme::monoFont(10));
                d->tabLabel->setFixedHeight(theme::px(26));
                d->agentSelector->setFixedHeight(theme::px(kViewButtonSize));
                d->agentSelector->layout()->setContentsMargins(theme::px(8), 0, theme::px(8), 0);
                backButton->setIcon(stateIcon(icons::Icon::ArrowLeft, theme::px(14)));
                backButton->setIconSize(QSize(theme::px(14), theme::px(14)));
                sideIsland->setMinimumWidth(theme::px(kPanelMinWidth));
                sideIsland->setMaximumWidth(theme::px(kPanelMaxWidth));
                setStyleSheet(gitToolStyleSheet());
                applyChromeFont(this);
                resizeRows(d->tree->invisibleRootItem());
            });
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this, [this] {
        setStyleSheet(gitToolStyleSheet());
        d->updateControls();
    });

    auto requestComment = [this](int line) {
        const QStringList& lines = d->shownDocument.rightLines;
        emit commentRequested(d->currentFile, line, line >= 0 && line < lines.size() ? lines.at(line) : QString(), QCursor::pos());
    };
    connect(d->sideView, &diff::SideBySideDiffView::addCommentRequested, this, requestComment);
    connect(d->unifiedView, &diff::UnifiedDiffView::addCommentRequested, this, requestComment);
    connect(d->sideView, &diff::SideBySideDiffView::currentChunkChanged, this, [this](int index) {
        d->shownChunk = index;
        d->updateControls();
    });
    connect(d->unifiedView, &diff::UnifiedDiffView::currentChunkChanged, this, [this](int index) {
        d->shownChunk = index;
        d->updateControls();
    });
    connect(d->tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* current) {
        if (!current || isFolder(current))
            return;
        const QString path = current->data(kNameColumn, kPathRole).toString();
        if (!path.isEmpty())
            d->loadFile(path);
    });
    connect(d->tree, &QTreeWidget::itemClicked, this, [](QTreeWidgetItem* item, int) {
        if (isFolder(item) && !isRoot(item))
            item->setExpanded(!item->isExpanded());
    });
    connect(d->tree, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (const QTreeWidgetItem* item = d->tree->itemAt(pos); !item || !isFolder(item))
            return;
        QMenu menu(d->tree);
        applyMenuStyle(&menu);
        menu.addAction(tr("Expand all"), [this] { d->setFoldersExpanded(true); });
        menu.addAction(tr("Collapse all"), [this] { d->setFoldersExpanded(false); });
        menu.exec(d->tree->viewport()->mapToGlobal(pos));
    });
    connect(d->treeButton, &QPushButton::clicked, this, [this] { d->setTreeMode(true); });
    connect(d->flatButton, &QPushButton::clicked, this, [this] { d->setTreeMode(false); });
    connect(d->expandButton, &QPushButton::clicked, this, [this] { d->setFoldersExpanded(true); });
    connect(d->collapseButton, &QPushButton::clicked, this, [this] { d->setFoldersExpanded(false); });
    connect(d->tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (column != kNameColumn)
            return;
        if (isRoot(item)) {
            d->setAllMarked(item->checkState(kNameColumn) == Qt::Checked);
            return;
        }
        QSet<QString>& files = d->reviewed[d->currentPane];
        const QString path = item->data(kNameColumn, kPathRole).toString();
        if (item->checkState(kNameColumn) == Qt::Checked)
            files.insert(path);
        else
            files.remove(path);
        d->syncRootCheck();
    });
    connect(d->prevFileButton, &QPushButton::clicked, this, [this] { d->stepFile(-1); });
    connect(d->nextFileButton, &QPushButton::clicked, this, [this] { d->stepFile(1); });
    connect(d->prevChunkButton, &QPushButton::clicked, this, [this] { d->previousChunk(); });
    connect(d->nextChunkButton, &QPushButton::clicked, this, [this] { d->nextChunkOrFile(); });
    connect(d->sideButton, &QPushButton::clicked, this, [this] { d->showMode(); });
    connect(unifiedButton, &QPushButton::clicked, this, [this] { d->showMode(); });
    connect(d->markButton, &QPushButton::clicked, this, [this] { d->toggleReviewed(); });
    connect(sendButton, &QPushButton::clicked, this, [this] { emit sendReviewRequested(d->currentPane); });
    connect(approveButton, &QPushButton::clicked, this, [this] { emit approveRequested(d->currentPane); });

    d->showNoTargets();
    d->updateControls();
}

GitToolView::~GitToolView() = default;

void GitToolView::setTargets(const QList<ReviewTarget>& targets)
{
    const auto sameTargets = [](const QList<ReviewTarget>& a, const QList<ReviewTarget>& b) {
        if (a.size() != b.size())
            return false;
        for (qsizetype i = 0; i < a.size(); ++i) {
            if (a.at(i).paneId != b.at(i).paneId || a.at(i).name != b.at(i).name
                || a.at(i).worktree != b.at(i).worktree || a.at(i).baseRef != b.at(i).baseRef
                || a.at(i).branch != b.at(i).branch || a.at(i).changedFiles != b.at(i).changedFiles)
                return false;
        }
        return true;
    };
    if (sameTargets(d->targets, targets))
        return;

    const ReviewTarget* previous = d->currentTarget();
    const ReviewTarget before = previous ? *previous : ReviewTarget{};
    d->targets = targets;
    d->rebuildAgentMenu();
    if (const ReviewTarget* next = d->currentTarget()) {
        if (next->worktree != before.worktree || next->baseRef != before.baseRef)
            d->openTarget(d->currentPane, true);
    } else if (!targets.isEmpty()) {
        d->openTarget(targets.first().paneId, false);
    } else {
        d->showNoTargets();
    }
}

void GitToolView::setPromptAgents(const QList<PromptAgent>& agents)
{
    d->rebuildPromptAgents(agents);
}

void GitToolView::setUnsupported(bool unsupported)
{
    if (d->unsupported == unsupported)
        return;
    d->unsupported = unsupported;
    d->rebuildAgentMenu();
    if (d->targets.isEmpty())
        d->showNoTargets();
}

void GitToolView::showTarget(const QString& paneId)
{
    d->openTarget(paneId, false);
}

QString GitToolView::currentPaneId() const
{
    return d->currentPane;
}

QString GitToolView::currentFile() const
{
    return d->currentFile;
}

int GitToolView::fileCount() const
{
    return d->loading ? 0 : static_cast<int>(d->fileItems().size());
}

int GitToolView::reviewedCount() const
{
    return d->reviewed.value(d->currentPane).size();
}

void GitToolView::refresh()
{
    d->pollNow();
}

void GitToolView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    d->pollTimer->start();
    d->pollNow();
}

void GitToolView::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    d->pollTimer->stop();
}

void GitToolView::setPendingCommentCount(int count)
{
    d->pendingLabel->setText(tr("Pending comments: %1").arg(count));
    d->sendButton->setText(tr("Send review (%1)").arg(count));
    d->sendButton->setEnabled(count > 0);
}

}
