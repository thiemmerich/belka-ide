#include "app/boardview.h"
#include "app/markdown.h"
#include "app/noteread.h"
#include "app/noteitem.h"
#include "backend/agentbackend.h"
#include "model/modeltypes.h"
#include "theme/theme.h"
#include "comboprobe.h"

#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QFontMetrics>
#include <QFrame>
#include <QScrollArea>
#include <QScrollBar>
#include <QHash>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>
#include <QUrl>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <utility>

using belka::app::BoardView;
using belka::app::NoteItem;
using belka::app::noteColorFor;
using belka::protocol::Note;
namespace protocol = belka::protocol;
namespace theme = belka::theme;

namespace {

Note makeNote(const QString& id, const QString& boardId, const QString& title, const QStringList& tags = {},
              const QString& author = QStringLiteral("user"))
{
    Note note;
    note.id = id;
    note.boardId = boardId;
    note.title = title;
    note.body = QStringLiteral("Corpo de teste\nSegunda linha");
    note.tags = tags;
    note.author = author;
    note.color = QStringLiteral("blue");
    note.x = 40;
    note.y = 40;
    return note;
}

class FakeNotesBackend : public belka::backend::AgentBackend {
public:
    explicit FakeNotesBackend(QObject* parent = nullptr) : AgentBackend(parent) {}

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

    bool supportsNotes() const override { return m_supportsNotes; }

    void listNotes(const QString& boardId, belka::backend::NotesDone done) override
    {
        listed.append(boardId);
        QList<Note> result;
        for (const Note& note : notes) {
            if (note.boardId == boardId)
                result.append(note);
        }
        done(true, result, {});
    }

    void createNote(const Note& note, belka::backend::NoteDone done) override
    {
        Note created = note;
        created.id = QStringLiteral("n%1").arg(++m_sequence);
        notes.append(created);
        createdIds.append(created.id);
        done(true, created, {});
    }

    void updateNote(const Note& note, belka::backend::NoteDone done) override
    {
        if (failUpdate) {
            done(false, {}, QStringLiteral("servidor recusou"));
            return;
        }
        Note saved = note;
        for (const Note& existing : notes) {
            if (existing.id == note.id)
                saved.locked = existing.locked;
        }
        replace(saved);
        updatedIds.append(note.id);
        done(true, saved, {});
    }

    void setNoteLocked(const Note& edited, bool locked, belka::backend::NoteDone done) override
    {
        lockRequests.append({edited.id, locked});
        if (holdLock) {
            heldLock = [this, edited, locked, done] { applyLock(edited, locked, done); };
            return;
        }
        applyLock(edited, locked, done);
    }

    void listDoneNotes(const QString& boardId, belka::backend::NotesDone done) override
    {
        QList<Note> result;
        for (const Note& note : doneList) {
            if (note.boardId == boardId)
                result.append(note);
        }
        done(true, result, {});
    }

    void reopenNote(const QString& noteId, belka::backend::NoteDone done) override
    {
        for (int i = 0; i < doneList.size(); ++i) {
            if (doneList.at(i).id == noteId) {
                Note restored = doneList.takeAt(i);
                restored.doneAt.clear();
                restored.doneBy.clear();
                notes.append(restored);
                reopenedIds.append(noteId);
                done(true, restored, {});
                return;
            }
        }
        done(false, {}, QStringLiteral("nota inexistente"));
    }

    void moveNote(const QString& noteId, int x, int y, belka::backend::NoteDone done) override
    {
        for (Note& note : notes) {
            if (note.id == noteId) {
                note.x = x;
                note.y = y;
                moves.append({noteId, QPoint(x, y)});
                done(true, note, {});
                return;
            }
        }
        done(false, {}, QStringLiteral("nota inexistente"));
    }

    void doneNote(const QString& noteId, belka::backend::Done done) override
    {
        for (int i = 0; i < notes.size(); ++i) {
            if (notes.at(i).id == noteId) {
                Note finished = notes.takeAt(i);
                removed.insert(noteId, finished);
                finished.doneAt = QStringLiteral("2026-12-16T12:00:00.000Z");
                finished.doneBy = QStringLiteral("user");
                doneList.append(finished);
                doneIds.append(noteId);
                done(true, noteId, {});
                return;
            }
        }
        done(false, {}, QStringLiteral("nota inexistente"));
    }

    void undoNote(const QString& undoToken, belka::backend::NoteDone done) override
    {
        const auto found = removed.find(undoToken);
        if (found == removed.end()) {
            done(false, {}, QStringLiteral("token inválido"));
            return;
        }
        const Note restored = found.value();
        removed.erase(found);
        for (int i = 0; i < doneList.size(); ++i) {
            if (doneList.at(i).id == restored.id) {
                doneList.removeAt(i);
                break;
            }
        }
        notes.append(restored);
        undoneIds.append(undoToken);
        done(true, restored, {});
    }

    void enqueueNote(const QString& noteId, belka::backend::NotesDone done) override
    {
        enqueued.append(noteId);
        if (failQueue) {
            answer(done, false, {}, QStringLiteral("falhou"));
            return;
        }
        int total = 0;
        for (const Note& note : notes) {
            if (note.queuePosition > 0)
                ++total;
        }
        QList<Note> changed;
        for (Note& note : notes) {
            if (note.id == noteId && note.queuePosition == 0) {
                note.queuePosition = total + 1;
                changed.append(note);
            }
        }
        answer(done, true, changed, {});
    }

    void reorderNote(const QString& noteId, int position, belka::backend::NotesDone done) override
    {
        reordered.append({noteId, position});
        if (failQueue) {
            answer(done, false, {}, QStringLiteral("falhou"));
            return;
        }
        int from = 0;
        int total = 0;
        for (const Note& note : notes) {
            if (note.queuePosition > 0)
                ++total;
            if (note.id == noteId)
                from = note.queuePosition;
        }
        if (from == 0) {
            answer(done, false, {}, QStringLiteral("fora da fila"));
            return;
        }
        const int to = std::clamp(position, 1, total);
        QList<Note> changed;
        for (Note& note : notes) {
            if (note.queuePosition == 0)
                continue;
            int target = note.queuePosition;
            if (note.id == noteId)
                target = to;
            else if (from < to && target > from && target <= to)
                target -= 1;
            else if (from > to && target >= to && target < from)
                target += 1;
            if (target != note.queuePosition) {
                note.queuePosition = target;
                changed.append(note);
            }
        }
        answer(done, true, changed, {});
    }

    void dequeueNote(const QString& noteId, int x, int y, belka::backend::NotesDone done) override
    {
        dequeued.append({noteId, QPoint(x, y)});
        if (failQueue) {
            answer(done, false, {}, QStringLiteral("falhou"));
            return;
        }
        for (Note& note : notes) {
            if (note.id != noteId || note.queuePosition == 0)
                continue;
            const int from = note.queuePosition;
            note.queuePosition = 0;
            note.x = x;
            note.y = y;
            QList<Note> changed{note};
            for (Note& other : notes) {
                if (other.queuePosition > from) {
                    other.queuePosition -= 1;
                    changed.append(other);
                }
            }
            answer(done, true, changed, {});
            return;
        }
        answer(done, false, {}, QStringLiteral("fora da fila"));
    }

    void setSupportsNotes(bool supported) { m_supportsNotes = supported; }
    void setSnapshot(const belka::model::Snapshot& snapshot) { m_snapshot = snapshot; }

    void flushReplies()
    {
        const auto replies = pendingReplies;
        pendingReplies.clear();
        for (const auto& reply : replies)
            reply();
    }

    QList<Note> notes;
    QStringList listed;
    QStringList createdIds;
    QStringList updatedIds;
    QStringList doneIds;
    QStringList reopenedIds;
    bool failUpdate = false;
    QStringList undoneIds;
    QList<QPair<QString, QPoint>> moves;
    QStringList enqueued;
    QList<QPair<QString, int>> reordered;
    QList<QPair<QString, QPoint>> dequeued;
    bool deferQueue = false;
    bool failQueue = false;
    QList<std::function<void()>> pendingReplies;
    QList<QPair<QString, bool>> lockRequests;
    bool failLock = false;
    bool holdLock = false;
    std::function<void()> heldLock;

    void releaseLock()
    {
        if (!heldLock)
            return;
        auto run = std::move(heldLock);
        heldLock = nullptr;
        run();
    }

private:
    void applyLock(const Note& edited, bool locked, const belka::backend::NoteDone& done)
    {
        if (failLock) {
            done(false, {}, QStringLiteral("servidor recusou"));
            return;
        }
        for (Note& note : notes) {
            if (note.id == edited.id) {
                note = edited;
                note.locked = locked;
                done(true, note, {});
                return;
            }
        }
        done(false, {}, QStringLiteral("nota inexistente"));
    }

    void answer(const belka::backend::NotesDone& done, bool ok, const QList<Note>& changed, const QString& error)
    {
        if (!deferQueue) {
            done(ok, changed, error);
            return;
        }
        pendingReplies.append([done, ok, changed, error] { done(ok, changed, error); });
    }

    void replace(const Note& note)
    {
        for (Note& existing : notes) {
            if (existing.id == note.id) {
                existing = note;
                return;
            }
        }
    }

