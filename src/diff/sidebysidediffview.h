#pragma once

#include "diff/diffdocument.h"

#include <QWidget>

#include <memory>

namespace belka::diff {

class SideBySideDiffView : public QWidget {
    Q_OBJECT

public:
    explicit SideBySideDiffView(QWidget* parent = nullptr);
    ~SideBySideDiffView() override;

    void setDocument(const DiffDocument& document);
    const DiffDocument& document() const;

    int chunkCount() const;
    int currentChunk() const;
    void goToChunk(int index);
    void nextChunk();
    void previousChunk();

    void setLineMarkers(const QList<int>& leftLines, const QList<int>& rightLines);

signals:
    void currentChunkChanged(int index, int count);
    void addCommentRequested(int rightLine);
    void lineMarkerClicked(bool rightSide, int line, QPoint globalPos);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

}
