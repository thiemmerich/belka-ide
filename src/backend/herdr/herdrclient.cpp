#include "backend/herdr/herdrclient.h"

#include <QDir>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QTimer>

namespace belka::herdr {

namespace {

constexpr int kStructuralDebounceMs = 250;
constexpr int kRetryDelayMs = 2000;

QList<QJsonObject> takeMessages(QByteArray& buffer)
{
    QList<QJsonObject> messages;
    qsizetype newline = buffer.indexOf('\n');
    while (newline >= 0) {
        const QByteArray line = buffer.left(newline).trimmed();
        buffer.remove(0, newline + 1);
        const QJsonDocument document = QJsonDocument::fromJson(line);
        if (document.isObject()) {
            messages.append(document.object());
        }
        newline = buffer.indexOf('\n');
    }
    return messages;
}

void retire(std::unique_ptr<QLocalSocket>& slot)
{
    if (!slot) {
        return;
    }
    QLocalSocket* old = slot.release();
    QObject::disconnect(old, nullptr, nullptr, nullptr);
    old->abort();
    old->deleteLater();
}

}

struct HerdrClient::Private {
    explicit Private(HerdrClient* owner) : q(owner) {}

    void connectRequest()
    {
        retire(request);
        request = std::make_unique<QLocalSocket>(q);
        requestBuffer.clear();
        QObject::connect(request.get(), &QLocalSocket::connected, q, [this] {
            request->write(encodeRequest(QStringLiteral("snapshot-%1").arg(++requestCounter), QStringLiteral("session.snapshot")));
        });
        QObject::connect(request.get(), &QLocalSocket::readyRead, q, [this] { onRequestReadyRead(); });
        QObject::connect(request.get(), &QLocalSocket::errorOccurred, q, [this] { onRequestClosed(); });
        QObject::connect(request.get(), &QLocalSocket::disconnected, q, [this] { onRequestClosed(); });
        request->connectToServer(socketPath);
    }

    void connectEvents()
    {
        retire(events);
        events = std::make_unique<QLocalSocket>(q);
        eventsBuffer.clear();
        QObject::connect(events.get(), &QLocalSocket::connected, q, [this] { sendSubscribe(); });
        QObject::connect(events.get(), &QLocalSocket::readyRead, q, [this] { onEventsReadyRead(); });
        QObject::connect(events.get(), &QLocalSocket::errorOccurred, q, [this] { onLost(); });
        QObject::connect(events.get(), &QLocalSocket::disconnected, q, [this] { onLost(); });
        events->connectToServer(socketPath);
    }

    void requestSnapshot()
    {
        if (snapshotInFlight) {
            snapshotPending = true;
            return;
        }
        snapshotInFlight = true;
        connectRequest();
    }

    // herdr answers one request per connection and then closes it.
    void onRequestClosed()
    {
        if (snapshotInFlight)
            onLost();
    }

    void sendSubscribe()
    {
        const QString id = QStringLiteral("subscribe-%1").arg(++requestCounter);
        events->write(encodeRequest(id, QStringLiteral("events.subscribe"), makeSubscribeParams(subscribedIds)));
    }

    void syncSubscription()
    {
        const QStringList ids = snapshot.agentPaneIds();
        if (subscribed && ids == subscribedIds) {
            return;
        }
        subscribed = true;
        subscribedIds = ids;
        connectEvents();
    }

    void onRequestReadyRead()
    {
        requestBuffer += request->readAll();
        for (const QJsonObject& response : takeMessages(requestBuffer)) {
            handleSnapshotResponse(response);
            if (!running) {
                return;
            }
        }
    }

    void handleSnapshotResponse(const QJsonObject& response)
    {
        snapshotInFlight = false;
        QString error;
        if (auto parsed = parseSnapshotResponse(response, &error)) {
            snapshot = std::move(*parsed);
            emit q->snapshotChanged();
            if (!running) {
                return;
            }
            if (!connected) {
                connected = true;
                emit q->connectedChanged(true);
                if (!running) {
                    return;
                }
            }
            syncSubscription();
        } else {
            emit q->errorOccurred(error);
            if (!running) {
                return;
            }
        }
        if (snapshotPending) {
            snapshotPending = false;
            requestSnapshot();
        }
    }

