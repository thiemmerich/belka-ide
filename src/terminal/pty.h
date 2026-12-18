#pragma once

#include <QByteArray>
#include <QObject>
#include <QSize>
#include <QStringList>

#include <memory>

namespace belka::terminal {

// Windows: um pai que ignora Ctrl+C passa o atributo para os filhos; zera-o antes de criar terminais.
void clearInheritedCtrlCIgnore();

class Pty : public QObject {
    Q_OBJECT

public:
    explicit Pty(QObject* parent = nullptr);
    ~Pty() override;

    void setExtraEnvironment(const QStringList& keyValues);
    bool start(const QString& program, const QStringList& arguments, const QString& workingDirectory, QSize cells);
    void write(const QByteArray& data);
    void resize(QSize cells);
    void terminate();

    bool isRunning() const;
    qint64 pid() const;
    qint64 foregroundPid() const;

signals:
    void dataReceived(const QByteArray& data);
    void finished(int exitCode);

private:
    void flushPendingWrite();

    struct Private;
    std::unique_ptr<Private> d;
};

}
