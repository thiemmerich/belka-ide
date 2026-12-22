#pragma once

#include "protocol/protocol.h"

#include <QWidget>

class QKeyEvent;
class QLabel;
class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QScrollArea;

namespace belka::app {

class NoteReadView : public QWidget {
    Q_OBJECT

public:
    explicit NoteReadView(QWidget* parent = nullptr);

    void showNote(const protocol::Note& note);
    void updateNote(const protocol::Note& note);
    QString noteId() const;

signals:
    void editRequested(const QString& noteId);
    void doneRequested(const QString& noteId);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void layoutCard();
    void applyStyleSheet();

    QString m_noteId;
    QWidget* m_card = nullptr;
    QLabel* m_title = nullptr;
    QWidget* m_lock = nullptr;
    QLabel* m_body = nullptr;
    QWidget* m_footer = nullptr;
    QScrollArea* m_scroll = nullptr;
};

}
