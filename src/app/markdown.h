#pragma once

#include <QColor>
#include <QFont>
#include <QString>
#include <QUrl>

#include <functional>
#include <memory>

class QTextDocument;

namespace belka::app::markdown {

struct Style {
    QColor link;
    QColor codeBackground;
};

using LinkOpener = std::function<void(const QUrl&)>;

QString toHtml(const QString& text, const QFont& font, const Style& style = {});
std::unique_ptr<QTextDocument> toDocument(const QString& text, const QFont& font, qreal width,
                                          const Style& style = {});

// Abre só http e https; uma função vazia (padrão) usa o navegador do sistema.
void setLinkOpener(LinkOpener opener);
bool openLink(const QUrl& url);

}
