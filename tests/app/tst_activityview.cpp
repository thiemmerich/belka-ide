#include "app/activityview.h"
#include "app/agentinstructions.h"
#include "app/toolrail.h"
#include "backend/agentbackend.h"
#include "model/modeltypes.h"
#include "theme/theme.h"

#include <QCoreApplication>
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QDateTime>
#include <QFrame>
#include <QHash>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QScrollArea>
#include <QScrollBar>
#include <QFont>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextFragment>
#include <QToolButton>

using belka::app::ActivityView;
using belka::protocol::Activity;
namespace model = belka::model;

namespace {

QString minutesAgo(int minutes)
{
    return QDateTime::currentDateTime().addSecs(-minutes * 60).toString(Qt::ISODate);
}

Activity makeActivity(const QString& id, const QString& terminalId, const QString& text, int minutes,
                      bool current = false, const QString& author = QStringLiteral("agent"))
{
    Activity activity;
    activity.id = id;
    activity.terminalId = terminalId;
    activity.spaceId = QStringLiteral("ws1");
    activity.text = text;
    activity.author = author;
    activity.current = current;
    activity.createdAt = minutesAgo(minutes);
    activity.updatedAt = activity.createdAt;
    return activity;
}

model::Agent makeAgent(const QString& paneId, const QString& title, model::AgentStatus status)
{
    model::Agent agent;
    agent.paneId = paneId;
    agent.workspaceId = QStringLiteral("ws1");
    agent.title = title;
    agent.agent = QStringLiteral("claude");
    agent.status = status;
    agent.cwd = QStringLiteral("/tmp/space");
    return agent;
}

model::Snapshot makeSnapshot()
{
    model::Snapshot snapshot;
    model::Workspace workspace;
    workspace.id = QStringLiteral("ws1");
    workspace.label = QStringLiteral("meu-projeto");
    snapshot.workspaces.append(workspace);
    snapshot.agents.append(makeAgent(QStringLiteral("p1"), QStringLiteral("worker1"), model::AgentStatus::Working));
    snapshot.agents.append(makeAgent(QStringLiteral("p2"), QStringLiteral("worker2"), model::AgentStatus::Blocked));
    snapshot.agents.append(makeAgent(QStringLiteral("p3"), QStringLiteral("worker3"), model::AgentStatus::Done));
    return snapshot;
}

class FakeActivityBackend : public belka::backend::AgentBackend {
public:
    explicit FakeActivityBackend(QObject* parent = nullptr) : AgentBackend(parent) {}

    QString name() const override { return QStringLiteral("fake"); }
    void start() override {}
    bool isConnected() const override { return true; }
    const belka::model::Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }
    void createSpace(const QString&, const QString&, belka::backend::Done) override {}
    void renameSpace(const QString&, const QString&, belka::backend::Done) override {}
    void createTerminal(const QString&, const QString&, const QString&, const QString&,
                        belka::backend::Done) override {}
    void renameTerminal(const QString&, const QString&, belka::backend::Done) override {}
    void prompt(const QString&, const QString&, belka::backend::Done) override {}

    bool supportsActivities() const override { return m_supportsActivities; }

    void listActivities(const QString& spaceId, belka::backend::ActivitiesDone done) override
    {
        QList<Activity> result;
        for (const Activity& activity : activities) {
            if (activity.spaceId == spaceId)
                result.append(activity);
        }
        done(true, result, {});
    }

    void createActivity(const QString& terminalId, const QString& text, belka::backend::ActivityDone done) override
    {
        Activity created = makeActivity(QStringLiteral("new%1").arg(++m_sequence), terminalId, text, 0, false,
                                        QStringLiteral("user"));
        activities.append(created);
        createdTexts.append(text);
        done(true, created, {});
    }

    void doneActivity(const QString& activityId, belka::backend::Done done) override
    {
        for (int i = 0; i < activities.size(); ++i) {
            if (activities.at(i).id != activityId)
                continue;
            const QString token = QStringLiteral("undo-%1").arg(activityId);
            removed.insert(token, activities.takeAt(i));
            doneIds.append(activityId);
            done(true, token, {});
            return;
        }
        done(false, {}, QStringLiteral("inexistente"));
    }

