#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QWidget>

class QSvgRenderer;
class QTimer;

namespace belka::backend {
class AgentBackend;
}

namespace belka::app {

class SplashScreen : public QWidget {
    Q_OBJECT

public:
    static constexpr int kWidth = 640;
    static constexpr int kHeight = 400;

    explicit SplashScreen(QWidget* parent = nullptr);

    void bind(backend::AgentBackend* source);
    void setTimeLimitMs(int ms);
    void setMinimumDurationMs(int ms);

    int progress() const { return m_progress; }
    QString status() const { return m_status; }

signals:
    void finished();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void onConnectedChanged(bool connected);
    void onSnapshotChanged();
    void markReady();
    void setProgress(int percent, const QString& status);
    void tryFinish();
    void finish();

    QSvgRenderer* m_logo = nullptr;
    QTimer* m_limit = nullptr;
    QElapsedTimer m_clock;
    QString m_status;
    int m_progress = 0;
    int m_minimumMs = 400;
    bool m_ready = false;
    bool m_finishQueued = false;
    bool m_finished = false;
};

}
