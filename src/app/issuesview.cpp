#include "issuesview.h"

#include "backend/agentbackend.h"
#include "island.h"
#include "markdown.h"
#include "prsstyle.h"
#include "protocol/protocol.h"
#include "theme/theme.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace belka::app {

namespace {

constexpr int kLeftWidth = 340;
constexpr int kRefreshMs = 5 * 60 * 1000;
constexpr int kAgeTickMs = 60 * 1000;
constexpr int kGhTimeoutMs = 60 * 1000;
constexpr int kNoteBodyLimit = 2000;

const QString kListFields = QStringLiteral("number,title,author,labels,createdAt,updatedAt,url,comments");
const QString kViewFields = QStringLiteral("number,title,body,author,labels,createdAt,url,comments");
const QString kUserAuthor = QStringLiteral("user");
const QString kIssueTag = QStringLiteral("issue");

struct GhReply {
    bool ok = false;
    bool missing = false;
    QByteArray output;
    QString message;
};

using GhDone = std::function<void(const GhReply&)>;

void runGh(const QStringList& args, const QString& cwd, GhDone done)
{
    auto* process = new QProcess;
    process->setProgram(QStringLiteral("gh"));
    process->setArguments(args);
    process->setWorkingDirectory(cwd);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GH_PROMPT_DISABLED"), QStringLiteral("1"));
    process->setProcessEnvironment(env);

    auto settled = std::make_shared<bool>(false);
    auto finish = [process, settled, done = std::move(done)](const GhReply& reply) {
        if (*settled)
            return;
        *settled = true;
        done(reply);
        process->deleteLater();
    };
    QObject::connect(process, &QProcess::errorOccurred, process, [finish](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        GhReply reply;
        reply.missing = true;
        finish(reply);
    });
    QObject::connect(process, &QProcess::finished, process,
                     [finish, process](int exitCode, QProcess::ExitStatus status) {
                         GhReply reply;
                         reply.ok = status == QProcess::NormalExit && exitCode == 0;
                         reply.output = process->readAllStandardOutput();
                         reply.message = QString::fromUtf8(process->readAllStandardError()).trimmed();
                         finish(reply);
                     });
    QTimer::singleShot(kGhTimeoutMs, process, [process] {
        if (process->state() != QProcess::NotRunning)
            process->kill();
    });
    process->start();
}

QString loginOf(const QJsonValue& value)
{
    return value.toObject().value(QStringLiteral("login")).toString();
}

QStringList labelNames(const QJsonValue& value)
{
    QStringList names;
    for (const QJsonValue& item : value.toArray())
        names << item.toObject().value(QStringLiteral("name")).toString();
    return names;
}

IssueEntry issueFrom(const QJsonObject& object)
{
    IssueEntry issue;
    issue.number = object.value(QStringLiteral("number")).toInt();
    issue.title = object.value(QStringLiteral("title")).toString();
    issue.author = loginOf(object.value(QStringLiteral("author")));
    issue.labels = labelNames(object.value(QStringLiteral("labels")));
    issue.createdAt = object.value(QStringLiteral("createdAt")).toString();
    issue.url = object.value(QStringLiteral("url")).toString();
    issue.body = object.value(QStringLiteral("body")).toString();

    const QJsonArray comments = object.value(QStringLiteral("comments")).toArray();
    issue.commentCount = comments.size();
    for (const QJsonValue& item : comments) {
        const QJsonObject comment = item.toObject();
        IssueComment entry;
        entry.author = loginOf(comment.value(QStringLiteral("author")));
        entry.body = comment.value(QStringLiteral("body")).toString();
        entry.createdAt = comment.value(QStringLiteral("createdAt")).toString();
        issue.comments.append(entry);
    }
    return issue;
}

QList<IssueEntry> parseIssues(const QByteArray& json)
{
    QList<IssueEntry> issues;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).array())
        issues.append(issueFrom(value.toObject()));
    return issues;
}

IssueEntry parseIssue(const QByteArray& json)
{
    return issueFrom(QJsonDocument::fromJson(json).object());
}