    void onEventsReadyRead()
    {
        eventsBuffer += events->readAll();
        for (const QJsonObject& message : takeMessages(eventsBuffer)) {
            if (message.contains(QLatin1String("error"))) {
                emit q->errorOccurred(message.value(QLatin1String("error")).toObject().value(QLatin1String("message")).toString());
            } else {
                handleEvent(message);
            }
            if (!running) {
                return;
            }
        }
    }

    void handleEvent(const QJsonObject& message)
    {
        const Event event = parseEvent(message);
        switch (event.kind) {
        case EventKind::AgentStatusChanged:
            if (model::Agent* agent = snapshot.findAgent(event.paneId)) {
                agent->status = event.status;
                emit q->agentStatusChanged(event.paneId, event.status);
            }
            break;
        case EventKind::Structural:
            structuralDebounce.start();
            break;
        case EventKind::Other:
            break;
        }
    }

    void onLost()
    {
        if (!running) {
            return;
        }
        snapshotInFlight = false;
        snapshotPending = false;
        subscribed = false;
        subscribedIds.clear();
        structuralDebounce.stop();
        retire(request);
        retire(events);
        requestBuffer.clear();
        eventsBuffer.clear();
        retryTimer.start();
        if (connected) {
            connected = false;
            emit q->connectedChanged(false);
        }
    }

    HerdrClient* q;
    QString socketPath;
    std::unique_ptr<QLocalSocket> request;
    std::unique_ptr<QLocalSocket> events;
    QByteArray requestBuffer;
    QByteArray eventsBuffer;
    QTimer structuralDebounce;
    QTimer retryTimer;
    model::Snapshot snapshot;
    QStringList subscribedIds;
    bool subscribed = false;
    bool connected = false;
    bool running = false;
    bool snapshotInFlight = false;
    bool snapshotPending = false;
    int requestCounter = 0;
};

HerdrClient::HerdrClient(QObject* parent) : QObject(parent), d(std::make_unique<Private>(this))
{
    d->structuralDebounce.setSingleShot(true);
    d->structuralDebounce.setInterval(kStructuralDebounceMs);
    d->retryTimer.setSingleShot(true);
    d->retryTimer.setInterval(kRetryDelayMs);
    connect(&d->structuralDebounce, &QTimer::timeout, this, [this] { d->requestSnapshot(); });
    connect(&d->retryTimer, &QTimer::timeout, this, [this] { d->requestSnapshot(); });
}

HerdrClient::~HerdrClient()
{
    stop();
}

QString HerdrClient::defaultSocketPath()
{
    const QString explicitPath = qEnvironmentVariable("HERDR_SOCKET_PATH");
    if (!explicitPath.isEmpty()) {
        return explicitPath;
    }
    const QString session = qEnvironmentVariable("HERDR_SESSION");
    if (!session.isEmpty()) {
        return QDir::homePath() + QStringLiteral("/.config/herdr/sessions/") + session + QStringLiteral("/herdr.sock");
    }
    return QDir::homePath() + QStringLiteral("/.config/herdr/herdr.sock");
}

void HerdrClient::start(const QString& socketPath)
{
    stop();
    d->socketPath = socketPath;
    d->running = true;
    d->requestSnapshot();
}

void HerdrClient::stop()
{
    if (!d->running) {
        return;
    }
    d->running = false;
    d->structuralDebounce.stop();
    d->retryTimer.stop();
    retire(d->request);
    retire(d->events);
    d->requestBuffer.clear();
    d->eventsBuffer.clear();
    d->snapshotInFlight = false;
    d->snapshotPending = false;
    d->subscribed = false;
    d->subscribedIds.clear();
    if (d->connected) {
        d->connected = false;
        emit connectedChanged(false);
    }
}

bool HerdrClient::isConnected() const
{
    return d->connected;
}

const model::Snapshot& HerdrClient::snapshot() const
{
    return d->snapshot;
}

}
