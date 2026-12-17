#pragma once

#include "backend/herdr/herdrimport.h"

#include <QDialog>
#include <QList>
#include <QStringList>

class QCheckBox;
class QLabel;
class QProgressBar;
class QPushButton;

namespace belka::app {

class ImportDialog : public QDialog {
    Q_OBJECT

public:
    ImportDialog(const herdr::Snapshot& herdrSnap, backend::AgentBackend* belka, QWidget* parent = nullptr);

private:
    void startImport();
    void handleProgress(int done, int total, const QString& error);
    void showSummary(int total);

    backend::AgentBackend* m_belka = nullptr;
    QList<backend::ImportItem> m_items;
    QList<QCheckBox*> m_boxes;
    QStringList m_errors;
    QLabel* m_summary = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton* m_importButton = nullptr;
    QPushButton* m_closeButton = nullptr;
};

}
