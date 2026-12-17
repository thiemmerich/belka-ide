#pragma once

#include "backend/herdr/herdrprotocol.h"

#include <QList>
#include <QString>

#include <functional>

namespace belka::backend {

class AgentBackend;

struct ImportAgent {
    QString title;
    QString cwd;
    QString agentSession;
};

struct ImportItem {
    QString herdrWorkspaceId;
    QString name;
    QString folder;
    bool alreadyExists = false;
    QList<ImportAgent> agents;
};

QList<ImportItem> planImport(const model::Snapshot& herdrSnap, const model::Snapshot& belkaSnap);
QString agentKindFor(const ImportAgent& agent);
void runImport(const QList<ImportItem>& selected, AgentBackend* belka,
               std::function<void(int done, int total, QString error)> progress);

}
