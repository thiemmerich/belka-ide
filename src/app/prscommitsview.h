#pragma once

#include "git/gittypes.h"
#include "protocol/protocol.h"

#include <QDateTime>
#include <QString>
#include <QWidget>

#include <memory>

namespace belka::app {

class PrsCommitsView : public QWidget {
    Q_OBJECT

public:
    explicit PrsCommitsView(QWidget* parent = nullptr);
    ~PrsCommitsView() override;

    void setSource(const protocol::PullRequest& pr, const QString& worktree, const QString& emptyMessage,
                   const QString& headRef = {});
    int commitCount() const;

signals:
    void countChanged(int count);

private:
    struct Private;

    void showMessage(const QString& html);
    void showCommits(const QList<git::CommitInfo>& commits);
    QString ageText(const QDateTime& when) const;

    std::unique_ptr<Private> d;
};

}