QString truncatedBody(const QString& body)
{
    if (body.size() <= kNoteBodyLimit)
        return body;
    return body.left(kNoteBodyLimit) + QStringLiteral("...");
}

void clearLayout(QLayout* layout)
{
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        else if (QLayout* child = item->layout())
            clearLayout(child);
        delete item;
    }
}

QLabel* markdownLabel(const QString& text, const QString& objectName)
{
    auto* label = new QLabel;
    label->setObjectName(objectName);
    const auto doc = markdown::toDocument(text, label->font(), -1);
    QTextBlockFormat noTopMargin;
    noTopMargin.setTopMargin(0);
    QTextCursor(doc->firstBlock()).mergeBlockFormat(noTopMargin);
    QTextBlockFormat noBottomMargin;
    noBottomMargin.setBottomMargin(0);
    QTextCursor(doc->lastBlock()).mergeBlockFormat(noBottomMargin);

    label->setTextFormat(Qt::RichText);
    label->setOpenExternalLinks(true);
    label->setTextInteractionFlags(Qt::TextBrowserInteraction);
    label->setWordWrap(true);
    label->setText(doc->toHtml());
    return label;
}

QLabel* plainLabel(const QString& text, const QString& objectName)
{
    auto* label = new QLabel;
    label->setObjectName(objectName);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    return label;
}

QLabel* tagLabel(const QString& text)
{
    auto* tag = plainLabel(text, QStringLiteral("issueTag"));
    return tag;
}

QFrame* sectionWith(const QString& title, QWidget* content)
{
    auto* section = new QFrame;
    section->setObjectName(QStringLiteral("prSection"));
    auto* layout = new QVBoxLayout(section);
    layout->setContentsMargins(theme::px(18), theme::px(12), theme::px(18), theme::px(12));
    layout->setSpacing(theme::px(6));
    auto* heading = new QLabel(title.toUpper());
    heading->setObjectName(QStringLiteral("prSectionTitle"));
    layout->addWidget(heading);
    layout->addWidget(content);
    return section;
}

class ClickFrame : public QFrame {
public:
    using QFrame::QFrame;

    std::function<void()> onClick;

protected:
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (onClick && event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
            onClick();
        QFrame::mouseReleaseEvent(event);
    }
};

}

struct IssuesView::Private {
    backend::AgentBackend* backend = nullptr;
    model::Snapshot snapshot;
    QString workspaceId;
    bool active = false;
    bool listing = false;
    bool listAgain = false;
    int generation = 0;
    QList<IssueEntry> issues;
    QString listError;
    QString syncedAt;
    int selectedNumber = 0;
    IssueEntry current;
    QByteArray currentJson;
    bool currentLoaded = false;
    QString detailError;
    QSet<QString> openNoteLinks;

    QLabel* count = nullptr;
    QLabel* updated = nullptr;
    QVBoxLayout* listLayout = nullptr;
    QVBoxLayout* detailLayout = nullptr;
    QScrollArea* detailScroll = nullptr;
    QPointer<QPushButton> noteButton;
    QTimer* refreshTimer = nullptr;
    QTimer* ageTimer = nullptr;
};

IssuesView::IssuesView(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    buildUi();
}

IssuesView::~IssuesView() = default;

