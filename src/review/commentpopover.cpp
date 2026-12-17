#include "review/commentpopover.h"

#include "theme/theme.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

#include <functional>

namespace belka::review {

struct CommentPopover::Private {
    QLabel* location = nullptr;
    QPlainTextEdit* editor = nullptr;
    QPushButton* cancelButton = nullptr;
    QPushButton* submitButton = nullptr;
    QString file;
    int line = 0;
    QString lineText;
    std::function<void()> submit;
    std::function<void()> cancel;
};

CommentPopover::CommentPopover(QWidget* parent)
    : QFrame(parent, Qt::Popup), d(std::make_unique<Private>())
{
    setObjectName(QStringLiteral("commentPopover"));
    setAttribute(Qt::WA_StyledBackground);
    setFixedWidth(420);
    setStyleSheet(QStringLiteral(
        "QFrame#commentPopover { background: #2B2D30; border: 1px solid %1; }"
        "QLabel { color: #7F8691; background: transparent; }"
        "QPlainTextEdit { background: #1E1F22; color: #BCBEC4; border: 1px solid #3C3E42; }"
        "QPushButton { color: #C8CCD4; background: #3C3F41; border: none; padding: 5px 12px; }"
        "QPushButton#submit { background: %2; color: %3; }"
        "QPushButton#submit:disabled { background: #3C3E42; color: #7F8691; }")
                      .arg(theme::accent().name(), theme::accent().name(), theme::accentText().name()));

    d->location = new QLabel(this);

    d->editor = new QPlainTextEdit(this);
    d->editor->setFixedHeight(110);

    d->cancelButton = new QPushButton(tr("Cancel"), this);
    d->submitButton = new QPushButton(tr("Add to review"), this);
    d->submitButton->setObjectName(QStringLiteral("submit"));

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(d->cancelButton);
    buttons->addWidget(d->submitButton);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->addWidget(d->location);
    layout->addWidget(d->editor);
    layout->addLayout(buttons);

    d->submit = [this] {
        const QString body = text().trimmed();
        if (body.isEmpty())
            return;
        hide();
        emit submitted(d->file, d->line, d->lineText, body);
    };
    d->cancel = [this] {
        hide();
        emit cancelled();
    };

    connect(d->editor, &QPlainTextEdit::textChanged, this, [this] {
        d->submitButton->setEnabled(!text().trimmed().isEmpty());
    });
    connect(d->cancelButton, &QPushButton::clicked, this, d->cancel);
    connect(d->submitButton, &QPushButton::clicked, this, d->submit);

    for (const QKeySequence& sequence : {QKeySequence(Qt::CTRL | Qt::Key_Return), QKeySequence(Qt::CTRL | Qt::Key_Enter)}) {
        auto* shortcut = new QShortcut(sequence, this);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, d->submit);
    }

    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, d->cancel);
}

CommentPopover::~CommentPopover() = default;

void CommentPopover::open(const QString& file, int line, const QString& lineText, const QPoint& globalPos)
{
    d->file = file;
    d->line = line;
    d->lineText = lineText;
    d->location->setText(file + QLatin1Char(':') + QString::number(line + 1));
    d->editor->clear();
    d->submitButton->setEnabled(false);
    move(globalPos);
    show();
    d->editor->setFocus();
}

QString CommentPopover::text() const
{
    return d->editor->toPlainText();
}

void CommentPopover::setText(const QString& text)
{
    d->editor->setPlainText(text);
}

void CommentPopover::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape) {
        d->cancel();
        return;
    }
    QFrame::keyPressEvent(event);
}

}
