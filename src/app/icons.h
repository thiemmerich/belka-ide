#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>

namespace belka::app::icons {

enum class Icon {
    Terminal,
    GitCompare,
    Message,
    ChevronDown,
    Branch,
    Search,
    ArrowUp,
    ArrowDown,
    ArrowLeft,
    ArrowRight,
    Check,
    SidebarCollapse,
    SidebarExpand,
    WindowMinimize,
    WindowMaximize,
    WindowRestore,
    WindowClose,
    Settings,
    Trash,
    Board,
    List,
    Restart,
    PullRequest,
    Issue,
};

QIcon icon(Icon which, const QColor& color, int size = 18);
QPixmap logoClassico(int size);
QPixmap logoOrbita(int size);
QIcon appIcon();

}
