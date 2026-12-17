#include "backend/herdr/herdrimport.h"

#include "backend/agentbackend.h"

#include <QDir>

#include <memory>
#include <utility>

namespace belka::backend {

namespace {

struct ImportRun {
    AgentBackend* belka = nullptr;
    QList<ImportItem> items;
    std::function<void(int, int, QString)> progress;
    int next = 0;
    int finished = 0;
};

QString folderFor(const model::Snapshot& snapshot, const QString& workspaceId)
{
    for (const model::Agent& agent : snapshot.agentsIn(workspaceId)) {
        if (!agent.cwd.isEmpty()) {
            return agent.cwd;
        }
    }
    return QDir::homePath();
}

bool hasSpaceNamed(const model::Snapshot& snapshot, const QString& name)
{
    for (const model::Workspace& workspace : snapshot.workspaces) {
        if (workspace.label == name) {
            return true;
        }
    }
    return false;
}

ImportAgent importAgentFrom(const model::Agent& agent)
{
    return {agent.title, agent.cwd, agent.agentSession};
}

void importNext(const std::shared_ptr<ImportRun>& run);

void reportItem(const std::shared_ptr<ImportRun>& run, const QString& error)
{
    ++run->finished;
    if (run->progress) {
        run->progress(run->finished, run->items.size(), error);
    }
    importNext(run);
}

void createTerminals(const std::shared_ptr<ImportRun>& run, const QString& spaceId, const ImportItem& item,
                     int index, QStringList errors)
{
    if (index >= item.agents.size()) {
        reportItem(run, errors.join(QStringLiteral("; ")));
        return;
    }
    const ImportAgent& agent = item.agents.at(index);
    run->belka->createTerminal(spaceId, agent.title, agent.cwd, agentKindFor(agent),
                               [run, spaceId, item, index, errors](bool ok, const QString&, const QString& error) mutable {
                                   if (!ok) {
                                       errors.append(error);
                                   }
                                   createTerminals(run, spaceId, item, index + 1, errors);
                               });
}

void importNext(const std::shared_ptr<ImportRun>& run)
{
    if (run->next >= run->items.size()) {
        return;
    }
    const ImportItem item = run->items.at(run->next++);
    run->belka->createSpace(item.name, item.folder, [run, item](bool ok, const QString& spaceId, const QString& error) {
        if (!ok) {
            reportItem(run, QStringLiteral("%1: %2").arg(item.name, error));
            return;
        }
        createTerminals(run, spaceId, item, 0, {});
    });
}

}

QList<ImportItem> planImport(const model::Snapshot& herdrSnap, const model::Snapshot& belkaSnap)
{
    QList<ImportItem> items;
    for (const model::Workspace& workspace : herdrSnap.workspaces) {
        ImportItem item;
        item.herdrWorkspaceId = workspace.id;
        item.name = workspace.label;
        item.folder = folderFor(herdrSnap, workspace.id);
        item.alreadyExists = hasSpaceNamed(belkaSnap, workspace.label);
        for (const model::Agent& agent : herdrSnap.agentsIn(workspace.id)) {
            item.agents.append(importAgentFrom(agent));
        }
        items.append(item);
    }
    return items;
}

QString agentKindFor(const ImportAgent& agent)
{
    if (agent.agentSession.isEmpty()) {
        return QStringLiteral("claude");
    }
    return QStringLiteral("claude --resume ") + agent.agentSession;
}

void runImport(const QList<ImportItem>& selected, AgentBackend* belka,
               std::function<void(int done, int total, QString error)> progress)
{
    if (selected.isEmpty() || !belka) {
        return;
    }
    auto run = std::make_shared<ImportRun>();
    run->belka = belka;
    run->items = selected;
    run->progress = std::move(progress);
    importNext(run);
}

}
