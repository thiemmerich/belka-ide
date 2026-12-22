#pragma once

#include "model/modeltypes.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <memory>

class QLabel;

namespace belka::backend {
class AgentBackend;
}

namespace belka::app {

struct IssueComment {
    QString author;
    QString body;
    QString createdAt;
};

struct IssueEntry {
    int number = 0;
    QString title;
    QString author;
    QStringList labels;
    QString createdAt;
    QString url;
    int commentCount = 0;
    QString body;
    QList<IssueComment> comments;
};

class IssuesView : public QWidget {
    Q_OBJECT

public:
    explicit IssuesView(QWidget* parent = nullptr);
    ~IssuesView() override;

    void setBackend(backend::AgentBackend* agentBackend);
    void setSnapshot(const model::Snapshot& snapshot);
    void selectSpace(const QString& workspaceId);
    void setActive(bool active);

signals:
    void statusMessage(const QString& message);

private:
    struct Private;

    void buildUi();
    void resetContents();
    void loadIssues();
    void finishListing();
    void reportListFailure(const QString& cwd, bool missing, const QString& message);
    void showListError(const QString& text);
    void applyIssues(const QList<IssueEntry>& issues);
    void selectIssue(int number);
    void loadDetail(int number);
    void rebuildList();
    void rebuildDetail();
    void updateHeader();
    void updateAges();
    void refreshNoteState();
    void updateNoteButton();
    void createNote();
    QString workspaceCwd() const;
    QString agoText(const QString& isoTime) const;
    QWidget* makeRow(const IssueEntry& issue, bool selected);
    QWidget* makeDetailHead(const IssueEntry& issue);
    QLabel* makeAgo(const QString& isoTime);

    std::unique_ptr<Private> d;
};

}