    void undoActivity(const QString& undoToken, belka::backend::ActivityDone done) override
    {
        const auto found = removed.find(undoToken);
        if (found == removed.end()) {
            done(false, {}, QStringLiteral("token inválido"));
            return;
        }
        const Activity restored = found.value();
        removed.erase(found);
        activities.append(restored);
        done(true, restored, {});
    }

    void deleteActivity(const QString& activityId, belka::backend::Done done) override
    {
        for (int i = 0; i < activities.size(); ++i) {
            if (activities.at(i).id == activityId) {
                activities.removeAt(i);
                deletedIds.append(activityId);
                done(true, activityId, {});
                return;
            }
        }
        done(false, {}, QStringLiteral("inexistente"));
    }

    bool m_supportsActivities = true;
    model::Snapshot m_snapshot;
    QList<Activity> activities;
    QStringList createdTexts;
    QStringList doneIds;
    QStringList deletedIds;
    QHash<QString, Activity> removed;

private:
    int m_sequence = 0;
};

class TstActivityView : public QObject {
    Q_OBJECT

private slots:
    void rendersCardsInAgeOrder();
    void itemsOldestFirst();
    void activityTextRendersMarkdown();
    void plainActivityKeepsPlainLook();
    void addCreatesActivity();
    void deleteCallsBackend();
    void hoverKeepsRowSize();
    void doneShowsUndoAndRestores();
    void otherAgentUpdatesList();
    void countTracksActivities();
    void agentDoneShowsToast();
    void unsupportedShowsMessage();
    void agentCountsFollowActivities();
    void focusAgentScrollsAndHighlights();
    void emptyAgentOffersPrompt();
    void blockedAgentKeepsPromptDisabled();
    void sendPromptEmitsPane();
    void copyPutsPromptOnClipboard();
    void promptHidesAfterFirstActivity();
    void promptNamesNoAgentTool();
    void screenshotWhenRequested();

private:
    static void flush();
    static QList<QFrame*> cardsInOrder(ActivityView& view);
    static QFrame* cardFor(ActivityView& view, const QString& name);
    static QStringList itemTexts(QFrame* card);
    static void setUpSpace(FakeActivityBackend& backend, ActivityView& view);
    static void seed(FakeActivityBackend& backend);
};

void TstActivityView::flush()
{
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

QList<QFrame*> TstActivityView::cardsInOrder(ActivityView& view)
{
    QList<QFrame*> cards;
    auto* host = view.findChild<QWidget*>(QStringLiteral("activityCards"));
    if (!host || !host->layout())
        return cards;
    for (int i = 0; i < host->layout()->count(); ++i) {
        if (auto* frame = qobject_cast<QFrame*>(host->layout()->itemAt(i)->widget()))
            cards.append(frame);
    }
    return cards;
}

QFrame* TstActivityView::cardFor(ActivityView& view, const QString& name)
{
    for (QFrame* card : cardsInOrder(view)) {
        auto* label = card->findChild<QLabel*>(QStringLiteral("activityName"));
        if (label && label->text() == name)
            return card;
    }
    return nullptr;
}

QStringList TstActivityView::itemTexts(QFrame* card)
{
    QStringList texts;
    if (!card)
        return texts;
    for (QWidget* row : card->findChildren<QWidget*>(QStringLiteral("activityItem"))) {
        if (auto* label = row->findChild<QLabel*>(QStringLiteral("activityItemText")))
            texts.append(QTextDocumentFragment::fromHtml(label->text()).toPlainText());
    }
    return texts;
}

void TstActivityView::seed(FakeActivityBackend& backend)
{
    backend.m_snapshot = makeSnapshot();
    backend.activities = {
        makeActivity(QStringLiteral("a1"), QStringLiteral("p1"), QStringLiteral("Validar login"), 10, true),
        makeActivity(QStringLiteral("a2"), QStringLiteral("p1"), QStringLiteral("Testes do fluxo"), 5),
        makeActivity(QStringLiteral("a0"), QStringLiteral("p3"), QStringLiteral("Atualizar README"), 30),
    };
}

void TstActivityView::setUpSpace(FakeActivityBackend& backend, ActivityView& view)
{
    view.setBackend(&backend);
    view.setSnapshot(backend.m_snapshot);
    view.selectSpace(QStringLiteral("ws1"));
    flush();
}

void TstActivityView::rendersCardsInAgeOrder()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);

    QStringList names;
    for (QFrame* card : cardsInOrder(view))
        names.append(card->findChild<QLabel*>(QStringLiteral("activityName"))->text());
    QCOMPARE(names, (QStringList{QStringLiteral("worker3"), QStringLiteral("worker1"), QStringLiteral("worker2")}));

    QFrame* idle = cardFor(view, QStringLiteral("worker2"));
    QVERIFY(idle);
    auto* empty = idle->findChild<QLabel*>(QStringLiteral("activityEmpty"));
    QVERIFY(empty);
    QCOMPARE(empty->text(), QStringLiteral("No activity in progress."));
}

