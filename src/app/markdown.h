#pragma once

#include <QColor>
#include <QFont>
#include <QString>

#include <memory>

class QTextDocument;

namespace belka::app::markdown {

struct Style {
    QColor link;
    QColor codeBackground;
};

QString toHtml(const QString& text, const QFont& font);
std::unique_ptr<QTextDocument> toDocument(const QString& text, const QFont& font, qreal width,
                                          const Style& style = {});

}
