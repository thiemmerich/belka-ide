#include "icons.h"

#include <QFile>
#include <QIODevice>
#include <QHash>
#include <QPainter>
#include <QSvgRenderer>

static void initBelkaResources()
{
    static bool loaded = false;
    if (!loaded) {
        Q_INIT_RESOURCE(belka);
        loaded = true;
    }
}

namespace belka::app::icons {

namespace {

constexpr qreal kRetina = 2.0;

const char* fileName(Icon which)
{
    switch (which) {
    case Icon::Terminal: return "terminal";
    case Icon::GitCompare: return "git-compare";
    case Icon::Message: return "message";
    case Icon::ChevronDown: return "chevron-down";
    case Icon::Branch: return "branch";
    case Icon::Search: return "search";
    case Icon::ArrowUp: return "arrow-up";
    case Icon::ArrowDown: return "arrow-down";
    case Icon::ArrowLeft: return "arrow-left";
    case Icon::ArrowRight: return "arrow-right";
    case Icon::Check: return "check";
    case Icon::SidebarCollapse: return "sidebar-collapse";
    case Icon::SidebarExpand: return "sidebar-expand";
    case Icon::WindowMinimize: return "window-minimize";
    case Icon::WindowMaximize: return "window-maximize";
    case Icon::WindowRestore: return "window-restore";
    case Icon::WindowClose: return "window-close";
    case Icon::Settings: return "settings";
    case Icon::Trash: return "trash";
    case Icon::Board: return "board";
    case Icon::List: return "list";
    case Icon::Restart: return "restart";
    case Icon::PullRequest: return "pull-request";
    case Icon::Issue: return "issue";
    }
    return "";
}

QByteArray readResource(const QString& path)
{
    initBelkaResources();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QPixmap renderSvg(const QByteArray& svg, int size)
{
    const int pixels = size * static_cast<int>(kRetina);
    QPixmap pixmap(pixels, pixels);
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(kRetina);
    if (svg.isEmpty())
        return pixmap;

    QSvgRenderer renderer(svg);
    QPainter painter(&pixmap);
    renderer.render(&painter, QRectF(0, 0, size, size));
    return pixmap;
}

}

QIcon icon(Icon which, const QColor& color, int size)
{
    static QHash<QString, QIcon> cache;

    const QString name = QString::fromLatin1(fileName(which));
    const QString key = name + QLatin1Char('|') + color.name(QColor::HexArgb) + QLatin1Char('|') + QString::number(size);
    if (const auto found = cache.constFind(key); found != cache.constEnd())
        return *found;

    QByteArray svg = readResource(QStringLiteral(":/belka/icons/") + name + QStringLiteral(".svg"));
    svg.replace("currentColor", color.name(QColor::HexRgb).toUtf8());
    const QIcon result(renderSvg(svg, size));
    cache.insert(key, result);
    return result;
}

QPixmap logoClassico(int size)
{
    return renderSvg(readResource(QStringLiteral(":/belka/icons/logo-classico.svg")), size);
}

QPixmap logoOrbita(int size)
{
    return renderSvg(readResource(QStringLiteral(":/belka/icons/logo-orbita.svg")), size);
}

QIcon appIcon()
{
    QIcon result;
    for (const int size : {16, 24, 32, 48, 64, 128, 256})
        result.addPixmap(logoClassico(size));
    return result;
}

}
