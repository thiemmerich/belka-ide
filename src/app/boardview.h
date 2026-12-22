#pragma once

#include "model/modeltypes.h"
#include "protocol/protocol.h"

#include <QSet>
#include <QWidget>

#include <memory>

class QEvent;

#include <optional>

namespace belka::backend {
class AgentBackend;
}

namespace belka::app {

class NoteItem;

class BoardView : public QWidget {
    Q_OBJECT

public:
    explicit BoardView(QWidget* parent = nullptr);
    ~BoardView() override;

    void setBackend(backend::AgentBackend* agentBackend);
    void setSnapshot(const model::Snapshot& snapshot);
    void setAgentsChanged(const model::Snapshot& snapshot, const QSet<QString>& paneIds);
    void selectSpace(const QString& workspaceId);
    void setActive(bool active);
    bool hasAttention() const;

signals:
    void attentionChanged(bool attention);
    void statusMessage(const QString& message);
    void agentNoteDone(const QString& message);
    void worktreeRequested(const QString& path);
    void terminalRequested(const QString& paneId);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Private;

    void buildUi();
    void buildPanel();
    void connectBackend();
    void loadBoard();
    void applyNotes(const QList<protocol::Note>& notes);
    void upsertNote(const protocol::Note& note);
    void removeNote(const QString& noteId);
    const protocol::Note* findNote(const QString& noteId) const;
    void rebuildItems();
    void applyFilters();
    void refreshChips();
    void resizeMural();
    void organizeNotes();
    void updateSelection();
    void updateStatus();
    void updateFooter();
    void setUnsupported(bool unsupported);
    void markAttention();
    void showToast(const QString& text);
    void showUndo(const QString& title);
    void hideUndo();
    int clampedPanelWidth(int width) const;
    void applyPanelWidth();
    QString authorText(const protocol::Note& note) const;
    void openPanel(const QString& noteId, bool focusTitle);
    void closePanel();
    void openReadView(const QString& noteId);
    void refreshReadView();
    void refreshPanel();
    void commitPanel();
    void flushEdits();
    void onPanelEdited();
    void setSaveStatus(const QString& text, bool error = false);
    void saveNote(protocol::Note edited, std::optional<bool> locked = std::nullopt);
    std::optional<protocol::Note> panelNote() const;
    void setTags(const QStringList& tags);
    void setNoteLocked(bool locked);
    void setLinks(const QStringList& links);
    void openLink(const QString& link);
    void addNote();
    void doneNote(const QString& noteId);
    void refreshDone();
    void showDoneList();
    QString doneByText(const protocol::Note& note) const;
    void undoDone();
    void moveNote(const QString& noteId, const QPoint& position);
    void onNoteChanged(const protocol::Note& note);
    void onNoteDone(const QString& noteId, const QString& boardId, const QString& title, const QString& byTerminalId);
    QPoint freePosition() const;
    QString terminalName(const QString& paneId) const;
    QString ownerText(const protocol::Note& note, QColor* dot) const;
    void rebuildBoardBox();
    void layoutQueue();
    void updateSectionCounts();
    void beginItemDrag(const QString& noteId);
    void updateQueueDrag();
    void finishItemDrag(const QString& noteId, const QPoint& position);
    bool handleItemEvent(NoteItem* item, QEvent* event);
    bool pointerOverQueue(const QPoint& pointer) const;
    int queueSlotAt(const QPoint& pointer, const QString& draggedId) const;
    int finalPosition(const protocol::Note& dragged, int slot) const;
    QList<const protocol::Note*> queuedNotes(const QString& excludeId = QString()) const;
    void applyQueueMove(const QString& noteId, int to, const QPoint& spot);
    void queueNote(const QString& noteId);
    void reorderQueued(const QString& noteId, int position);
    void dropFromQueue(const QString& noteId, const QPoint& position);
    void queueReply(bool ok, const QList<protocol::Note>& notes, const QString& error);

    std::unique_ptr<Private> d;
};

}