void IssuesView::buildUi()
{
    setObjectName(QStringLiteral("issuesView"));
    setStyleSheet(prsStyleSheet());
    connect(theme::ThemeNotifier::instance(), &theme::ThemeNotifier::accentChanged, this,
            [this] { setStyleSheet(prsStyleSheet()); });

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* content = new QWidget;
    auto* row = new QHBoxLayout(content);
    row->setContentsMargins(theme::islandGap, theme::islandGap, theme::islandGap, theme::islandGap);
    row->setSpacing(theme::islandGap);

    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);

    auto* head = new QFrame;
    head->setObjectName(QStringLiteral("prsHead"));
    auto* headLayout = new QVBoxLayout(head);
    headLayout->setContentsMargins(14, 10, 14, 10);
    headLayout->setSpacing(2);
    auto* headRow = new QWidget;
    auto* rowLayout = new QHBoxLayout(headRow);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(8);
    auto* title = new QLabel(tr("Issues"));
    title->setObjectName(QStringLiteral("prsHeadTitle"));
    d->count = new QLabel;
    d->count->setObjectName(QStringLiteral("prsMuted"));
    d->updated = new QLabel;
    d->updated->setObjectName(QStringLiteral("prsUpdated"));
    d->updated->hide();
    auto* refresh = new QPushButton(QStringLiteral("⟳"));
    refresh->setObjectName(QStringLiteral("prButton"));
    refresh->setToolTip(tr("Refresh"));
    rowLayout->addWidget(title);
    rowLayout->addWidget(d->count, 1);
    rowLayout->addWidget(refresh);
    headLayout->addWidget(headRow);
    headLayout->addWidget(d->updated);
    leftLayout->addWidget(head);
    connect(refresh, &QPushButton::clicked, this, [this] { loadIssues(); });

    auto* listHost = new QWidget;
    listHost->setObjectName(QStringLiteral("prsListHost"));
    d->listLayout = new QVBoxLayout(listHost);
    d->listLayout->setContentsMargins(6, 6, 6, 6);
    d->listLayout->setSpacing(2);
    auto* listScroll = new QScrollArea;
    listScroll->setObjectName(QStringLiteral("prsScroll"));
    listScroll->setWidgetResizable(true);
    listScroll->setFrameShape(QFrame::NoFrame);
    listScroll->setWidget(listHost);
    leftLayout->addWidget(listScroll, 1);

    auto* leftIsland = new Island(left);
    leftIsland->setFixedWidth(theme::px(kLeftWidth));
    row->addWidget(leftIsland);

    auto* detailHost = new QWidget;
    detailHost->setObjectName(QStringLiteral("prDetail"));
    d->detailLayout = new QVBoxLayout(detailHost);
    d->detailLayout->setContentsMargins(0, 0, 0, 0);
    d->detailLayout->setSpacing(0);
    auto* detailScroll = new QScrollArea;
    d->detailScroll = detailScroll;
    detailScroll->setObjectName(QStringLiteral("prsScroll"));
    detailScroll->setWidgetResizable(true);
    detailScroll->setFrameShape(QFrame::NoFrame);
    detailScroll->setWidget(detailHost);
    auto* right = new QWidget;
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->addWidget(detailScroll);
    row->addWidget(new Island(right), 1);

    root->addWidget(content, 1);

    d->refreshTimer = new QTimer(this);
    d->refreshTimer->setInterval(kRefreshMs);
    connect(d->refreshTimer, &QTimer::timeout, this, [this] { loadIssues(); });

    d->ageTimer = new QTimer(this);
    d->ageTimer->setInterval(kAgeTickMs);
    connect(d->ageTimer, &QTimer::timeout, this, [this] { updateAges(); });

    rebuildList();
    updateHeader();
    rebuildDetail();
}

void IssuesView::setBackend(backend::AgentBackend* agentBackend)
{
    d->backend = agentBackend;
    rebuildDetail();
}

void IssuesView::setSnapshot(const model::Snapshot& snapshot)
{
    const QString before = workspaceCwd();
    d->snapshot = snapshot;
    if (workspaceCwd() == before)
        return;
    resetContents();
    loadIssues();
}

void IssuesView::selectSpace(const QString& workspaceId)
{
    if (workspaceId == d->workspaceId)
        return;
    d->workspaceId = workspaceId;
    resetContents();
    if (d->active)
        loadIssues();
}

void IssuesView::resetContents()
{
    ++d->generation;
    d->listing = false;
    d->listAgain = false;
    d->issues.clear();
    d->listError.clear();
    d->syncedAt.clear();
    d->selectedNumber = 0;
    d->current = {};
    d->currentLoaded = false;
    d->detailError.clear();
    d->openNoteLinks.clear();
    rebuildList();
    updateHeader();
    rebuildDetail();
}