void TstActivityView::itemsOldestFirst()
{
    FakeActivityBackend backend;
    seed(backend);
    backend.activities.swapItemsAt(0, 1);
    ActivityView view;
    setUpSpace(backend, view);

    QCOMPARE(itemTexts(cardFor(view, QStringLiteral("worker1"))),
             (QStringList{QStringLiteral("Validar login"), QStringLiteral("Testes do fluxo")}));
}

void TstActivityView::activityTextRendersMarkdown()
{
    FakeActivityBackend backend;
    backend.m_snapshot = makeSnapshot();
    backend.activities = {
        makeActivity(QStringLiteral("a1"), QStringLiteral("p1"),
                     QStringLiteral("**negrito** e [site](https://example.com)"), 10),
    };
    ActivityView view;
    setUpSpace(backend, view);

    auto* label = cardFor(view, QStringLiteral("worker1"))->findChild<QLabel*>(QStringLiteral("activityItemText"));
    QVERIFY(label);
    QCOMPARE(label->textFormat(), Qt::RichText);
    QVERIFY(label->textInteractionFlags().testFlag(Qt::TextBrowserInteraction));
    QVERIFY(label->text().contains(QStringLiteral("<a href=\"https://example.com\"")));

    QTextDocument rendered;
    rendered.setHtml(label->text());
    bool boldWord = false;
    for (QTextBlock block = rendered.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (fragment.text() == QStringLiteral("negrito"))
                boldWord = fragment.charFormat().fontWeight() > QFont::Normal;
        }
    }
    QVERIFY(boldWord);
}

void TstActivityView::plainActivityKeepsPlainLook()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);

    auto* label = cardFor(view, QStringLiteral("worker1"))->findChild<QLabel*>(QStringLiteral("activityItemText"));
    QVERIFY(label);
    QCOMPARE(label->textInteractionFlags(), Qt::NoTextInteraction);
    QVERIFY(!label->text().contains(QStringLiteral("color:")));

    QLabel plain(QStringLiteral("Validar login"));
    plain.setFont(label->font());
    plain.setWordWrap(true);
    QCOMPARE(label->sizeHint().height(), plain.sizeHint().height());
}

void TstActivityView::addCreatesActivity()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);

    auto* field = cardFor(view, QStringLiteral("worker1"))->findChild<QLineEdit*>(QStringLiteral("activityAdd"));
    QVERIFY(field);
    field->setText(QStringLiteral("  Nova tarefa  "));
    emit field->returnPressed();
    flush();

    QCOMPARE(backend.createdTexts, QStringList{QStringLiteral("Nova tarefa")});
    QCOMPARE(static_cast<int>(itemTexts(cardFor(view, QStringLiteral("worker1"))).size()), 3);
}

void TstActivityView::deleteCallsBackend()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);

    QWidget* row = cardFor(view, QStringLiteral("worker1"))->findChild<QWidget*>(QStringLiteral("activityItem"));
    QVERIFY(row);
    row->findChild<QToolButton*>(QStringLiteral("activityDelete"))->click();
    flush();

    QCOMPARE(backend.deletedIds, QStringList{QStringLiteral("a1")});
    QCOMPARE(itemTexts(cardFor(view, QStringLiteral("worker1"))),
             QStringList{QStringLiteral("Testes do fluxo")});
}

