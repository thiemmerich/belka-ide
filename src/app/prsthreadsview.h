#pragma once

#include "protocol/protocol.h"

#include <QString>
#include <QWidget>

#include <memory>

namespace belka::backend {
class AgentBackend;
}

namespace belka::app {

class PrsThreadsView : public QWidget {
    Q_OBJECT

public:
    explicit PrsThreadsView(QWidget* parent = nullptr);
    ~PrsThreadsView() override;

    void setBackend(backend::AgentBackend* agentBackend);
    void setPullRequest(const protocol::PullRequest& pr);

signals:
    void countChanged(int unresolved);
    void openFileRequested(const QString& path, int rightLine);

private:
    struct Private;

    void load();
    void rebuild();
    QWidget* makeBody();
    QWidget* makeFileGroup(const QString& path, const QList<protocol::PullRequestThread>& threads);
    QWidget* makeThreadCard(const protocol::PullRequestThread& thread);
    QString ageText(const QString& isoTime) const;

    std::unique_ptr<Private> d;
};

}
