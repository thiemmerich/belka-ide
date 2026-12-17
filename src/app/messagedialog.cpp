#include "app/messagedialog.h"

#include "app/dialogframe.h"
#include "theme/theme.h"
#include <QCoreApplication>

#include <QColor>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <memory>

namespace belka::app {

namespace {

constexpr int kDetailMaximumHeight = 200;

QColor toneColor(DialogTone tone)
{
    switch (tone) {
    case DialogTone::Danger:
        return QColor(0xE0, 0x6C, 0x6C);
    case DialogTone::Warning:
        return theme::statusBlocked;
    case DialogTone::Neutral:
        break;
    }
    return {};
}

QFrame* toneStripe(const QColor& color)
{
    auto* stripe = new QFrame;
    stripe->setFixedWidth(4);
    stripe->setStyleSheet(QStringLiteral("background: %1; border-radius: 2px;").arg(color.name()));
    return stripe;
}

QLabel* wrappedLabel(const QString& text)
{
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    return label;
}

QWidget* rowWidget(const ConfirmRow& row)
{
    auto* line = new QWidget;
    auto* layout = new QHBoxLayout(line);
    layout->setContentsMargins(10, 4, 10, 4);
    layout->setSpacing(8);

    auto* dot = new QLabel(QStringLiteral("\u25CF"));
    dot->setStyleSheet(QStringLiteral("color: %1;").arg(row.color.name()));
    layout->addWidget(dot);

    auto* name = new QLabel(row.label);
    name->setTextFormat(Qt::PlainText);
    layout->addWidget(name, 1);

    auto* status = new QLabel(row.status);
    status->setStyleSheet(row.highlighted ? QStringLiteral("color: #8FB2F7;")
                                          : QStringLiteral("color: #7F8691; font-size: 12px;"));
    layout->addWidget(status);
    return line;
}

QWidget* rowsBox(const QList<ConfirmRow>& rows)
{
    auto* box = new QFrame;
    box->setObjectName(QStringLiteral("confirmRows"));
    box->setStyleSheet(QStringLiteral("QFrame#confirmRows { background: #232528; border: 1px solid #393B40;"
                                      " border-radius: 6px; }"));
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 4, 0, 4);
    layout->setSpacing(0);
    for (const ConfirmRow& row : rows) {
        layout->addWidget(rowWidget(row));
    }
    return box;
}

}

QDialog* makeConfirmDialog(QWidget* parent, const ConfirmRequest& request)
{
    auto* dialog = new QDialog(parent);
    dialog->setWindowTitle(request.title);

    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(12);

    auto* body = new QHBoxLayout;
    body->setSpacing(12);
    if (const QColor color = toneColor(request.tone); color.isValid())
        body->addWidget(toneStripe(color));
    auto* texts = new QVBoxLayout;
    texts->setSpacing(6);
    texts->addWidget(wrappedLabel(request.text));
    if (!request.informative.isEmpty()) {
        auto* informative = wrappedLabel(request.informative);
        informative->setProperty("dim", true);
        texts->addWidget(informative);
    }
    if (!request.listHeading.isEmpty())
        texts->addWidget(wrappedLabel(request.listHeading));
    if (!request.rows.isEmpty())
        texts->addWidget(rowsBox(request.rows));
    if (!request.footnote.isEmpty()) {
        auto* footnote = wrappedLabel(request.footnote);
        footnote->setProperty("dim", true);
        texts->addWidget(footnote);
    }
    body->addLayout(texts, 1);
    layout->addLayout(body);

    if (!request.detail.isEmpty()) {
        auto* detail = new QPlainTextEdit(request.detail);
        detail->setReadOnly(true);
        detail->setFont(theme::monoFont(9));
        detail->setMaximumHeight(kDetailMaximumHeight);
        layout->addWidget(detail);
    }

    const bool hasCancel = !request.cancelText.isEmpty();
    const bool cancelIsDefault = hasCancel && request.tone != DialogTone::Neutral;

    auto* footer = new QHBoxLayout;
    footer->setSpacing(8);
    footer->addStretch(1);
    auto* confirm = new QPushButton(request.confirmText, dialog);
    if (request.tone == DialogTone::Danger)
        confirm->setProperty("tone", QStringLiteral("danger"));
    else
        confirm->setObjectName(QStringLiteral("primary"));
    confirm->setDefault(!cancelIsDefault);
    QObject::connect(confirm, &QPushButton::clicked, dialog, &QDialog::accept);
    if (hasCancel) {
        auto* cancel = new QPushButton(request.cancelText, dialog);
        cancel->setDefault(cancelIsDefault);
        QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
        footer->addWidget(cancel);
    }
    footer->addWidget(confirm);
    layout->addLayout(footer);

    applyDialogFrame(dialog, DialogSizing::Content);
    return dialog;
}

bool askConfirmation(QWidget* parent, const ConfirmRequest& request)
{
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(parent, request));
    return dialog->exec() == QDialog::Accepted;
}

void showNotice(QWidget* parent, const QString& title, const QString& text, DialogTone tone)
{
    ConfirmRequest request;
    request.title = title;
    request.text = text;
    request.confirmText = QCoreApplication::translate("MessageDialog", "Close");
    request.cancelText.clear();
    request.tone = tone;
    std::unique_ptr<QDialog> dialog(makeConfirmDialog(parent, request));
    dialog->exec();
}

}
