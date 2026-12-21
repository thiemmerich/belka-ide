#pragma once

#include "protocol/protocol.h"

#include <QList>
#include <QString>
#include <QWidget>

#include <memory>

namespace belka::app {

class PrsFilesView : public QWidget {
    Q_OBJECT

public:
    struct Candidate {
        QString path;
        QString agentName;
    };

    explicit PrsFilesView(QWidget* parent = nullptr);
    ~PrsFilesView() override;

    void setPullRequest(const protocol::PullRequest& pr, const QList<Candidate>& candidates);

    int fileCount() const;
    QString bandText() const;
    QString messageText() const;
    QString currentPath() const;
    bool showingDiff() const;

signals:
    void changesLoaded(int count);

private:
    struct Private;

    void showScan();
    void showFileResult();
    void showFile(int index);
    void showFileStep(int step);
    void showDiffMessage(const QString& text);
    void rebuildList();
    void updateRowSelection();
    void updateToolbar();
    void setUnified(bool unified);
    void stepChunk(int step);
    void goToChunk(int index);
    int activeChunkCount() const;
    int activeChunk() const;

    std::unique_ptr<Private> d;
};

}
