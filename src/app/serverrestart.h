#pragma once

#include "app/messagedialog.h"
#include "backend/herdr/herdrprotocol.h"

#include <QString>

class QWidget;

namespace belka::backend {
class BelkaBackend;
}

namespace belka::app {

struct ServerNotice {
    QString text;
    bool busy = false;
};

struct LiveTerminals {
    int alive = 0;
    int working = 0;
};

ServerNotice serverNotice(bool connected, bool restarting, bool outdated, const QString& serverVersion,
                          const QString& windowVersion);
LiveTerminals liveTerminals(const herdr::Snapshot& snapshot);
QString restartButtonText(int working);
ConfirmRequest restartRequest(const herdr::Snapshot& snapshot, bool outdated, const QString& serverVersion,
                              const QString& windowVersion);
void askRestartServer(QWidget* parent, backend::BelkaBackend* backend);

}