void IssuesView::setActive(bool active)
{
    d->active = active;
    if (!active) {
        d->refreshTimer->stop();
        d->ageTimer->stop();
        return;
    }
    d->refreshTimer->start();
    d->ageTimer->start();
    updateAges();
    loadIssues();
}

void IssuesView::loadIssues()
{
    if (!d->active || d->workspaceId.isEmpty())
        return;
    if (d->listing) {
        d->listAgain = true;
        return;
    }
    const QString cwd = workspaceCwd();
    if (cwd.isEmpty() || !QDir(cwd).exists()) {
        showListError(tr("This space has no folder to read the issues from."));
        return;
    }

    d->listing = true;
    d->listAgain = false;
    const int generation = d->generation;
    QPointer<IssuesView> self(this);
    runGh({QStringLiteral("issue"), QStringLiteral("list"), QStringLiteral("--state"), QStringLiteral("open"),
           QStringLiteral("--limit"), QStringLiteral("100"), QStringLiteral("--json"), kListFields},
          cwd, [self, cwd, generation](const GhReply& reply) {
              if (!self || self->d->generation != generation)
                  return;
              if (!reply.ok) {
                  self->reportListFailure(cwd, reply.missing, reply.message);
                  return;
              }
              self->applyIssues(parseIssues(reply.output));
              self->finishListing();
          });
}

void IssuesView::finishListing()
{
    d->listing = false;
    if (d->listAgain)
        loadIssues();
}

void IssuesView::reportListFailure(const QString& cwd, bool missing, const QString& message)
{
    if (missing) {
        showListError(tr("The GitHub CLI (gh) was not found. Install it to see the issues."));
        finishListing();
        return;
    }
    const int generation = d->generation;
    QPointer<IssuesView> self(this);
    runGh({QStringLiteral("auth"), QStringLiteral("status")}, cwd,
          [self, generation, message](const GhReply& auth) {
              if (!self || self->d->generation != generation)
                  return;
              if (!auth.ok)
                  self->showListError(tr("gh is not logged in. Run: gh auth login"));
              else
                  self->showListError(message.isEmpty() ? tr("Could not read the issues of this folder.")
                                                        : tr("Could not read the issues: %1").arg(message));
              self->finishListing();
          });
}

void IssuesView::showListError(const QString& text)
{
    d->listError = text;
    rebuildList();
    updateHeader();
}

void IssuesView::applyIssues(const QList<IssueEntry>& issues)
{
    d->listError.clear();
    d->issues = issues;
    d->syncedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    const bool kept = std::any_of(issues.cbegin(), issues.cend(),
                                  [this](const IssueEntry& issue) { return issue.number == d->selectedNumber; });
    if (!kept)
        d->selectedNumber = issues.isEmpty() ? 0 : issues.constFirst().number;
    rebuildList();
    updateHeader();
    if (d->selectedNumber)
        loadDetail(d->selectedNumber);
    else
        rebuildDetail();
}

void IssuesView::selectIssue(int number)
{
    if (number == d->selectedNumber && d->currentLoaded)
        return;
    d->selectedNumber = number;
    rebuildList();
    loadDetail(number);
}

void IssuesView::loadDetail(int number)
{
    const bool background = d->currentLoaded && d->current.number == number;
    if (!background) {
        d->current = {};
        d->currentLoaded = false;
        d->detailError.clear();
        rebuildDetail();
    }

    const int generation = d->generation;
    QPointer<IssuesView> self(this);
    runGh({QStringLiteral("issue"), QStringLiteral("view"), QString::number(number), QStringLiteral("--json"), kViewFields},
          workspaceCwd(), [self, generation, number, background](const GhReply& reply) {
              if (!self || self->d->generation != generation || self->d->selectedNumber != number)
                  return;
              if (background && !reply.ok)
                  return;
              if (background && reply.output == self->d->currentJson) {
                  self->refreshNoteState();
                  return;
              }
              const int scroll = background ? self->d->detailScroll->verticalScrollBar()->value() : 0;
              if (reply.ok) {
                  self->d->current = parseIssue(reply.output);
                  self->d->currentJson = reply.output;
                  self->d->currentLoaded = true;
              }
              else if (reply.missing) {
                  self->d->detailError = tr("The GitHub CLI (gh) was not found.");
              }
              else {
                  self->d->detailError = reply.message.isEmpty() ? tr("Could not read this issue.") : reply.message;
              }
              self->rebuildDetail();
              QTimer::singleShot(0, self->d->detailScroll, [area = self->d->detailScroll, scroll] {
                  area->verticalScrollBar()->setValue(scroll);
              });
              if (reply.ok)
                  self->refreshNoteState();
          });
}