    belka::model::Snapshot m_snapshot;
    QHash<QString, Note> removed;
    QList<Note> doneList;
    bool m_supportsNotes = true;
    int m_sequence = 0;
};

belka::model::Snapshot makeSnapshot()
{
    belka::model::Snapshot snapshot;
    belka::model::Workspace workspace;
    workspace.id = QStringLiteral("w1");
    workspace.label = QStringLiteral("demo-app");
    snapshot.workspaces.append(workspace);
    belka::model::Agent agent;
    agent.paneId = QStringLiteral("w1:p1");
    agent.workspaceId = QStringLiteral("w1");
    agent.agent = QStringLiteral("claude");
    agent.title = QStringLiteral("worker1");
    agent.status = belka::model::AgentStatus::Working;
    snapshot.agents.append(agent);
    return snapshot;
}

QWidget* activeMouseTarget(QWidget* fallback)
{
    QWidget* grabber = QWidget::mouseGrabber();
    return grabber ? grabber : fallback;
}

int topEdgeAt(const QImage& image, int x, const QColor& paper)
{
    for (int y = 0; y < image.height(); ++y) {
        const QColor pixel = QColor::fromRgb(image.pixel(x, y));
        if (std::abs(pixel.red() - paper.red()) <= 2 && std::abs(pixel.green() - paper.green()) <= 2
            && std::abs(pixel.blue() - paper.blue()) <= 2)
            return y;
    }
    return -1;
}

Note makeQueued(const QString& id, int position)
{
    Note note = makeNote(id, QStringLiteral("general"), id);
    note.queuePosition = position;
    return note;
}

void sendMouse(QWidget* target, QEvent::Type type, const QPoint& local, const QPoint& global, Qt::MouseButton button,
               Qt::MouseButtons buttons)
{
    QMouseEvent event(type, QPointF(local), QPointF(global), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &event);
}

void dragNote(NoteItem* item, const QPoint& grab, const QPoint& target)
{
    const QPoint start = item->mapToGlobal(grab);
    sendMouse(item, QEvent::MouseButtonPress, grab, start, Qt::LeftButton, Qt::LeftButton);
    const QPoint nudged = start + QPoint(12, 12);
    sendMouse(item, QEvent::MouseMove, item->mapFromGlobal(nudged), nudged, Qt::NoButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseMove, item->mapFromGlobal(target), target, Qt::NoButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, item->mapFromGlobal(target), target, Qt::LeftButton, Qt::NoButton);
}

QPoint findPencilHitPoint(NoteItem* item)
{
    for (int y = 0; y < 40; ++y) {
        for (int x = item->width() - 40; x < item->width(); ++x) {
            const QPoint local(x, y);
            if (item->pencilHit(local))
                return local;
        }
    }
    return {};
}

QPoint findCheckboxHitPoint(NoteItem* item)
{
    for (int y = 0; y < 60; ++y) {
        for (int x = 0; x < 60; ++x) {
            const QPoint local(x, y);
            sendMouse(item, QEvent::MouseMove, local, item->mapToGlobal(local), Qt::NoButton, Qt::NoButton);
            if (item->cursor().shape() == Qt::PointingHandCursor)
                return local;
        }
    }
    return {};
}

QPoint findLinkHitPoint(NoteItem* item)
{
    for (int y = 38; y < item->height(); ++y) {
        for (int x = 16; x < item->width(); ++x) {
            const QPoint local(x, y);
            sendMouse(item, QEvent::MouseMove, local, item->mapToGlobal(local), Qt::NoButton, Qt::NoButton);
            if (item->cursor().shape() == Qt::PointingHandCursor)
                return local;
        }
    }
    return {};
}

struct LinkOpenerGuard {
    QList<QUrl> urls;

    LinkOpenerGuard()
    {
        belka::app::markdown::setLinkOpener([this](const QUrl& url) { urls.append(url); });
    }
    ~LinkOpenerGuard() { belka::app::markdown::setLinkOpener({}); }
};

}

class tst_BoardView : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void opensGeneralBoardAndListsItsNotes();
    void boardComboIsDark();
    void addNoteCreatesAndOpensPanel();
    void draggedNoteCallsMoveNote();
    void snapshotDuringDragKeepsNoteUnderMouse();
    void firstDragKeepsCardUnderMouse();
    void dragLeavesNoVacancyBehind();
    void doneRemovesNoteAndUndoRestoresIt();
void freshNoteHasNoDoneButtonUntilPanelReopens();
void editedTextIsSavedAfterPause();
void failedSaveShowsErrorAndKeepsText();
void doneListShowsDoneNotesAndReopens();
void failedSaveRetriesOnNextCommit();
void undoRefreshesDoneCount();
void switchingBoardSavesPendingEdit();
void longDoneListStaysScrollable();
void saveBrief167Shots();
    void panelConcluirButtonConcludesSelectedNote();
    void cardCheckboxHitAreaConcludesNote();
    void cardClickOutsideCheckboxOpensReadView();
    void cardClickOpensReadViewNotPanel();
    void pencilOpensPanelNotReadView();
    void readViewEditButtonOpensPanel();
    void readViewCloses();
    void readViewCompleteConcludesNote();
    void readViewFollowsServerChanges();
    void readViewStartsAtTopForEachNote();
    void lockCheckboxShowsLockOnlyAfterReply();
    void failedLockRestoresCheckboxAndShowsError();
    void lockReplyAfterSwitchingNoteLeavesOtherPanel();
    void typedTextGoesInTheLockRequest();
    void lockAfterFailedSaveKeepsTypedText();
    void failedLockKeepsTypedText();
    void titleSaveKeepsLockedNoteLocked();
    void readViewCardHasRoundedCorners();
    void doubleClickOnCheckboxConcludesOnce();
    void cardCheckboxShowsHandCursor();
    void queuedCardCheckboxConcludesNote();
    void agentDoneShowsToastAndAttention();
    void agentDoneWhileHiddenWaitsForBoard();
    void severalAgentDonesWhileHiddenCountExtras();
    void tagFilterHidesOtherNotes();
    void authorChipCyclesFilter();
    void unsupportedBackendShowsMessage();
    void saveScreenshotsWhenRequested();
    void wrapsLongTitleAndBodyOnTheCard();
    void panelWidthIsClampedAndRemembered();
    void panelBodyGrowsWithWindow();
    void authorLineShowsRealAuthor();
    void organizeLaysOutOverlappedNotesByCreation();
    void queueStripListsPriorizadosInOrder();
    void queuedCardsStayStraightAndAligned();
    void emptyQueueStripShowsHint();
    void dragIdeaOntoStripEnqueuesAtEnd();
    void ideaHoverOverStripShowsSlotAtEnd();
    void dragInsideStripReordersByDropSlot();
    void dragOutOfStripDequeuesAtDropPoint();
    void tirarDaFilaButtonDequeuesToFreeSpot();
    void organizeLeavesQueuedNotesAlone();
    void ideaDropOnStripShowsCardAtEndBeforeReply();
    void dequeueShowsCardOnMuralBeforeReply();
    void reorderUpdatesNumbersBeforeReply();
    void queueErrorReloadsBoardAndShowsMessage();
    void draggedCardIsNotMovedByBoardReload();
    void saveBrief95Shots();
    void saveBrief117Shots();
    void saveBrief123Shots();
    void saveBrief145Shot();
    void longMarkdownBodyStaysAboveFooter();
    void linkClickOpensUrlWithoutSelectingNote();
    void clickOutsideLinkStillSelectsNote();
    void ctrlClickOnUrlInEditorOpensIt();

private:
    QTemporaryDir m_settingsDir;
};

void tst_BoardView::opensGeneralBoardAndListsItsNotes()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Ideia geral")),
                     makeNote(QStringLiteral("w1-1"), QStringLiteral("w1"), QStringLiteral("Do space"))};

    BoardView view;
    view.resize(1000, 700);
    view.show();
    QSignalSpy status(&view, &BoardView::statusMessage);
    view.setActive(true);
    view.setBackend(&backend);
    view.setSnapshot(backend.snapshot());

    QCOMPARE(backend.listed.last(), QStringLiteral("general"));
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g1")));
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-w1-1")));
    QCOMPARE(status.last().first().toString(), QStringLiteral("1 post-it(s)"));
}

void tst_BoardView::boardComboIsDark()
{
    theme::setAccent(theme::Accent::Yellow);
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Ideia geral")),
                     makeNote(QStringLiteral("w1-1"), QStringLiteral("w1"), QStringLiteral("Do space"))};

    BoardView view;
    view.resize(1000, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setActive(true);
    view.setBackend(&backend);
    view.setSnapshot(makeSnapshot());

    auto* box = view.findChild<QComboBox*>(QStringLiteral("boardSelect"));
    QVERIFY(box);
    QVERIFY(box->count() >= 2);
    QVERIFY(box->isVisible());
    box->setCurrentIndex(0);
    QVERIFY(nearColor(comboFieldColor(box), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(box, box->count() - 1), QColor(0x1E, 0x1F, 0x22)));
    QVERIFY(nearColor(comboPopupColor(box, 0), theme::accent()));
}

void tst_BoardView::addNoteCreatesAndOpensPanel()
{
    FakeNotesBackend backend;
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    view.findChild<QPushButton*>(QStringLiteral("addNote"))->click();

    QCOMPARE(backend.createdIds.size(), 1);
    auto* title = view.findChild<QLineEdit*>(QStringLiteral("noteTitle"));
    QVERIFY(title);
    QCOMPARE(title->text(), QStringLiteral("New post-it"));
    QVERIFY(title->isVisibleTo(&view));
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-n1")));
}

void tst_BoardView::freshNoteHasNoDoneButtonUntilPanelReopens()
{
    FakeNotesBackend backend;
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    auto* done = view.findChild<QPushButton*>(QStringLiteral("noteDoneButton"));
    QVERIFY(done);

    view.findChild<QPushButton*>(QStringLiteral("addNote"))->click();
    QVERIFY(done->isHidden());

    view.setFocus();
    QTest::keyClick(&view, Qt::Key_Escape);
    QVERIFY(view.findChild<QFrame*>(QStringLiteral("notePanel"))->isHidden());
    emit view.findChild<NoteItem*>(QStringLiteral("note-n1"))->editRequested(QStringLiteral("n1"));
    QVERIFY(!done->isHidden());
}

void tst_BoardView::editedTextIsSavedAfterPause()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("antigo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* title = view.findChild<QLineEdit*>(QStringLiteral("noteTitle"));
    auto* status = view.findChild<QLabel*>(QStringLiteral("saveStatus"));
    QVERIFY(status);

    title->setText(QStringLiteral("novo texto"));
    QVERIFY(status->isVisibleTo(&view));
    QCOMPARE(status->text(), QStringLiteral("saving\u2026"));
    QTest::qWait(1000);
    QCOMPARE(backend.updatedIds.size(), 0);
    QTest::qWait(900);
    QCOMPARE(backend.updatedIds.size(), 1);
    QCOMPARE(backend.notes.first().title, QStringLiteral("novo texto"));
    QVERIFY(status->text().startsWith(QStringLiteral("Changes saved at ")));
    QVERIFY(!status->property("error").toBool());
}

