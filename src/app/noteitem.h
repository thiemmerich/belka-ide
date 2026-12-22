#pragma once

#include "protocol/protocol.h"

#include <QColor>
#include <QFont>
#include <QPoint>
#include <QRect>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTransform>
#include <QWidget>

#include <memory>

class QEnterEvent;
class QEvent;
class QFocusEvent;
class QPainter;
class QTextDocument;

namespace belka::app {

QStringList noteColorNames();
QColor noteColorFor(const QString& name);
void paintLockIcon(QPainter& painter, const QRectF& rect, const QColor& color);

class NoteItem : public QWidget {
    Q_OBJECT

public:
    static constexpr int kWidth = protocol::kNoteWidth;
    static constexpr int kHeight = protocol::kNoteHeight;

    explicit NoteItem(const protocol::Note& note, QWidget* parent = nullptr);
    ~NoteItem() override;

    const protocol::Note& note() const { return m_note; }
    void setNote(const protocol::Note& note);
    void setOwner(const QString& text, const QColor& dot);
    void setSelected(bool selected);
    bool isDragging() const { return m_dragging; }
    bool pencilHit(const QPoint& pos) const;

signals:
    void readRequested(const QString& noteId);
    void editRequested(const QString& noteId);
    void doneRequested(const QString& noteId);
    void dragStarted(const QString& noteId);
    void dragFinished(const QString& noteId, const QPoint& position);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    int leftShift() const;
    QRect checkRect() const;
    QRect checkHitRect() const;
    QRectF pencilRect() const;
    QPoint clampedTarget(const QPoint& target) const;
    QTransform cardTransform() const;
    QRectF bodyArea() const;
    QTextDocument* bodyDocument();
    QString linkAt(const QPoint& pos);
    void drawBody(QPainter& painter);

    protocol::Note m_note;
    QString m_ownerText;
    QColor m_ownerDot;
    bool m_selected = false;
    bool m_dragging = false;
    bool m_pressedOnBox = false;
    bool m_pressedOnPencil = false;
    bool m_hovered = false;
    bool m_ignoreRelease = false;
    QPoint m_pressGlobal;
    QPoint m_startPos;

    std::unique_ptr<QTextDocument> m_bodyDocument;
    QString m_bodyDocumentText;
    QFont m_bodyDocumentFont;
    qreal m_bodyDocumentWidth = -1;
};

}