void IssuesView::rebuildList()
{
    clearLayout(d->listLayout);
    if (!d->listError.isEmpty()) {
        auto* error = plainLabel(d->listError, QStringLiteral("prsNotice"));
        error->setWordWrap(true);
        d->listLayout->addWidget(error);
    }
    if (!d->issues.isEmpty()) {
        for (const IssueEntry& issue : std::as_const(d->issues))
            d->listLayout->addWidget(makeRow(issue, issue.number == d->selectedNumber));
    }
    else if (d->listError.isEmpty() && d->workspaceId.isEmpty()) {
        auto* empty = new QLabel(tr("Select a space to see its issues."));
        empty->setObjectName(QStringLiteral("prEmpty"));
        empty->setWordWrap(true);
        d->listLayout->addWidget(empty);
    }
    else if (d->listError.isEmpty()) {
        auto* empty = new QLabel(d->syncedAt.isEmpty() ? tr("Loading issues...")
                                                       : tr("No open issues in this repository."));
        empty->setObjectName(QStringLiteral("prEmpty"));
        empty->setWordWrap(true);
        d->listLayout->addWidget(empty);
    }
    d->listLayout->addStretch(1);
}

void IssuesView::rebuildDetail()
{
    clearLayout(d->detailLayout);
    d->noteButton.clear();
    const auto selected = std::find_if(d->issues.cbegin(), d->issues.cend(),
                                       [this](const IssueEntry& issue) { return issue.number == d->selectedNumber; });
    if (d->selectedNumber == 0 || selected == d->issues.cend()) {
        auto* empty = new QLabel(tr("Select an issue to see its description and comments."));
        empty->setObjectName(QStringLiteral("prEmpty"));
        empty->setWordWrap(true);
        d->detailLayout->addWidget(empty);
        d->detailLayout->addStretch(1);
        return;
    }
    if (!d->detailError.isEmpty()) {
        auto* error = plainLabel(d->detailError, QStringLiteral("prsNotice"));
        error->setWordWrap(true);
        d->detailLayout->addWidget(error);
        d->detailLayout->addStretch(1);
        return;
    }
    if (!d->currentLoaded) {
        auto* loading = new QLabel(tr("Loading issue #%1...").arg(d->selectedNumber));
        loading->setObjectName(QStringLiteral("prEmpty"));
        d->detailLayout->addWidget(loading);
        d->detailLayout->addStretch(1);
        return;
    }

    d->detailLayout->addWidget(makeDetailHead(d->current));
    if (d->current.body.trimmed().isEmpty()) {
        auto* none = new QLabel(tr("No description provided."));
        none->setObjectName(QStringLiteral("prEmpty"));
        d->detailLayout->addWidget(sectionWith(tr("Description"), none));
    }
    else {
        d->detailLayout->addWidget(sectionWith(tr("Description"), markdownLabel(d->current.body, QStringLiteral("prCommentBody"))));
    }
    if (!d->current.comments.isEmpty()) {
        auto* box = new QWidget;
        auto* boxLayout = new QVBoxLayout(box);
        boxLayout->setContentsMargins(0, 0, 0, 0);
        boxLayout->setSpacing(theme::px(8));
        for (const IssueComment& comment : std::as_const(d->current.comments)) {
            auto* card = new QFrame;
            card->setObjectName(QStringLiteral("prComment"));
            auto* cardLayout = new QVBoxLayout(card);
            cardLayout->setContentsMargins(theme::px(10), theme::px(8), theme::px(10), theme::px(8));
            cardLayout->setSpacing(theme::px(4));
            cardLayout->addWidget(plainLabel(comment.author + QStringLiteral(" · ") + agoText(comment.createdAt),
                                             QStringLiteral("prFile")));
            cardLayout->addWidget(markdownLabel(comment.body, QStringLiteral("prCommentBody")));
            boxLayout->addWidget(card);
        }
        d->detailLayout->addWidget(sectionWith(tr("Comments (%1)").arg(d->current.comments.size()), box));
    }
    d->detailLayout->addStretch(1);
    updateNoteButton();
}