void tst_BoardView::failedSaveShowsErrorAndKeepsText()
{
    FakeNotesBackend backend;
    backend.failUpdate = true;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("antigo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* title = view.findChild<QLineEdit*>(QStringLiteral("noteTitle"));
    auto* status = view.findChild<QLabel*>(QStringLiteral("saveStatus"));

    title->setText(QStringLiteral("texto que falhou"));
    QTest::qWait(1700);
    QVERIFY(status->isVisibleTo(&view));
    QVERIFY(status->text().contains(QStringLiteral("servidor recusou")));
    QVERIFY(status->property("error").toBool());
    QCOMPARE(title->text(), QStringLiteral("texto que falhou"));
}

void tst_BoardView::doneListShowsDoneNotesAndReopens()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Concluir e reabrir"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    auto* listButton = view.findChild<QPushButton*>(QStringLiteral("doneListButton"));
    QVERIFY(listButton);
    QCOMPARE(listButton->text(), QStringLiteral("Completed (0)"));

    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->doneRequested(QStringLiteral("g1"));
    QCOMPARE(listButton->text(), QStringLiteral("Completed (1)"));

    int rowsBefore = -1;
    QTimer::singleShot(200, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        QList<QPushButton*> reopens;
        for (QPushButton* button : dialog->findChildren<QPushButton*>()) {
            if (button->text() == QStringLiteral("Reopen"))
                reopens.append(button);
        }
        rowsBefore = reopens.size();
        if (!reopens.isEmpty())
            reopens.first()->click();
        dialog->accept();
    });
    listButton->click();

    QCOMPARE(rowsBefore, 1);
    QCOMPARE(backend.reopenedIds, QStringList {QStringLiteral("g1")});
    QCOMPARE(listButton->text(), QStringLiteral("Completed (0)"));
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g1")));
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g1"))->isVisibleTo(&view));
}

void tst_BoardView::failedSaveRetriesOnNextCommit()
{
    FakeNotesBackend backend;
    backend.failUpdate = true;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("antigo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* title = view.findChild<QLineEdit*>(QStringLiteral("noteTitle"));
    auto* status = view.findChild<QLabel*>(QStringLiteral("saveStatus"));

    title->setText(QStringLiteral("texto novo"));
    QTest::qWait(1700);
    QVERIFY(status->property("error").toBool());

    emit title->editingFinished();
    QVERIFY(status->property("error").toBool());
    QCOMPARE(backend.updatedIds.size(), 0);

    backend.failUpdate = false;
    emit title->editingFinished();
    QCOMPARE(backend.updatedIds, QStringList {QStringLiteral("g1")});
    QCOMPARE(backend.notes.first().title, QStringLiteral("texto novo"));
    QVERIFY(status->text().startsWith(QStringLiteral("Changes saved at ")));
    QVERIFY(!status->property("error").toBool());
}

void tst_BoardView::undoRefreshesDoneCount()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Desfazer"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    auto* listButton = view.findChild<QPushButton*>(QStringLiteral("doneListButton"));

    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->doneRequested(QStringLiteral("g1"));
    QCOMPARE(listButton->text(), QStringLiteral("Completed (1)"));

    view.findChild<QPushButton*>(QStringLiteral("undoButton"))->click();
    QCOMPARE(backend.undoneIds, QStringList {QStringLiteral("g1")});
    QCOMPARE(listButton->text(), QStringLiteral("Completed (0)"));
}

void tst_BoardView::switchingBoardSavesPendingEdit()
{
    FakeNotesBackend backend;
    backend.setSnapshot(makeSnapshot());
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("antigo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    view.setSnapshot(backend.snapshot());
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));

    view.findChild<QLineEdit*>(QStringLiteral("noteTitle"))->setText(QStringLiteral("digitado antes de trocar"));
    view.selectSpace(QStringLiteral("w1"));

    QCOMPARE(backend.updatedIds, QStringList {QStringLiteral("g1")});
    QCOMPARE(backend.notes.first().title, QStringLiteral("digitado antes de trocar"));
    QVERIFY(backend.listed.contains(QStringLiteral("w1")));
}

void tst_BoardView::longDoneListStaysScrollable()
{
    FakeNotesBackend backend;
    for (int i = 1; i <= 40; ++i)
        backend.notes.append(makeNote(QStringLiteral("g%1").arg(i), QStringLiteral("general"), QStringLiteral("Concluído %1").arg(i)));
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    for (int i = 1; i <= 40; ++i)
        emit view.findChild<NoteItem*>(QStringLiteral("note-g%1").arg(i))->doneRequested(QStringLiteral("g%1").arg(i));
    auto* listButton = view.findChild<QPushButton*>(QStringLiteral("doneListButton"));
    QCOMPARE(listButton->text(), QStringLiteral("Completed (40)"));

    int dialogHeight = -1;
    bool scrollable = false;
    QTimer::singleShot(200, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        dialogHeight = dialog->height();
        auto* scroll = dialog->findChild<QScrollArea*>(QStringLiteral("doneScroll"));
        scrollable = scroll && scroll->verticalScrollBar()->maximum() > 0;
        dialog->accept();
    });
    listButton->click();

    QVERIFY(dialogHeight > 0);
    QVERIFY(dialogHeight < 700);
    QVERIFY(scrollable);
}

void tst_BoardView::draggedNoteCallsMoveNote()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Arrastar"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    item->move(300, 200);
    emit item->dragFinished(QStringLiteral("g1"), item->pos());

    QCOMPARE(backend.moves.size(), 1);
    QCOMPARE(backend.moves.first().first, QStringLiteral("g1"));
    QCOMPARE(backend.moves.first().second, QPoint(300, 200));
}

void tst_BoardView::snapshotDuringDragKeepsNoteUnderMouse()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Arrastar"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    const QPoint start = item->pos();
    const QPoint grip(20, 40);
    QTest::mousePress(item, Qt::LeftButton, Qt::NoModifier, grip);
    QMouseEvent move(QEvent::MouseMove, QPointF(grip + QPoint(120, 80)),
                     QPointF(item->mapToGlobal(grip + QPoint(120, 80))), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(item, &move);
    const QPoint dragged = item->pos();
    QVERIFY(dragged != start);

    view.setSnapshot(belka::model::Snapshot{});
    QCOMPARE(item->pos(), dragged);

    QTest::mouseRelease(item, Qt::LeftButton, Qt::NoModifier, item->mapFromGlobal(item->mapToGlobal(grip)));
    QCOMPARE(backend.moves.size(), 1);
    QCOMPARE(backend.moves.first().second, view.findChild<QWidget*>(QStringLiteral("boardMural"))->mapFrom(&view, dragged));
}

void tst_BoardView::firstDragKeepsCardUnderMouse()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Arrastar"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    const QPoint grip(40, 40);
    QTest::mousePress(item, Qt::LeftButton, Qt::NoModifier, grip);
    const QPoint start = item->mapToGlobal(grip);

    sendMouse(activeMouseTarget(item), QEvent::MouseMove, QPoint(), start + QPoint(30, 10), Qt::NoButton,
              Qt::LeftButton);
    QCOMPARE(QWidget::mouseGrabber(), static_cast<QWidget*>(item));
    const QPoint afterFirstMove = item->pos();

    sendMouse(activeMouseTarget(item), QEvent::MouseMove, QPoint(), start + QPoint(150, 70), Qt::NoButton,
              Qt::LeftButton);
    QCOMPARE(item->pos(), afterFirstMove + QPoint(120, 60));
    const QPoint dragged = item->pos();

    QWidget* target = activeMouseTarget(item);
    sendMouse(target, QEvent::MouseButtonRelease, target->mapFromGlobal(start + QPoint(150, 70)),
              start + QPoint(150, 70), Qt::LeftButton, Qt::NoButton);
    QVERIFY(QWidget::mouseGrabber() != static_cast<QWidget*>(item));
    QCOMPARE(backend.moves.size(), 1);
    QCOMPARE(backend.moves.first().first, QStringLiteral("g1"));
    QCOMPARE(backend.moves.first().second,
             view.findChild<QWidget*>(QStringLiteral("boardMural"))->mapFrom(&view, dragged));
}

void tst_BoardView::dragLeavesNoVacancyBehind()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Arrastar"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    const QPoint grip(40, 40);
    QTest::mousePress(item, Qt::LeftButton, Qt::NoModifier, grip);
    sendMouse(activeMouseTarget(item), QEvent::MouseMove, QPoint(), item->mapToGlobal(grip) + QPoint(60, 30),
              Qt::NoButton, Qt::LeftButton);
    QVERIFY(item->isDragging());

    QVERIFY(!view.findChild<QWidget*>(QStringLiteral("noteVacancy")));
}

void tst_BoardView::doneRemovesNoteAndUndoRestoresIt()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Concluir"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->doneRequested(QStringLiteral("g1"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    QCOMPARE(backend.doneIds, QStringList{QStringLiteral("g1")});
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g1")));
    auto* undoLabel = view.findChild<QLabel*>(QStringLiteral("undoLabel"));
    QVERIFY(undoLabel->isVisibleTo(&view));
    QVERIFY(undoLabel->text().contains(QStringLiteral("Concluir")));

    view.findChild<QPushButton*>(QStringLiteral("undoButton"))->click();

    QCOMPARE(backend.undoneIds, QStringList{QStringLiteral("g1")});
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g1")));
    QVERIFY(!undoLabel->isVisibleTo(&view));
}

void tst_BoardView::panelConcluirButtonConcludesSelectedNote()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Painel"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* concluir = view.findChild<QPushButton*>(QStringLiteral("noteDoneButton"));
    QVERIFY(concluir);
    QCOMPARE(concluir->text(), QStringLiteral("Complete"));

    concluir->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    QCOMPARE(backend.doneIds, QStringList{QStringLiteral("g1")});
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g1")));
}

void tst_BoardView::cardCheckboxHitAreaConcludesNote()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Caixa"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    QSignalSpy done(item, &NoteItem::doneRequested);
    QSignalSpy opened(item, &NoteItem::readRequested);

    const QPoint hit = findCheckboxHitPoint(item);
    QVERIFY(!hit.isNull());
    sendMouse(item, QEvent::MouseButtonPress, hit, item->mapToGlobal(hit), Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, hit, item->mapToGlobal(hit), Qt::LeftButton, Qt::NoButton);

    QCOMPARE(done.count(), 1);
    QCOMPARE(opened.count(), 0);
}

void tst_BoardView::cardClickOutsideCheckboxOpensReadView()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Fora"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    QSignalSpy done(item, &NoteItem::doneRequested);
    QSignalSpy selected(item, &NoteItem::readRequested);

    const QPoint outside(item->width() - 10, item->height() - 10);
    sendMouse(item, QEvent::MouseButtonPress, outside, item->mapToGlobal(outside), Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, outside, item->mapToGlobal(outside), Qt::LeftButton, Qt::NoButton);

    QCOMPARE(done.count(), 0);
    QCOMPARE(selected.count(), 1);
}

void tst_BoardView::cardCheckboxShowsHandCursor()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Mao"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);

    const QPoint hit = findCheckboxHitPoint(item);
    QVERIFY(!hit.isNull());
    QCOMPARE(item->cursor().shape(), Qt::PointingHandCursor);

    const QPoint outside(item->width() - 10, item->height() - 10);
    sendMouse(item, QEvent::MouseMove, outside, item->mapToGlobal(outside), Qt::NoButton, Qt::NoButton);
    QCOMPARE(item->cursor().shape(), Qt::OpenHandCursor);
}

