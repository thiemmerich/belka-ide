#pragma once

#include <QFont>
#include <QString>

#include <memory>

class QTextDocument;

namespace belka::app::markdown {

QString toHtml(const QString& text, const QFont& font);
std::unique_ptr<QTextDocument> toDocument(const QString& text, const QFont& font, qreal width);

}