void IssuesView::updateHeader()
{
    d->count->setText(d->listError.isEmpty() || !d->issues.isEmpty() ? tr("%1 open").arg(d->issues.size()) : QString());
    const QString ago = agoText(d->syncedAt);
    d->updated->setText(ago.isEmpty() ? QString() : tr("updated %1").arg(ago));
    d->updated->setVisible(!ago.isEmpty());
}

void IssuesView::updateAges()
{
    for (QLabel* label : findChildren<QLabel*>(QStringLiteral("prAgo")))
        label->setText(agoText(label->property("time").toString()));
    updateHeader();
}

void IssuesView::refreshNoteState()
{
    if (!d->backend || !d->backend->supportsNotes() || d->workspaceId.isEmpty())
        return;
    const QString space = d->workspaceId;
    QPointer<IssuesView> self(this);
    d->backend->listNotes(space, [self, space](bool ok, const QList<protocol::Note>& notes, const QString&) {
        if (!self || self->d->workspaceId != space || !ok)
            return;
        self->d->openNoteLinks.clear();
        for (const protocol::Note& note : notes) {
            if (note.doneAt.isEmpty())
                self->d->openNoteLinks.unite(QSet<QString>(note.links.cbegin(), note.links.cend()));
        }
        self->updateNoteButton();
    });
}

void IssuesView::updateNoteButton()
{
    if (!d->noteButton)
        return;
    const bool supported = d->backend && d->backend->supportsNotes();
    const bool linked = d->openNoteLinks.contains(d->current.url);
    d->noteButton->setVisible(supported);
    d->noteButton->setText(linked ? tr("Post-it already created") : tr("Create post-it"));
    d->noteButton->setEnabled(d->currentLoaded && !linked);
}

void IssuesView::createNote()
{
    if (!d->backend || !d->backend->supportsNotes() || !d->currentLoaded || d->workspaceId.isEmpty())
        return;
    const QString url = d->current.url;
    protocol::Note note;
    note.boardId = d->workspaceId;
    note.title = QStringLiteral("#%1 %2").arg(d->current.number).arg(d->current.title);
    note.body = truncatedBody(d->current.body);
    note.links = {url};
    note.tags = {kIssueTag};
    note.author = kUserAuthor;
    if (d->noteButton)
        d->noteButton->setEnabled(false);

    QPointer<IssuesView> self(this);
    d->backend->createNote(note, [self, url](bool ok, const protocol::Note&, const QString& error) {
        if (!self)
            return;
        if (!ok) {
            emit self->statusMessage(error);
            self->updateNoteButton();
            return;
        }
        self->d->openNoteLinks.insert(url);
        emit self->statusMessage(tr("Post-it created"));
        self->updateNoteButton();
    });
}

QString IssuesView::workspaceCwd() const
{
    for (const model::Workspace& workspace : d->snapshot.workspaces) {
        if (workspace.id == d->workspaceId)
            return workspace.cwd;
    }
    return {};
}