void tst_BoardView::queuedCardCheckboxConcludesNote()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1)};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-q1"));
    QVERIFY(item);
    QSignalSpy done(item, &NoteItem::doneRequested);

    const QPoint hit = findCheckboxHitPoint(item);
    QVERIFY(!hit.isNull());
    sendMouse(item, QEvent::MouseButtonPress, hit, item->mapToGlobal(hit), Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, hit, item->mapToGlobal(hit), Qt::LeftButton, Qt::NoButton);

    QCOMPARE(done.count(), 1);
}

void tst_BoardView::agentDoneShowsToastAndAttention()
{
    FakeNotesBackend backend;
    backend.setSnapshot(makeSnapshot());
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Tarefa"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    view.setSnapshot(backend.snapshot());
    QSignalSpy attention(&view, &BoardView::attentionChanged);

    emit backend.noteDone(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Tarefa"),
                          QStringLiteral("w1:p1"));

    auto* toast = view.findChild<QLabel*>(QStringLiteral("agentToast"));
    QVERIFY(!toast->isVisibleTo(&view));
    QCOMPARE(attention.count(), 1);
    QCOMPARE(attention.last().first().toBool(), true);
    QVERIFY(view.hasAttention());

    view.setActive(true);
    QVERIFY(toast->isVisibleTo(&view));
    QCOMPARE(toast->text(), QStringLiteral("worker1 completed: Tarefa"));
    QVERIFY(!view.hasAttention());
    QCOMPARE(attention.last().first().toBool(), false);
}

void tst_BoardView::agentDoneWhileHiddenWaitsForBoard()
{
    FakeNotesBackend backend;
    backend.setSnapshot(makeSnapshot());
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Tarefa"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    view.setSnapshot(backend.snapshot());
    QSignalSpy notice(&view, &BoardView::agentNoteDone);

    emit backend.noteDone(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Tarefa"),
                          QStringLiteral("w1:p1"));

    QCOMPARE(notice.count(), 1);
    QCOMPARE(notice.first().first().toString(), QStringLiteral("worker1 completed: Tarefa"));
    auto* toast = view.findChild<QLabel*>(QStringLiteral("agentToast"));
    QVERIFY(!toast->isVisibleTo(&view));

    view.setActive(true);
    QVERIFY(toast->isVisibleTo(&view));
    QCOMPARE(toast->text(), QStringLiteral("worker1 completed: Tarefa"));
    QTRY_VERIFY_WITH_TIMEOUT(!toast->isVisibleTo(&view), 7000);
}

void tst_BoardView::severalAgentDonesWhileHiddenCountExtras()
{
    FakeNotesBackend backend;
    backend.setSnapshot(makeSnapshot());
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    view.setSnapshot(backend.snapshot());

    emit backend.noteDone(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Primeira"),
                          QStringLiteral("w1:p1"));
    emit backend.noteDone(QStringLiteral("g2"), QStringLiteral("general"), QStringLiteral("Segunda"),
                          QStringLiteral("w1:p1"));
    emit backend.noteDone(QStringLiteral("g3"), QStringLiteral("general"), QStringLiteral("Terceira"),
                          QStringLiteral("w1:p1"));

    view.setActive(true);
    auto* toast = view.findChild<QLabel*>(QStringLiteral("agentToast"));
    QCOMPARE(toast->text(), QStringLiteral("worker1 completed: Terceira (+2)"));
}

void tst_BoardView::tagFilterHidesOtherNotes()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Bug"), {QStringLiteral("bug")}),
                     makeNote(QStringLiteral("g2"), QStringLiteral("general"), QStringLiteral("Feature"),
                              {QStringLiteral("feature")})};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    view.findChild<QToolButton*>(QStringLiteral("tagChip-bug"))->click();

    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g1"))->isHidden());
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g2"))->isHidden());
}

void tst_BoardView::authorChipCyclesFilter()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Minha")),
                     makeNote(QStringLiteral("g2"), QStringLiteral("general"), QStringLiteral("Do agente"), {},
                              QStringLiteral("w1:p1"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    auto* chip = view.findChild<QToolButton*>(QStringLiteral("authorFilter"));
    QVERIFY(chip);

    QCOMPARE(chip->text(), QStringLiteral("author: everyone"));
    QVERIFY(!chip->isChecked());

    chip->click();
    QCOMPARE(chip->text(), QStringLiteral("author: agents"));
    QVERIFY(chip->isChecked());
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g1"))->isHidden());
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g2"))->isHidden());

    chip->click();
    QCOMPARE(chip->text(), QStringLiteral("author: person"));
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g1"))->isHidden());
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g2"))->isHidden());

    chip->click();
    QCOMPARE(chip->text(), QStringLiteral("author: everyone"));
    QVERIFY(!chip->isChecked());
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g1"))->isHidden());
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g2"))->isHidden());
}

void tst_BoardView::unsupportedBackendShowsMessage()
{
    FakeNotesBackend backend;
    backend.setSupportsNotes(false);
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* message = view.findChild<QLabel*>(QStringLiteral("boardUnsupported"));
    QVERIFY(message->isVisibleTo(&view));
    QVERIFY(message->text().contains(QStringLiteral("Belka server")));
    QVERIFY(!view.findChild<QPushButton*>(QStringLiteral("addNote"))->isEnabled());
}

void tst_BoardView::saveScreenshotsWhenRequested()
{
    const QString dir = qEnvironmentVariable("BELKA_BOARD_SHOTS");
    if (dir.isEmpty())
        QSKIP("BELKA_BOARD_SHOTS nao definido");

    FakeNotesBackend backend;
    backend.setSnapshot(makeSnapshot());
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Revisar contrato"),
                              {QStringLiteral("feature")}),
                     makeNote(QStringLiteral("g2"), QStringLiteral("general"), QStringLiteral("Confirmar porta"),
                              {QStringLiteral("bug")}, QStringLiteral("w1:p1")),
                     makeNote(QStringLiteral("g3"), QStringLiteral("general"), QStringLiteral("Ideia do quadro"))};
    backend.notes[1].x = 300;
    backend.notes[1].y = 40;
    backend.notes[1].color = QStringLiteral("yellow");
    backend.notes[2].x = 40;
    backend.notes[2].y = 240;
    backend.notes[2].color = QStringLiteral("green");

    BoardView view;
    view.resize(1280, 760);
    view.show();
    view.setBackend(&backend);
    view.setSnapshot(backend.snapshot());
    view.setActive(true);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    QTest::qWait(50);
    QVERIFY(view.grab().save(dir + QStringLiteral("/77-board-painel.png")));

    view.findChild<NoteItem*>(QStringLiteral("note-g1"))->doneRequested(QStringLiteral("g1"));
    QTest::qWait(50);
    QVERIFY(view.grab().save(dir + QStringLiteral("/77-board-aviso.png")));
}

void tst_BoardView::initTestCase()
{
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
}

void tst_BoardView::wrapsLongTitleAndBodyOnTheCard()
{
    Note note = makeNote(QStringLiteral("long"), QStringLiteral("general"),
                         QStringLiteral("Revisar o contrato de integração entre o servidor de terminais e a IDE, com todos os casos de borda"));
    note.body = QStringLiteral("Primeira linha curta\nSegunda linha bem mais longa, que precisa quebrar em mais de uma linha dentro do cartão\nTerceira\nQuarta");
    NoteItem item(note);
    item.resize(NoteItem::kWidth, NoteItem::kHeight);
    const QImage image = item.grab().toImage();

    int bands = 0;
    bool inBand = false;
    for (int y = 0; y < image.height(); ++y) {
        bool ink = false;
        for (int x = 34; x < 190 && !ink; ++x)
            ink = qGray(image.pixel(x, y)) < 120;
        if (ink && !inBand)
            ++bands;
        inBand = ink;
    }
    QVERIFY2(bands >= 4, qPrintable(QStringLiteral("faixas de tinta: %1").arg(bands)));
}

void tst_BoardView::panelWidthIsClampedAndRemembered()
{
    QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide")).remove(QStringLiteral("board/panelWidth"));
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Painel"))};

    const auto dragHandle = [](QWidget* handle, int dx) {
        const QPoint grip(handle->width() / 2, handle->height() / 2);
        QTest::mousePress(handle, Qt::LeftButton, Qt::NoModifier, grip);
        QTest::mouseMove(handle, grip + QPoint(dx, 0));
        QTest::mouseRelease(handle, Qt::LeftButton, Qt::NoModifier, grip + QPoint(dx, 0));
    };

    int maxWidth = 0;
    {
        BoardView view;
        view.resize(1400, 700);
        view.show();
        view.setBackend(&backend);
        emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
        QWidget* handle = view.findChild<QWidget*>(QStringLiteral("notePanelHandle"));
        QFrame* panel = view.findChild<QFrame*>(QStringLiteral("notePanel"));
        QVERIFY(handle->isVisible());
        QCOMPARE(panel->width(), 340);

        dragHandle(handle, -200);
        QCOMPARE(panel->width(), 540);
        dragHandle(handle, 1000);
        QCOMPARE(panel->width(), 300);
        dragHandle(handle, -1000);
        maxWidth = view.width() * 60 / 100;
        QCOMPARE(panel->width(), maxWidth);
    }
    QCOMPARE(QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide")).value(QStringLiteral("board/panelWidth")).toInt(), maxWidth);

    BoardView reopened;
    reopened.resize(1400, 700);
    reopened.show();
    reopened.setBackend(&backend);
    emit reopened.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    const int reopenedPanel = reopened.findChild<QFrame*>(QStringLiteral("notePanel"))->width();
    QVERIFY2(qAbs(reopenedPanel - maxWidth) <= 2,
             qPrintable(QStringLiteral("painel %1, máximo %2, janela %3").arg(reopenedPanel).arg(maxWidth).arg(reopened.width())));
}

void tst_BoardView::panelBodyGrowsWithWindow()
{
    FakeNotesBackend backend;
    Note note = makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Texto longo"));
    note.body = QStringLiteral("linha de texto longo\n").repeated(80);
    backend.notes = {note};

    BoardView view;
    view.resize(1000, 1000);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));

    auto* body = view.findChild<QPlainTextEdit*>(QStringLiteral("noteBody"));
    auto* done = view.findChild<QPushButton*>(QStringLiteral("noteDoneButton"));
    auto* author = view.findChild<QLabel*>(QStringLiteral("noteAuthor"));
    QVERIFY(body && done && author);
    QTRY_VERIFY(body->height() > 110);
    const int smallHeight = body->height();

    view.resize(1000, 1400);
    QTRY_VERIFY(body->height() > smallHeight + 300);
    QVERIFY(done->isVisibleTo(&view));
    QVERIFY(done->mapTo(&view, QPoint(0, 0)).y() + done->height() <= view.height());
    QVERIFY(done->geometry().top() > author->geometry().bottom());
    QVERIFY(author->mapTo(&view, QPoint(0, 0)).y() > body->mapTo(&view, QPoint(0, 0)).y());

    const QString dir = qEnvironmentVariable("BELKA_BOARD_SHOTS");
    if (!dir.isEmpty())
        QVERIFY(view.grab().save(dir + QStringLiteral("/161-note-body-panel.png")));
}