void TstActivityView::hoverKeepsRowSize()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);
    view.resize(900, 600);
    view.show();
    flush();

    QWidget* row = cardFor(view, QStringLiteral("worker1"))->findChild<QWidget*>(QStringLiteral("activityItem"));
    QVERIFY(row);
    const QSize before = row->size();
    QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(row->mapToGlobal(QPoint(5, 5))));
    QApplication::sendEvent(row, &enter);
    flush();
    QVERIFY(row->findChild<QToolButton*>(QStringLiteral("activityDelete"))->isVisible());
    QCOMPARE(row->size(), before);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(row, &leave);
    flush();
    QCOMPARE(row->size(), before);
}

void TstActivityView::doneShowsUndoAndRestores()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);

    QWidget* row = cardFor(view, QStringLiteral("worker1"))->findChild<QWidget*>(QStringLiteral("activityItem"));
    QVERIFY(row);
    row->findChild<QToolButton*>(QStringLiteral("activityCircle"))->click();
    flush();

    QCOMPARE(backend.doneIds, QStringList{QStringLiteral("a1")});
    QCOMPARE(itemTexts(cardFor(view, QStringLiteral("worker1"))),
             QStringList{QStringLiteral("Testes do fluxo")});
    auto* undo = view.findChild<QPushButton*>(QStringLiteral("activityUndo"));
    QVERIFY(undo);
    QVERIFY(!undo->isHidden());
    QCOMPARE(view.findChild<QLabel*>(QStringLiteral("activityToastText"))->text(),
             QStringLiteral("Activity completed: Validar login"));

    undo->click();
    flush();

    QVERIFY(undo->isHidden());
    QCOMPARE(itemTexts(cardFor(view, QStringLiteral("worker1"))),
             (QStringList{QStringLiteral("Validar login"), QStringLiteral("Testes do fluxo")}));
}

void TstActivityView::otherAgentUpdatesList()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);

    emit backend.activityChanged(makeActivity(QStringLiteral("b1"), QStringLiteral("p2"),
                                              QStringLiteral("Gerar CSV"), 2, true));
    flush();

    QCOMPARE(itemTexts(cardFor(view, QStringLiteral("worker2"))), QStringList{QStringLiteral("Gerar CSV")});
    QCOMPARE(static_cast<int>(itemTexts(cardFor(view, QStringLiteral("worker1"))).size()), 2);
}

void TstActivityView::countTracksActivities()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    QSignalSpy counts(&view, &ActivityView::countChanged);
    setUpSpace(backend, view);

    QVERIFY(!counts.isEmpty());
    QCOMPARE(counts.last().first().toInt(), 3);

    emit backend.activityRemoved(QStringLiteral("a2"), QStringLiteral("p1"), QStringLiteral("Testes do fluxo"),
                                 QString());
    QCOMPARE(counts.last().first().toInt(), 2);
}

void TstActivityView::agentDoneShowsToast()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    QSignalSpy done(&view, &ActivityView::agentActivityDone);
    QSignalSpy attention(&view, &ActivityView::attentionChanged);
    setUpSpace(backend, view);

    emit backend.activityRemoved(QStringLiteral("a1"), QStringLiteral("p1"), QStringLiteral("Validar login"),
                                 QStringLiteral("p2"));

    QCOMPARE(done.count(), 1);
    QCOMPARE(done.first().first().toString(), QStringLiteral("worker2 completed: Validar login"));
    QCOMPARE(attention.count(), 1);
    QCOMPARE(attention.first().first().toBool(), true);

    view.setActive(true);
    QCOMPARE(attention.last().first().toBool(), false);
    QCOMPARE(view.findChild<QLabel*>(QStringLiteral("activityToastText"))->text(),
             QStringLiteral("worker2 completed: Validar login"));
}

void TstActivityView::unsupportedShowsMessage()
{
    FakeActivityBackend backend;
    seed(backend);
    backend.m_supportsActivities = false;
    ActivityView view;
    QSignalSpy counts(&view, &ActivityView::countChanged);
    setUpSpace(backend, view);

    auto* message = view.findChild<QLabel*>(QStringLiteral("activityUnsupported"));
    QVERIFY(message);
    QVERIFY(!message->isHidden());
    QCOMPARE(message->text(), QStringLiteral("Activity needs the Belka server."));
    QCOMPARE(counts.last().first().toInt(), 0);
}

