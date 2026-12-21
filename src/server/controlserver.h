#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QLocalServer>
#include <QObject>
#include <QString>

#include <memory>

class QLocalSocket;
class QLockFile;

namespace belka::server {

class ServerState;

struct ClientScope {
    bool identified = false;
    QString terminalId;
    QString spaceId;
};

class ControlServer : public QObject {
    Q_OBJECT

public:
    explicit ControlServer(ServerState* state, QObject* parent = nullptr);
    ~ControlServer() override;

    bool start(const QString& socketPath, QString* errorMessage);

signals:
    void shutdownRequested();

private:
    struct Client {
        QByteArray buffer;
        bool subscribed = false;
        QString kind;
        ClientScope scope;
    };

    void acceptConnection();
    void readFrom(QLocalSocket* socket);
    bool handleLine(QLocalSocket* socket, const QByteArray& line);
    void identify(QLocalSocket* socket, const QJsonValue& id, const QJsonObject& params);
    void discoverPullRequests(QLocalSocket* socket, const QJsonValue& id, const QString& spaceId);
    void pullRequestThreads(QLocalSocket* socket, const QJsonValue& id, const QString& prId);
    bool attachTerminal(QLocalSocket* socket, const QJsonValue& id, const QJsonObject& params);
    void dropClient(QLocalSocket* socket);
    void updateWatching();
    void releaseMcpClient(const Client& client);
    void send(QLocalSocket* socket, const QJsonObject& message);
    void broadcast(const QString& event, const QJsonObject& data);

    ServerState* m_state;
    QLocalServer m_server;
    std::unique_ptr<QLockFile> m_lock;
    QHash<QLocalSocket*, Client> m_clients;
    QHash<QString, int> m_mcpClients;
};

}