void tst_BoardView::authorLineShowsRealAuthor()
{
    FakeNotesBackend backend;
    backend.setSnapshot(makeSnapshot());
    Note mine = makeNote(QStringLiteral("mine"), QStringLiteral("general"), QStringLiteral("Pedido"), {},
                         QStringLiteral("user"));
    mine.assignee = QStringLiteral("w1:p1");
    Note fromAgent = makeNote(QStringLiteral("agent"), QStringLiteral("general"), QStringLiteral("Do agente"), {},
                              QStringLiteral("w1:p1"));
    backend.notes = {mine, fromAgent};

    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    view.setSnapshot(backend.snapshot());
    auto* author = view.findChild<QLabel*>(QStringLiteral("noteAuthor"));
    QVERIFY(author);

    emit view.findChild<NoteItem*>(QStringLiteral("note-mine"))->editRequested(QStringLiteral("mine"));
    QCOMPARE(author->text(), QStringLiteral("author: you"));

    emit view.findChild<NoteItem*>(QStringLiteral("note-agent"))->editRequested(QStringLiteral("agent"));
    QCOMPARE(author->text(), QStringLiteral("author: worker1"));
}

void tst_BoardView::organizeLaysOutOverlappedNotesByCreation()
{
    FakeNotesBackend backend;
    Note a = makeNote(QStringLiteral("a"), QStringLiteral("general"), QStringLiteral("A"));
    Note b = makeNote(QStringLiteral("b"), QStringLiteral("general"), QStringLiteral("B"));
    Note c = makeNote(QStringLiteral("c"), QStringLiteral("general"), QStringLiteral("C"));
    a.createdAt = QStringLiteral("2026-12-16T12:00:00Z");
    b.createdAt = QStringLiteral("2026-12-16T10:00:00Z");
    c.createdAt = QStringLiteral("2026-12-16T11:00:00Z");
    for (Note* note : {&a, &b, &c}) {
        note->x = 0;
        note->y = 0;
    }
    backend.notes = {a, b, c};

    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    view.findChild<QPushButton*>(QStringLiteral("organizeNotes"))->click();

    QCOMPARE(backend.moves.size(), 3);
    QCOMPARE(backend.moves.at(0).first, QStringLiteral("b"));
    QCOMPARE(backend.moves.at(1).first, QStringLiteral("c"));
    QCOMPARE(backend.moves.at(2).first, QStringLiteral("a"));

    const QStringList ids{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")};
    for (int i = 0; i < ids.size(); ++i) {
        for (int j = i + 1; j < ids.size(); ++j) {
            const QRect first = view.findChild<NoteItem*>(QStringLiteral("note-%1").arg(ids.at(i)))->geometry();
            const QRect second = view.findChild<NoteItem*>(QStringLiteral("note-%1").arg(ids.at(j)))->geometry();
            QVERIFY(!first.intersects(second));
        }
    }
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-b"))->pos(), QPoint(24, 24));
}

void tst_BoardView::queueStripListsPriorizadosInOrder()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q3"), 3), makeQueued(QStringLiteral("q1"), 1),
                     makeNote(QStringLiteral("i1"), QStringLiteral("general"), QStringLiteral("Ideia")),
                     makeQueued(QStringLiteral("q2"), 2)};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    const int x1 = view.findChild<NoteItem*>(QStringLiteral("note-q1"))->x();
    const int x2 = view.findChild<NoteItem*>(QStringLiteral("note-q2"))->x();
    const int x3 = view.findChild<NoteItem*>(QStringLiteral("note-q3"))->x();
    QVERIFY(x1 < x2 && x2 < x3);
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-q1"))->parentWidget()->objectName(),
             QStringLiteral("queueRow"));
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-i1"))->parentWidget()->objectName(),
             QStringLiteral("boardMural"));

    const QList<QLabel*> counts = view.findChildren<QLabel*>(QStringLiteral("sectionCount"));
    QCOMPARE(counts.size(), 2);
    QCOMPARE(counts.at(0)->text(), QStringLiteral("\u00b7 3 in implementation order"));
    QCOMPARE(counts.at(1)->text(), QStringLiteral("\u00b7 1 loose"));
}

void tst_BoardView::queuedCardsStayStraightAndAligned()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1), makeQueued(QStringLiteral("q2"), 2),
                     makeQueued(QStringLiteral("q3"), 3)};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    const int top = view.findChild<NoteItem*>(QStringLiteral("note-q1"))->y();
    for (const QString& id : {QStringLiteral("q1"), QStringLiteral("q2"), QStringLiteral("q3")}) {
        NoteItem* item = view.findChild<NoteItem*>(QStringLiteral("note-%1").arg(id));
        QVERIFY(item);
        QCOMPARE(item->y(), top);
        const QImage image = item->grab().toImage();
        const QColor paper = noteColorFor(QStringLiteral("blue"));
        QCOMPARE(topEdgeAt(image, 20, paper), topEdgeAt(image, NoteItem::kWidth - 20, paper));
        QVERIFY(topEdgeAt(image, 20, paper) > 0);
    }

    const QString dir = qEnvironmentVariable("BELKA_BOARD_SHOTS");
    if (!dir.isEmpty())
        QVERIFY(view.grab().save(dir + QStringLiteral("/135-faixa-alinhada.png")));
}

void tst_BoardView::emptyQueueStripShowsHint()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("i1"), QStringLiteral("general"), QStringLiteral("Ideia"))};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    QLabel* hint = view.findChild<QLabel*>(QStringLiteral("queueEmpty"));
    QVERIFY(hint);
    QVERIFY(hint->isVisibleTo(&view));
    QCOMPARE(hint->text(), QStringLiteral("Drag a post-it here to prioritize it"));
}

void tst_BoardView::dragIdeaOntoStripEnqueuesAtEnd()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1),
                     makeNote(QStringLiteral("i1"), QStringLiteral("general"), QStringLiteral("Ideia"))};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    QWidget* strip = view.findChild<QScrollArea*>(QStringLiteral("queueScroll"))->viewport();
    const QPoint target = strip->mapToGlobal(QPoint(strip->width() - 120, strip->height() / 2));
    dragNote(view.findChild<NoteItem*>(QStringLiteral("note-i1")), QPoint(60, 60), target);

    QCOMPARE(backend.enqueued, QStringList{QStringLiteral("i1")});
    QCOMPARE(backend.notes.at(1).queuePosition, 2);
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-i1"))->parentWidget()->objectName(),
             QStringLiteral("queueRow"));
}

void tst_BoardView::ideaHoverOverStripShowsSlotAtEnd()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1), makeQueued(QStringLiteral("q2"), 2),
                     makeNote(QStringLiteral("i1"), QStringLiteral("general"), QStringLiteral("Ideia"))};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    NoteItem* idea = view.findChild<NoteItem*>(QStringLiteral("note-i1"));
    QLabel* slot = view.findChild<QLabel*>(QStringLiteral("queueSlot"));
    QVERIFY(!slot->isVisibleTo(&view));

    QWidget* strip = view.findChild<QScrollArea*>(QStringLiteral("queueScroll"))->viewport();
    const QPoint target = strip->mapToGlobal(QPoint(strip->width() - 120, strip->height() / 2));
    const QPoint start = idea->mapToGlobal(QPoint(60, 60));
    sendMouse(idea, QEvent::MouseButtonPress, QPoint(60, 60), start, Qt::LeftButton, Qt::LeftButton);
    sendMouse(idea, QEvent::MouseMove, idea->mapFromGlobal(start + QPoint(12, 12)), start + QPoint(12, 12),
              Qt::NoButton, Qt::LeftButton);
    sendMouse(idea, QEvent::MouseMove, idea->mapFromGlobal(target), target, Qt::NoButton, Qt::LeftButton);

    QVERIFY(slot->isVisibleTo(&view));
    QCOMPARE(slot->text(), QStringLiteral("drop here: 3"));

    sendMouse(idea, QEvent::MouseButtonRelease, idea->mapFromGlobal(target), target, Qt::LeftButton, Qt::NoButton);
    QCOMPARE(backend.enqueued, QStringList{QStringLiteral("i1")});
    QVERIFY(!slot->isVisibleTo(&view));
}

void tst_BoardView::dragInsideStripReordersByDropSlot()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1), makeQueued(QStringLiteral("q2"), 2),
                     makeQueued(QStringLiteral("q3"), 3), makeQueued(QStringLiteral("q4"), 4)};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    NoteItem* first = view.findChild<NoteItem*>(QStringLiteral("note-q1"));
    const int step = NoteItem::kWidth + protocol::kNoteGap;
    const QPoint grab(NoteItem::kWidth / 2, NoteItem::kHeight / 2);
    const QPoint target = first->parentWidget()->mapToGlobal(QPoint(12 + step + NoteItem::kWidth / 2 + 5, grab.y()));
    dragNote(first, grab, target);

    QCOMPARE(backend.reordered.size(), 1);
    QCOMPARE(backend.reordered.at(0).first, QStringLiteral("q1"));
    QCOMPARE(backend.reordered.at(0).second, 3);
    QCOMPARE(backend.notes.at(0).queuePosition, 3);
}

void tst_BoardView::dragOutOfStripDequeuesAtDropPoint()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1), makeQueued(QStringLiteral("q2"), 2)};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    QWidget* mural = view.findChild<QWidget*>(QStringLiteral("boardMural"));
    const QPoint drop = mural->mapToGlobal(QPoint(400, 300));
    NoteItem* item = view.findChild<NoteItem*>(QStringLiteral("note-q1"));
    dragNote(item, QPoint(30, 30), drop);

    QCOMPARE(backend.dequeued.size(), 1);
    QCOMPARE(backend.dequeued.at(0).first, QStringLiteral("q1"));
    QCOMPARE(backend.dequeued.at(0).second, QPoint(370, 270));
    QCOMPARE(backend.notes.at(0).queuePosition, 0);
    QCOMPARE(backend.notes.at(1).queuePosition, 1);
}

