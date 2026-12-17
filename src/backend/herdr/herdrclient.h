#pragma once

#include "backend/herdr/herdrprotocol.h"

#include <QObject>

#include <memory>

namespace belka::herdr {

class HerdrClient : public QObject {
    Q_OBJECT

public:
    explicit HerdrClient(QObject* parent = nullptr);
    ~HerdrClient() override;

    static QString defaultSocketPath();

    void start(const QString& socketPath = defaultSocketPath());
    void stop();

    bool isConnected() const;
    const model::Snapshot& snapshot() const;

signals:
    void connectedChanged(bool connected);
    void snapshotChanged();
    void agentStatusChanged(const QString& paneId, belka::model::AgentStatus status);
    void errorOccurred(const QString& message);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

}