void TstActivityView::agentCountsFollowActivities()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    QHash<QString, int> latest;
    connect(&view, &ActivityView::agentCountsChanged, &view,
            [&latest](const QHash<QString, int>& counts) { latest = counts; });
    setUpSpace(backend, view);

    QCOMPARE(latest.value(QStringLiteral("p1")), 2);
    QCOMPARE(latest.value(QStringLiteral("p3")), 1);
    QVERIFY(!latest.contains(QStringLiteral("p2")));

    emit backend.activityRemoved(QStringLiteral("a2"), QStringLiteral("p1"), QStringLiteral("Testes do fluxo"),
                                 QString());
    QCOMPARE(latest.value(QStringLiteral("p1")), 1);
}

void TstActivityView::focusAgentScrollsAndHighlights()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);
    view.resize(420, 180);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    flush();

    QFrame* card = cardFor(view, QStringLiteral("worker2"));
    QVERIFY(card);
    auto* scroll = view.findChild<QScrollArea*>(QStringLiteral("activityScroll"));
    QVERIFY(scroll);

    QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
    view.focusAgent(QStringLiteral("p2"));
    QVERIFY(card->property("highlighted").toBool());
    const QPoint top = card->mapTo(scroll->viewport(), QPoint(0, 0));
    QVERIFY(top.y() < scroll->viewport()->height());
    QVERIFY(top.y() + card->height() > 0);
    QVERIFY(scroll->verticalScrollBar()->value() > 0);

    QTest::qWait(1700);
    QVERIFY(!card->property("highlighted").toBool());
}

void TstActivityView::emptyAgentOffersPrompt()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);

    QFrame* empty = cardFor(view, QStringLiteral("worker2"));
    QFrame* busy = cardFor(view, QStringLiteral("worker1"));
    QVERIFY(empty);
    QVERIFY(busy);
    QVERIFY(empty->findChild<QLabel*>(QStringLiteral("activityPromptText"))->isVisibleTo(empty));
    QVERIFY(empty->findChild<QPushButton*>(QStringLiteral("activityPromptSend"))->isVisibleTo(empty));
    QVERIFY(empty->findChild<QPushButton*>(QStringLiteral("activityPromptCopy"))->isVisibleTo(empty));
    QVERIFY(!busy->findChild<QPushButton*>(QStringLiteral("activityPromptSend"))->isVisibleTo(busy));
    QVERIFY(!busy->findChild<QPushButton*>(QStringLiteral("activityPromptCopy"))->isVisibleTo(busy));
}

void TstActivityView::blockedAgentKeepsPromptDisabled()
{
    FakeActivityBackend backend;
    seed(backend);
    ActivityView view;
    setUpSpace(backend, view);

    QFrame* card = cardFor(view, QStringLiteral("worker2"));
    QVERIFY(card);
    auto* send = card->findChild<QPushButton*>(QStringLiteral("activityPromptSend"));
    auto* hint = card->findChild<QLabel*>(QStringLiteral("activityPromptHint"));
    QVERIFY(!send->isEnabled());
    QVERIFY(hint->isVisibleTo(card));
    QVERIFY(hint->text().contains(QStringLiteral("answer in its terminal")));

    QSignalSpy spy(&view, &ActivityView::activityPromptRequested);
    send->click();
    QCOMPARE(spy.count(), 0);
}

void TstActivityView::sendPromptEmitsPane()
{
    FakeActivityBackend backend;
    seed(backend);
    backend.m_snapshot.agents.append(makeAgent(QStringLiteral("p4"), QStringLiteral("worker4"), model::AgentStatus::Idle));
    ActivityView view;
    setUpSpace(backend, view);

    QFrame* card = cardFor(view, QStringLiteral("worker4"));
    QVERIFY(card);
    auto* send = card->findChild<QPushButton*>(QStringLiteral("activityPromptSend"));
    QVERIFY(send->isEnabled());
    QVERIFY(!card->findChild<QLabel*>(QStringLiteral("activityPromptHint"))->isVisibleTo(card));

    QSignalSpy spy(&view, &ActivityView::activityPromptRequested);
    send->click();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("p4"));
}

void TstActivityView::copyPutsPromptOnClipboard()
{
    FakeActivityBackend backend;
    seed(backend);
    backend.m_snapshot.agents.append(makeAgent(QStringLiteral("p4"), QStringLiteral("worker4"), model::AgentStatus::Idle));
    ActivityView view;
    setUpSpace(backend, view);

    QFrame* card = cardFor(view, QStringLiteral("worker4"));
    QVERIFY(card);
    QGuiApplication::clipboard()->clear();
    card->findChild<QPushButton*>(QStringLiteral("activityPromptCopy"))->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), belka::app::agentinstructions::activityPromptText());
}