void tst_BoardView::tirarDaFilaButtonDequeuesToFreeSpot()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1)};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    emit view.findChild<NoteItem*>(QStringLiteral("note-q1"))->editRequested(QStringLiteral("q1"));
    QLabel* label = view.findChild<QLabel*>(QStringLiteral("queueLabel"));
    QVERIFY(label->isVisibleTo(&view));
    QCOMPARE(label->text(), QStringLiteral("Prioritized: 1"));

    view.findChild<QPushButton*>(QStringLiteral("dequeueNote"))->click();
    QCOMPARE(backend.dequeued.size(), 1);
    QCOMPARE(backend.dequeued.at(0).first, QStringLiteral("q1"));
    QCOMPARE(backend.dequeued.at(0).second, QPoint(protocol::kBoardMargin, protocol::kBoardMargin));
}

void tst_BoardView::organizeLeavesQueuedNotesAlone()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1),
                     makeNote(QStringLiteral("a"), QStringLiteral("general"), QStringLiteral("A")),
                     makeNote(QStringLiteral("b"), QStringLiteral("general"), QStringLiteral("B"))};

    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    view.findChild<QPushButton*>(QStringLiteral("organizeNotes"))->click();

    QCOMPARE(backend.moves.size(), 2);
    for (const auto& move : backend.moves)
        QVERIFY(move.first != QStringLiteral("q1"));
}

void tst_BoardView::ideaDropOnStripShowsCardAtEndBeforeReply()
{
    FakeNotesBackend backend;
    backend.deferQueue = true;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1),
                     makeNote(QStringLiteral("i1"), QStringLiteral("general"), QStringLiteral("Ideia"))};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    QWidget* strip = view.findChild<QScrollArea*>(QStringLiteral("queueScroll"))->viewport();
    const QPoint target = strip->mapToGlobal(QPoint(strip->width() - 120, strip->height() / 2));
    NoteItem* idea = view.findChild<NoteItem*>(QStringLiteral("note-i1"));
    dragNote(idea, QPoint(60, 60), target);

    QCOMPARE(backend.enqueued, QStringList{QStringLiteral("i1")});
    QVERIFY(backend.pendingReplies.size() == 1);
    QCOMPARE(idea->parentWidget()->objectName(), QStringLiteral("queueRow"));
    QCOMPARE(idea->note().queuePosition, 2);
    QCOMPARE(idea->pos().x(), 12 + (NoteItem::kWidth + protocol::kNoteGap));

    backend.flushReplies();
    QCOMPARE(idea->note().queuePosition, 2);
    QCOMPARE(idea->pos().x(), 12 + (NoteItem::kWidth + protocol::kNoteGap));
}

void tst_BoardView::dequeueShowsCardOnMuralBeforeReply()
{
    FakeNotesBackend backend;
    backend.deferQueue = true;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1), makeQueued(QStringLiteral("q2"), 2)};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    QWidget* mural = view.findChild<QWidget*>(QStringLiteral("boardMural"));
    const QPoint drop = mural->mapToGlobal(QPoint(400, 300));
    NoteItem* item = view.findChild<NoteItem*>(QStringLiteral("note-q1"));
    dragNote(item, QPoint(30, 30), drop);

    QCOMPARE(backend.dequeued.size(), 1);
    QCOMPARE(item->parentWidget(), mural);
    QCOMPARE(item->note().queuePosition, 0);
    QCOMPARE(item->note().x, 370);
    QCOMPARE(item->note().y, 270);
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-q2"))->note().queuePosition, 1);

    backend.flushReplies();
    QCOMPARE(item->note().queuePosition, 0);
}

void tst_BoardView::reorderUpdatesNumbersBeforeReply()
{
    FakeNotesBackend backend;
    backend.deferQueue = true;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1), makeQueued(QStringLiteral("q2"), 2),
                     makeQueued(QStringLiteral("q3"), 3), makeQueued(QStringLiteral("q4"), 4)};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    NoteItem* first = view.findChild<NoteItem*>(QStringLiteral("note-q1"));
    const int step = NoteItem::kWidth + protocol::kNoteGap;
    const QPoint grab(NoteItem::kWidth / 2, NoteItem::kHeight / 2);
    const QPoint target = first->parentWidget()->mapToGlobal(QPoint(12 + step + NoteItem::kWidth / 2 + 5, grab.y()));
    dragNote(first, grab, target);

    QCOMPARE(first->note().queuePosition, 3);
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-q2"))->note().queuePosition, 1);
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-q3"))->note().queuePosition, 2);
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-q4"))->note().queuePosition, 4);

    backend.flushReplies();
    QCOMPARE(first->note().queuePosition, 3);
}

void tst_BoardView::queueErrorReloadsBoardAndShowsMessage()
{
    FakeNotesBackend backend;
    backend.failQueue = true;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1),
                     makeNote(QStringLiteral("i1"), QStringLiteral("general"), QStringLiteral("Ideia"))};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);
    QSignalSpy status(&view, &BoardView::statusMessage);
    const int listedBefore = backend.listed.size();

    QWidget* strip = view.findChild<QScrollArea*>(QStringLiteral("queueScroll"))->viewport();
    const QPoint target = strip->mapToGlobal(QPoint(strip->width() - 120, strip->height() / 2));
    dragNote(view.findChild<NoteItem*>(QStringLiteral("note-i1")), QPoint(60, 60), target);

    QCOMPARE(backend.enqueued, QStringList{QStringLiteral("i1")});
    QVERIFY(backend.listed.size() > listedBefore);
    bool messaged = false;
    for (const QList<QVariant>& call : std::as_const(status)) {
        if (call.first().toString() == QStringLiteral("falhou"))
            messaged = true;
    }
    QVERIFY(messaged);
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-i1"))->note().queuePosition, 0);
    QCOMPARE(view.findChild<NoteItem*>(QStringLiteral("note-i1"))->parentWidget()->objectName(),
             QStringLiteral("boardMural"));
}

void tst_BoardView::draggedCardIsNotMovedByBoardReload()
{
    FakeNotesBackend backend;
    backend.notes = {makeQueued(QStringLiteral("q1"), 1),
                     makeNote(QStringLiteral("i1"), QStringLiteral("general"), QStringLiteral("Ideia"))};

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);

    NoteItem* idea = view.findChild<NoteItem*>(QStringLiteral("note-i1"));
    QWidget* strip = view.findChild<QScrollArea*>(QStringLiteral("queueScroll"))->viewport();
    const QPoint target = strip->mapToGlobal(QPoint(strip->width() - 120, strip->height() / 2));
    const QPoint start = idea->mapToGlobal(QPoint(60, 60));
    sendMouse(idea, QEvent::MouseButtonPress, QPoint(60, 60), start, Qt::LeftButton, Qt::LeftButton);
    sendMouse(idea, QEvent::MouseMove, idea->mapFromGlobal(start + QPoint(12, 12)), start + QPoint(12, 12),
              Qt::NoButton, Qt::LeftButton);
    sendMouse(idea, QEvent::MouseMove, idea->mapFromGlobal(target), target, Qt::NoButton, Qt::LeftButton);
    QCOMPARE(idea->parentWidget(), static_cast<QWidget*>(&view));
    const QPoint midDrag = idea->pos();

    view.setSnapshot(backend.snapshot());
    QCOMPARE(idea->parentWidget(), static_cast<QWidget*>(&view));
    QCOMPARE(idea->pos(), midDrag);

    sendMouse(idea, QEvent::MouseButtonRelease, idea->mapFromGlobal(target), target, Qt::LeftButton, Qt::NoButton);
    QCOMPARE(backend.enqueued, QStringList{QStringLiteral("i1")});
}

void tst_BoardView::saveBrief167Shots()
{
    const QString dir = qEnvironmentVariable("BELKA_BOARD_SHOTS");
    if (dir.isEmpty())
        QSKIP("BELKA_BOARD_SHOTS nao definido");

    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Post-it de exemplo")),
                     makeNote(QStringLiteral("g2"), QStringLiteral("general"), QStringLiteral("Outro post-it"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    view.findChild<QLineEdit*>(QStringLiteral("noteTitle"))->setText(QStringLiteral("Post-it de exemplo, revisado"));
    QTest::qWait(1700);
    QCoreApplication::processEvents();
    QVERIFY(view.grab().save(dir + QStringLiteral("/167-painel-alteracoes-salvas.png")));

    emit view.findChild<NoteItem*>(QStringLiteral("note-g2"))->doneRequested(QStringLiteral("g2"));
    QTimer::singleShot(300, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        QCoreApplication::processEvents();
        dialog->grab().save(dir + QStringLiteral("/167-concluidos.png"));
        dialog->accept();
    });
    view.findChild<QPushButton*>(QStringLiteral("doneListButton"))->click();
}

void tst_BoardView::saveBrief145Shot()
{
    const QString dir = qEnvironmentVariable("BELKA_BOARD_SHOTS");
    if (dir.isEmpty())
        QSKIP("BELKA_BOARD_SHOTS nao definido");

    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Post-it aberto"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    QCoreApplication::processEvents();

    QVERIFY(view.grab().save(dir + QStringLiteral("/145-painel-concluir.png")));
}

void tst_BoardView::saveBrief123Shots()
{
    const QString dir = qEnvironmentVariable("BELKA_BOARD_SHOTS");
    if (dir.isEmpty())
        QSKIP("BELKA_BOARD_SHOTS nao definido");

    FakeNotesBackend backend;
    const QStringList colors{QStringLiteral("green"), QStringLiteral("blue"), QStringLiteral("yellow")};
    const QStringList titles{QStringLiteral("Exportar relatório em CSV"), QStringLiteral("Login com e-mail e senha"),
                             QStringLiteral("Paginar a consulta")};
    for (int i = 0; i < titles.size(); ++i) {
        Note note = makeQueued(QStringLiteral("q%1").arg(i + 1), i + 1);
        note.title = titles.at(i);
        note.color = colors.at(i);
        backend.notes.append(note);
    }
    const QStringList ideas{QStringLiteral("Atalhos de teclado"), QStringLiteral("Busca global")};
    for (int i = 0; i < ideas.size(); ++i) {
        Note note = makeNote(QStringLiteral("i%1").arg(i + 1), QStringLiteral("general"), ideas.at(i));
        note.x = protocol::kBoardMargin + i * (NoteItem::kWidth + protocol::kNoteGap);
        note.y = protocol::kBoardMargin + 120;
        backend.notes.append(note);
    }

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);
    view.setActive(true);
    QTest::qWait(50);

    NoteItem* idea = view.findChild<NoteItem*>(QStringLiteral("note-i1"));
    QWidget* strip = view.findChild<QScrollArea*>(QStringLiteral("queueScroll"))->viewport();
    const QPoint target = strip->mapToGlobal(QPoint(strip->width() / 2, strip->height() / 2));
    const QPoint start = idea->mapToGlobal(QPoint(60, 60));
    sendMouse(idea, QEvent::MouseButtonPress, QPoint(60, 60), start, Qt::LeftButton, Qt::LeftButton);
    sendMouse(idea, QEvent::MouseMove, idea->mapFromGlobal(start + QPoint(12, 12)), start + QPoint(12, 12),
              Qt::NoButton, Qt::LeftButton);
    sendMouse(idea, QEvent::MouseMove, idea->mapFromGlobal(target + QPoint(0, 10)), target + QPoint(0, 10),
              Qt::NoButton, Qt::LeftButton);
    QTest::qWait(20);
    QVERIFY(view.grab().save(dir + QStringLiteral("/123-arraste-meio.png")));
    sendMouse(idea, QEvent::MouseButtonRelease, idea->mapFromGlobal(target), target, Qt::LeftButton, Qt::NoButton);

    QTest::qWait(20);
    QVERIFY(view.findChild<QScrollArea*>(QStringLiteral("queueScroll"))->grab().save(dir + QStringLiteral("/123-selo-faixa.png")));
}

