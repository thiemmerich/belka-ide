#pragma once

#include <QDialog>
#include <QStringList>

#include <memory>

namespace belka::app {

class SpaceConfigDialog : public QDialog {
    Q_OBJECT

public:
    SpaceConfigDialog(const QString& spaceCwd, const QStringList& patterns, QWidget* parent = nullptr);
    ~SpaceConfigDialog() override;

    QStringList patterns() const;
    QString folder() const;

private:
    void validateFolder();
    struct Private;
    std::unique_ptr<Private> d;
};

}
