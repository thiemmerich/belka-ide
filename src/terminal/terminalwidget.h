#pragma once

#include <QSize>
#include <QStringList>
#include <QUrl>
#include <QWidget>

#include <memory>

class QFocusEvent;
class QInputMethodEvent;
class QMouseEvent;
class QWheelEvent;

namespace belka::terminal {

class TerminalWidget : public QWidget {
    Q_OBJECT

public:
    explicit TerminalWidget(QWidget* parent = nullptr);
    ~TerminalWidget() override;

    bool start(const QString& program, const QStringList& arguments, const QString& workingDirectory = {});
    void terminate();

    QSize gridSize() const;
    QString screenText() const;
    QString selectedText() const;
    int scrollbackLines() const;
    int scrollOffset() const;
    void feed(const QByteArray& bytes);
    void typeText(const QString& text);
    void pressEnter();
    void pressDown();

signals:
    void finished(int exitCode);
    void titleChanged(const QString& title);
    void linkActivated(const QUrl& url);
    void copied(int characters, int lines);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    void copySelection();

    struct Private;
    std::unique_ptr<Private> d;
};

}