void tst_BoardView::saveBrief117Shots()
{
    const QString dir = qEnvironmentVariable("BELKA_BOARD_SHOTS");
    if (dir.isEmpty())
        QSKIP("BELKA_BOARD_SHOTS nao definido");

    FakeNotesBackend backend;
    const QStringList colors{QStringLiteral("green"), QStringLiteral("blue"), QStringLiteral("yellow"),
                             QStringLiteral("pink")};
    const QStringList titles{QStringLiteral("Exportar relatório em CSV"), QStringLiteral("Login com e-mail e senha"),
                             QStringLiteral("Paginar a consulta"), QStringLiteral("Tema claro")};
    for (int i = 0; i < titles.size(); ++i) {
        Note note = makeQueued(QStringLiteral("q%1").arg(i + 1), i + 1);
        note.title = titles.at(i);
        note.color = colors.at(i);
        backend.notes.append(note);
    }
    const QStringList ideas{QStringLiteral("Atalhos de teclado"), QStringLiteral("Notificação no desktop"),
                            QStringLiteral("Busca global")};
    for (int i = 0; i < ideas.size(); ++i) {
        Note note = makeNote(QStringLiteral("i%1").arg(i + 1), QStringLiteral("general"), ideas.at(i));
        note.x = protocol::kBoardMargin + i * (NoteItem::kWidth + protocol::kNoteGap);
        note.y = protocol::kBoardMargin;
        backend.notes.append(note);
    }

    BoardView view;
    view.resize(1200, 800);
    view.show();
    view.setBackend(&backend);
    view.setActive(true);
    QTest::qWait(50);
    QVERIFY(view.grab().save(dir + QStringLiteral("/117-fila.png")));

    backend.notes.erase(std::remove_if(backend.notes.begin(), backend.notes.end(),
                                       [](const Note& note) { return note.queuePosition > 0; }),
                        backend.notes.end());
    BoardView empty;
    empty.resize(1200, 800);
    empty.show();
    empty.setBackend(&backend);
    QTest::qWait(50);
    QVERIFY(empty.grab().save(dir + QStringLiteral("/117-fila-vazia.png")));
}

void tst_BoardView::saveBrief95Shots()
{
    const QString dir = qEnvironmentVariable("BELKA_BOARD_SHOTS");
    if (dir.isEmpty())
        QSKIP("BELKA_BOARD_SHOTS nao definido");

    FakeNotesBackend backend;
    backend.setSnapshot(makeSnapshot());
    Note longNote = makeNote(QStringLiteral("long"), QStringLiteral("general"),
                             QStringLiteral("Revisar o contrato de integração entre o servidor de terminais e a IDE, com todos os casos de borda"));
    longNote.body = QStringLiteral("Primeira linha curta\nSegunda linha bem mais longa, que precisa quebrar em mais de uma linha dentro do cartão\nTerceira linha com detalhes do que falta decidir\nQuarta linha\nQuinta linha que não cabe");
    longNote.x = 40;
    longNote.y = 40;
    Note shortNote = makeNote(QStringLiteral("short"), QStringLiteral("general"), QStringLiteral("Curto"));
    shortNote.x = 300;
    shortNote.y = 40;
    backend.notes = {longNote, shortNote};

    BoardView view;
    view.resize(1600, 900);
    view.show();
    view.setBackend(&backend);
    view.setSnapshot(backend.snapshot());
    view.setActive(true);
    QTest::qWait(50);
    QVERIFY(view.grab().save(dir + QStringLiteral("/95-board.png")));

    emit view.findChild<NoteItem*>(QStringLiteral("note-long"))->editRequested(QStringLiteral("long"));
    QTest::qWait(50);
    QVERIFY(view.grab().save(dir + QStringLiteral("/95-board-painel.png")));

    if (QWidget* handle = view.findChild<QWidget*>(QStringLiteral("notePanelHandle"))) {
        const QPoint grip(handle->width() / 2, handle->height() / 2);
        QTest::mousePress(handle, Qt::LeftButton, Qt::NoModifier, grip);
        QTest::mouseMove(handle, grip + QPoint(-260, 0));
        QTest::mouseRelease(handle, Qt::LeftButton, Qt::NoModifier, grip + QPoint(-260, 0));
        QTest::qWait(50);
        QVERIFY(view.grab().save(dir + QStringLiteral("/95-board-painel-largo.png")));
    }
}

void tst_BoardView::longMarkdownBodyStaysAboveFooter()
{
    constexpr int kInset = 6;
    constexpr int kPadding = 10;
    constexpr int kFooterGap = 4;

    // Tilt is zero only when the hash lands on 15, so the card is straight and rows are exact.
    QString id;
    for (int i = 0; id.isEmpty(); ++i) {
        const QString candidate = QStringLiteral("md%1").arg(i);
        if (qHash(candidate) % 31 == 15)
            id = candidate;
    }

    Note note = makeNote(id, QStringLiteral("general"), QStringLiteral("Rodape"));
    note.tags = {QStringLiteral("tag")};
    note.body = QStringLiteral("**negrito** texto que segue numa linha longa o bastante para quebrar\n\n").repeated(12);
    NoteItem item(note);
    item.resize(NoteItem::kWidth, NoteItem::kHeight);
    const QImage image = item.grab().toImage();

    const int tagHeight = QFontMetrics(theme::uiFont(8)).height();
    const int footerTop = NoteItem::kHeight - kInset - kPadding - tagHeight;

    bool bodyInk = false;
    for (int y = 40; y < footerTop - kFooterGap && !bodyInk; ++y)
        for (int x = 20; x < NoteItem::kWidth - 20 && !bodyInk; ++x)
            bodyInk = qGray(image.pixel(x, y)) < 120;
    QVERIFY(bodyInk);

    for (int y = footerTop - kFooterGap; y < footerTop; ++y) {
        for (int x = 20; x < NoteItem::kWidth - 20; ++x) {
            QVERIFY2(qGray(image.pixel(x, y)) >= 120,
                     qPrintable(QStringLiteral("tinta do corpo invadiu o rodapé na linha %1").arg(y)));
        }
    }
}

void tst_BoardView::linkClickOpensUrlWithoutSelectingNote()
{
    FakeNotesBackend backend;
    Note note = makeNote(QStringLiteral("lk"), QStringLiteral("general"), QStringLiteral("Link"));
    note.body = QStringLiteral("[site](https://example.com)");
    backend.notes = {note};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-lk"));
    QVERIFY(item);
    const QPoint hit = findLinkHitPoint(item);
    QVERIFY(!hit.isNull());

    LinkOpenerGuard opener;
    QSignalSpy selected(item, &NoteItem::readRequested);
    QSignalSpy opened(item, &NoteItem::editRequested);
    QSignalSpy done(item, &NoteItem::doneRequested);
    sendMouse(item, QEvent::MouseButtonPress, hit, item->mapToGlobal(hit), Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, hit, item->mapToGlobal(hit), Qt::LeftButton, Qt::NoButton);

    QCOMPARE(opener.urls.size(), 1);
    QCOMPARE(opener.urls.first().toString(), QStringLiteral("https://example.com"));
    QCOMPARE(done.count(), 0);
    QCOMPARE(selected.count(), 0);
    QCOMPARE(opened.count(), 0);
}

void tst_BoardView::clickOutsideLinkStillSelectsNote()
{
    FakeNotesBackend backend;
    Note note = makeNote(QStringLiteral("lk"), QStringLiteral("general"), QStringLiteral("Link"));
    note.body = QStringLiteral("[site](https://example.com)");
    backend.notes = {note};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-lk"));
    QVERIFY(item);
    LinkOpenerGuard opener;
    QSignalSpy selected(item, &NoteItem::readRequested);

    const QPoint title(150, 20);
    sendMouse(item, QEvent::MouseButtonPress, title, item->mapToGlobal(title), Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, title, item->mapToGlobal(title), Qt::LeftButton, Qt::NoButton);

    QCOMPARE(selected.count(), 1);
    QVERIFY(opener.urls.isEmpty());
}

void tst_BoardView::ctrlClickOnUrlInEditorOpensIt()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("ed"), QStringLiteral("general"), QStringLiteral("Editor"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-ed"))->editRequested(QStringLiteral("ed"));

    auto* body = view.findChild<QPlainTextEdit*>(QStringLiteral("noteBody"));
    QVERIFY(body);
    body->setPlainText(QStringLiteral("veja https://example.com agora"));
    QTextCursor inside(body->document());
    inside.setPosition(12);
    const QPoint spot = body->cursorRect(inside).center();

    LinkOpenerGuard opener;
    QTest::mouseClick(body->viewport(), Qt::LeftButton, Qt::ControlModifier, spot);
    QCOMPARE(opener.urls.size(), 1);
    QCOMPARE(opener.urls.first().toString(), QStringLiteral("https://example.com"));

    QTest::mouseClick(body->viewport(), Qt::LeftButton, Qt::NoModifier, spot);
    QCOMPARE(opener.urls.size(), 1);
}

void tst_BoardView::cardClickOpensReadViewNotPanel()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Leitura"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    const QPoint body(item->width() - 10, item->height() - 10);
    sendMouse(item, QEvent::MouseButtonPress, body, item->mapToGlobal(body), Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, body, item->mapToGlobal(body), Qt::LeftButton, Qt::NoButton);

    QVERIFY(view.findChild<belka::app::NoteReadView*>()->isVisible());
    QVERIFY(!view.findChild<QFrame*>(QStringLiteral("notePanel"))->isVisible());
}