void TstActivityView::promptHidesAfterFirstActivity()
{
    FakeActivityBackend backend;
    seed(backend);
    backend.m_snapshot.agents.append(makeAgent(QStringLiteral("p4"), QStringLiteral("worker4"), model::AgentStatus::Idle));
    ActivityView view;
    setUpSpace(backend, view);

    QFrame* card = cardFor(view, QStringLiteral("worker4"));
    QVERIFY(card);
    auto* prompt = card->findChild<QPushButton*>(QStringLiteral("activityPromptSend"));
    QVERIFY(prompt->isVisibleTo(card));

    auto* field = card->findChild<QLineEdit*>(QStringLiteral("activityAdd"));
    QVERIFY(field);
    QTest::keyClicks(field, QStringLiteral("Planejar a tela"));
    QTest::keyClick(field, Qt::Key_Return);
    flush();

    QCOMPARE(itemTexts(cardFor(view, QStringLiteral("worker4"))), QStringList{QStringLiteral("Planejar a tela")});
    QVERIFY(!prompt->isVisibleTo(card));
}

void TstActivityView::promptNamesNoAgentTool()
{
    const QString text = belka::app::agentinstructions::activityPromptText();
    QVERIFY(!text.contains(QStringLiteral("Claude"), Qt::CaseInsensitive));
    QVERIFY(!text.contains(QStringLiteral("Codex"), Qt::CaseInsensitive));
    QVERIFY(!text.contains(QStringLiteral("Gemini"), Qt::CaseInsensitive));
    QVERIFY(text.contains(QStringLiteral("add_activity")));
    QVERIFY(text.contains(QStringLiteral("start_activity")));
    QVERIFY(text.contains(QStringLiteral("done_activity")));
    QVERIFY(text.startsWith(QStringLiteral("Belka shows what each agent is doing")));
}

void TstActivityView::screenshotWhenRequested()
{
    const QString dir = qEnvironmentVariable("BELKA_SHOT_DIR");
    if (dir.isEmpty() || !QDir(dir).exists())
        QSKIP("defina BELKA_SHOT_DIR para gerar as imagens");

    belka::theme::loadBundledFonts();
    for (const bool supported : {true, false}) {
        FakeActivityBackend backend;
        seed(backend);
        backend.m_supportsActivities = supported;
        QWidget window;
        window.setFont(belka::theme::uiFont());
        window.setStyleSheet(QStringLiteral("QWidget { background: #26282C; }"));
        auto* row = new QHBoxLayout(&window);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(0);
        belka::app::ToolRail rail;
        rail.setCurrent(belka::app::ToolRail::Tool::Activity);
        rail.setBadge(belka::app::ToolRail::Tool::Activity, supported ? 3 : 0, belka::theme::accent());
        ActivityView view;
        row->addWidget(&rail);
        row->addWidget(&view, 1);
        view.setBackend(&backend);
        view.setSnapshot(backend.m_snapshot);
        view.selectSpace(QStringLiteral("ws1"));
        view.setWorktrees({
            {QStringLiteral("p1"), {QStringLiteral("/home/dev/meu-projeto/.worktrees/login/app"), QStringLiteral("feat/login"), 6}},
            {QStringLiteral("p2"), {QStringLiteral("/home/dev/meu-projeto/.worktrees/relatorio/api"), QStringLiteral("feat/relatorio"), 3}},
            {QStringLiteral("p3"), {QStringLiteral("/home/dev/meu-projeto/.worktrees/docs/app"), QStringLiteral("feat/docs"), 0}},
        });
        view.setActive(true);
        window.resize(1440, 900);
        window.show();
        QTest::qWait(200);
        flush();
        const QString name = supported ? QStringLiteral("109-atividade.png") : QStringLiteral("109-atividade-sem-suporte.png");
        QVERIFY(window.grab().save(QDir(dir).filePath(name)));
    }
}

}

QTEST_MAIN(TstActivityView)
#include "tst_activityview.moc"