QString IssuesView::agoText(const QString& isoTime) const
{
    const QDateTime when = QDateTime::fromString(isoTime, Qt::ISODate);
    if (!when.isValid())
        return {};
    const qint64 seconds = std::max<qint64>(0, when.secsTo(QDateTime::currentDateTime()));
    if (seconds < 60)
        return tr("%1 s ago").arg(seconds);
    if (seconds < 3600)
        return tr("%1 min ago").arg(seconds / 60);
    if (seconds < 86400)
        return tr("%1 h ago").arg(seconds / 3600);
    return tr("%1 d ago").arg(seconds / 86400);
}

QLabel* IssuesView::makeAgo(const QString& isoTime)
{
    auto* label = new QLabel(agoText(isoTime));
    label->setObjectName(QStringLiteral("prAgo"));
    label->setProperty("time", isoTime);
    return label;
}

QWidget* IssuesView::makeRow(const IssueEntry& issue, bool selected)
{
    auto* row = new ClickFrame;
    row->setObjectName(QStringLiteral("prRow"));
    row->setProperty("selected", selected ? "true" : "false");
    row->setCursor(Qt::PointingHandCursor);

    auto* layout = new QVBoxLayout(row);
    layout->setContentsMargins(theme::px(10), theme::px(9), theme::px(10), theme::px(9));
    layout->setSpacing(theme::px(3));

    auto* top = new QHBoxLayout;
    auto* titleLabel = plainLabel(issue.title, QStringLiteral("prTitle"));
    titleLabel->setWordWrap(true);
    top->addWidget(titleLabel, 1);
    top->addWidget(makeAgo(issue.createdAt), 0, Qt::AlignTop);
    layout->addLayout(top);

    layout->addWidget(plainLabel(QStringLiteral("#%1 · %2").arg(issue.number).arg(issue.author), QStringLiteral("prMeta")));

    auto* tags = new QHBoxLayout;
    tags->setContentsMargins(0, theme::px(3), 0, 0);
    tags->setSpacing(theme::px(4));
    for (const QString& name : issue.labels)
        tags->addWidget(tagLabel(name));
    tags->addStretch(1);
    auto* comments = new QLabel(tr("%n comment(s)", nullptr, issue.commentCount));
    comments->setObjectName(QStringLiteral("prMeta"));
    tags->addWidget(comments);
    layout->addLayout(tags);

    for (QWidget* child : row->findChildren<QWidget*>())
        child->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->onClick = [this, number = issue.number] { selectIssue(number); };
    return row;
}

QWidget* IssuesView::makeDetailHead(const IssueEntry& issue)
{
    auto* head = new QFrame;
    head->setObjectName(QStringLiteral("prDetailHead"));
    auto* layout = new QVBoxLayout(head);
    layout->setContentsMargins(theme::px(18), theme::px(14), theme::px(18), theme::px(12));
    layout->setSpacing(theme::px(6));

    auto* title = plainLabel(issue.title, QStringLiteral("prDetailTitle"));
    title->setWordWrap(true);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(title);

    layout->addWidget(plainLabel(QStringLiteral("#%1 · %2 · %3").arg(issue.number).arg(issue.author, agoText(issue.createdAt)),
                                 QStringLiteral("prMeta")));

    if (!issue.labels.isEmpty()) {
        auto* tags = new QHBoxLayout;
        tags->setSpacing(theme::px(4));
        for (const QString& name : issue.labels)
            tags->addWidget(tagLabel(name));
        tags->addStretch(1);
        layout->addLayout(tags);
    }

    auto* actions = new QHBoxLayout;
    auto* open = new QPushButton(tr("Open on GitHub"));
    open->setObjectName(QStringLiteral("prLink"));
    open->setCursor(Qt::PointingHandCursor);
    const QString url = issue.url;
    connect(open, &QPushButton::clicked, this, [url] { markdown::openLink(QUrl(url)); });
    auto* note = new QPushButton(tr("Create post-it"));
    note->setObjectName(QStringLiteral("prPrimary"));
    note->setCursor(Qt::PointingHandCursor);
    connect(note, &QPushButton::clicked, this, [this] { createNote(); });
    d->noteButton = note;
    actions->addWidget(open);
    actions->addStretch(1);
    actions->addWidget(note);
    layout->addLayout(actions);
    return head;
}

}