void tst_BoardView::pencilOpensPanelNotReadView()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Lápis"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    const QPoint pencil = findPencilHitPoint(item);
    QVERIFY(!pencil.isNull());
    QSignalSpy read(item, &NoteItem::readRequested);
    QSignalSpy edit(item, &NoteItem::editRequested);
    sendMouse(item, QEvent::MouseButtonPress, pencil, item->mapToGlobal(pencil), Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, pencil, item->mapToGlobal(pencil), Qt::LeftButton, Qt::NoButton);

    QCOMPARE(edit.count(), 1);
    QCOMPARE(read.count(), 0);
    QVERIFY(!view.findChild<belka::app::NoteReadView*>()->isVisible());
    QVERIFY(view.findChild<QFrame*>(QStringLiteral("notePanel"))->isVisible());
}

void tst_BoardView::readViewEditButtonOpensPanel()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Leitura"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->readRequested(QStringLiteral("g1"));

    auto* readView = view.findChild<belka::app::NoteReadView*>();
    QVERIFY(readView->isVisible());
    view.findChild<QPushButton*>(QStringLiteral("noteReadEdit"))->click();

    QVERIFY(!readView->isVisible());
    QVERIFY(view.findChild<QFrame*>(QStringLiteral("notePanel"))->isVisible());
    QCOMPARE(view.findChild<QLineEdit*>(QStringLiteral("noteTitle"))->text(), QStringLiteral("Leitura"));
}

void tst_BoardView::readViewCloses()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Fechar"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->readRequested(QStringLiteral("g1"));
    auto* readView = view.findChild<belka::app::NoteReadView*>();

    QTest::keyClick(readView, Qt::Key_Escape);
    QVERIFY(!readView->isVisible());

    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->readRequested(QStringLiteral("g1"));
    QTest::mouseClick(readView, Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
    QVERIFY(!readView->isVisible());

    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->readRequested(QStringLiteral("g1"));
    view.findChild<QPushButton*>(QStringLiteral("noteReadClose"))->click();
    QVERIFY(!readView->isVisible());
    QVERIFY(!view.findChild<QFrame*>(QStringLiteral("notePanel"))->isVisible());
}

void tst_BoardView::readViewCompleteConcludesNote()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Concluir"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->readRequested(QStringLiteral("g1"));

    view.findChild<QPushButton*>(QStringLiteral("noteReadDone"))->click();

    QCOMPARE(backend.doneIds, QStringList {QStringLiteral("g1")});
    QVERIFY(!view.findChild<belka::app::NoteReadView*>()->isVisible());
}

void tst_BoardView::readViewFollowsServerChanges()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Antes"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->readRequested(QStringLiteral("g1"));
    auto* readView = view.findChild<belka::app::NoteReadView*>();
    QVERIFY(readView->isVisible());

    emit backend.noteChanged(makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Depois")));
    QVERIFY(readView->isVisible());
    QCOMPARE(view.findChild<QLabel*>(QStringLiteral("noteReadTitle"))->text(), QStringLiteral("Depois"));

    emit backend.noteDone(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Depois"), QStringLiteral("t1"));
    QVERIFY(!readView->isVisible());
}

void tst_BoardView::readViewCardHasRoundedCorners()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Um"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->readRequested(QStringLiteral("g1"));
    auto* card = view.findChild<QWidget*>(QStringLiteral("noteReadCard"));
    const QImage image = card->grab().toImage();
    const QColor footer(QStringLiteral("#2B2D30"));
    QCOMPARE(image.pixelColor(image.width() / 2, image.height() - 1), footer);
    QVERIFY(image.pixelColor(0, image.height() - 1) != footer);
    QVERIFY(image.pixelColor(image.width() - 1, image.height() - 1) != footer);
}

void tst_BoardView::readViewStartsAtTopForEachNote()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Um")),
                     makeNote(QStringLiteral("g2"), QStringLiteral("general"), QStringLiteral("Dois"))};
    for (auto& note : backend.notes)
        note.body = QStringLiteral("linha\n\n").repeated(80);
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->readRequested(QStringLiteral("g1"));
    auto* bar = view.findChild<QScrollArea*>(QStringLiteral("noteReadScroll"))->verticalScrollBar();
    QTRY_VERIFY(bar->maximum() > 0);
    bar->setValue(bar->maximum());
    const int scrolled = bar->value();

    emit backend.noteChanged(backend.notes.first());
    QCOMPARE(bar->value(), scrolled);

    view.findChild<QPushButton*>(QStringLiteral("noteReadClose"))->click();
    emit view.findChild<NoteItem*>(QStringLiteral("note-g2"))->readRequested(QStringLiteral("g2"));
    QCOMPARE(bar->value(), 0);
}

void tst_BoardView::doubleClickOnCheckboxConcludesOnce()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("Caixa"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);

    auto* item = view.findChild<NoteItem*>(QStringLiteral("note-g1"));
    QVERIFY(item);
    QSignalSpy done(item, &NoteItem::doneRequested);
    QSignalSpy opened(item, &NoteItem::readRequested);

    const QPoint hit = findCheckboxHitPoint(item);
    QVERIFY(!hit.isNull());
    const QPoint global = item->mapToGlobal(hit);
    sendMouse(item, QEvent::MouseButtonPress, hit, global, Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, hit, global, Qt::LeftButton, Qt::NoButton);
    sendMouse(item, QEvent::MouseButtonDblClick, hit, global, Qt::LeftButton, Qt::LeftButton);
    sendMouse(item, QEvent::MouseButtonRelease, hit, global, Qt::LeftButton, Qt::NoButton);

    QCOMPARE(done.count(), 1);
    QCOMPARE(opened.count(), 0);
}

void tst_BoardView::lockCheckboxShowsLockOnlyAfterReply()
{
    FakeNotesBackend backend;
    backend.holdLock = true;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("segredo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* box = view.findChild<QCheckBox*>(QStringLiteral("noteLocked"));
    QVERIFY(box);
    QVERIFY(!box->isChecked());

    box->click();
    QCOMPARE(backend.lockRequests.size(), 1);
    QCOMPARE(backend.lockRequests.first(), qMakePair(QStringLiteral("g1"), true));
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g1"))->note().locked);

    backend.releaseLock();
    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g1"))->note().locked);
    QVERIFY(box->isChecked());
}

void tst_BoardView::failedLockRestoresCheckboxAndShowsError()
{
    FakeNotesBackend backend;
    backend.failLock = true;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("segredo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* box = view.findChild<QCheckBox*>(QStringLiteral("noteLocked"));
    auto* status = view.findChild<QLabel*>(QStringLiteral("saveStatus"));

    box->click();
    QVERIFY(!box->isChecked());
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g1"))->note().locked);
    QVERIFY(status->isVisibleTo(&view));
    QVERIFY(status->text().contains(QStringLiteral("servidor recusou")));
    QVERIFY(status->property("error").toBool());
}

void tst_BoardView::lockReplyAfterSwitchingNoteLeavesOtherPanel()
{
    FakeNotesBackend backend;
    backend.holdLock = true;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("um")),
                     makeNote(QStringLiteral("g2"), QStringLiteral("general"), QStringLiteral("dois"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* box = view.findChild<QCheckBox*>(QStringLiteral("noteLocked"));
    box->click();

    emit view.findChild<NoteItem*>(QStringLiteral("note-g2"))->editRequested(QStringLiteral("g2"));
    QVERIFY(!box->isChecked());
    backend.releaseLock();

    QVERIFY(view.findChild<NoteItem*>(QStringLiteral("note-g1"))->note().locked);
    QVERIFY(!view.findChild<NoteItem*>(QStringLiteral("note-g2"))->note().locked);
    QVERIFY(!box->isChecked());
}

void tst_BoardView::typedTextGoesInTheLockRequest()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("antigo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    view.findChild<QLineEdit*>(QStringLiteral("noteTitle"))->setText(QStringLiteral("digitado"));

    view.findChild<QCheckBox*>(QStringLiteral("noteLocked"))->click();
    QVERIFY(backend.updatedIds.isEmpty());
    QCOMPARE(backend.lockRequests.size(), 1);
    QCOMPARE(backend.notes.first().title, QStringLiteral("digitado"));
    QVERIFY(backend.notes.first().locked);
}

void tst_BoardView::lockAfterFailedSaveKeepsTypedText()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("antigo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* title = view.findChild<QLineEdit*>(QStringLiteral("noteTitle"));
    backend.failUpdate = true;
    title->setText(QStringLiteral("digitado"));
    emit title->editingFinished();
    QCOMPARE(backend.notes.first().title, QStringLiteral("antigo"));

    view.findChild<QCheckBox*>(QStringLiteral("noteLocked"))->click();
    QCOMPARE(title->text(), QStringLiteral("digitado"));
    QCOMPARE(backend.notes.first().title, QStringLiteral("digitado"));
    QVERIFY(backend.notes.first().locked);
}

void tst_BoardView::failedLockKeepsTypedText()
{
    FakeNotesBackend backend;
    backend.failLock = true;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("antigo"))};
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    auto* title = view.findChild<QLineEdit*>(QStringLiteral("noteTitle"));
    title->setText(QStringLiteral("digitado"));

    auto* box = view.findChild<QCheckBox*>(QStringLiteral("noteLocked"));
    box->click();
    QVERIFY(!box->isChecked());
    QCOMPARE(title->text(), QStringLiteral("digitado"));
    QCOMPARE(backend.notes.first().title, QStringLiteral("antigo"));

    emit title->editingFinished();
    QCOMPARE(backend.notes.first().title, QStringLiteral("digitado"));
}

void tst_BoardView::titleSaveKeepsLockedNoteLocked()
{
    FakeNotesBackend backend;
    backend.notes = {makeNote(QStringLiteral("g1"), QStringLiteral("general"), QStringLiteral("antigo"))};
    backend.notes.first().locked = true;
    BoardView view;
    view.resize(1000, 700);
    view.show();
    view.setBackend(&backend);
    emit view.findChild<NoteItem*>(QStringLiteral("note-g1"))->editRequested(QStringLiteral("g1"));
    QVERIFY(view.findChild<QCheckBox*>(QStringLiteral("noteLocked"))->isChecked());

    view.findChild<QLineEdit*>(QStringLiteral("noteTitle"))->setText(QStringLiteral("novo"));
    QTest::qWait(1900);
    QCOMPARE(backend.updatedIds, QStringList{QStringLiteral("g1")});
    QVERIFY(backend.notes.first().locked);
    QVERIFY(backend.lockRequests.isEmpty());
}

QTEST_MAIN(tst_BoardView)
#include "tst_boardview.moc"
