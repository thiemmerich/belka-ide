#include "app/splashscreen.h"

#include "theme/theme.h"
#include "backend/agentbackend.h"

#include <QCoreApplication>
#include <QFont>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSvgRenderer>
#include <QTimer>

namespace belka::app {

namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 400;
constexpr int kRadius = 10;
constexpr int kBarHeight = 3;
constexpr int kLogoSize = 200;
constexpr int kLogoTop = 30;
constexpr int kStartingPercent = 30;
constexpr int kLoadingPercent = 70;
constexpr int kDonePercent = 100;
constexpr int kDefaultTimeLimitMs = 5000;
constexpr int kDefaultMinimumMs = 400;

const QColor kBackground{0x14, 0x1A, 0x2E};
const QColor kTitle{0xF4, 0xED, 0xE1};
const QColor kProgress{0xF2, 0xC1, 0x4E};

}

SplashScreen::SplashScreen(QWidget* parent)
    : QWidget(parent, Qt::SplashScreen | Qt::FramelessWindowHint)
    , m_logo(new QSvgRenderer(QStringLiteral(":/belka/icons/logo-orbita.svg"), this))
    , m_limit(new QTimer(this))
{
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedSize(kWidth, kHeight);
    move(QGuiApplication::primaryScreen()->availableGeometry().center() - QPoint(kWidth / 2, kHeight / 2));

    m_limit->setSingleShot(true);
    m_limit->setInterval(kDefaultTimeLimitMs);
    connect(m_limit, &QTimer::timeout, this, &SplashScreen::finish);
}

void SplashScreen::bind(backend::AgentBackend* source)
{
    connect(source, &backend::AgentBackend::connectedChanged, this, &SplashScreen::onConnectedChanged);
    connect(source, &backend::AgentBackend::snapshotChanged, this, &SplashScreen::onSnapshotChanged);

    m_clock.start();
    m_limit->start();

    if (source->isConnected()) {
        markReady();
        return;
    }
    setProgress(kStartingPercent, tr("Starting server…"));
}

void SplashScreen::setTimeLimitMs(int ms)
{
    m_limit->setInterval(ms);
}

void SplashScreen::setMinimumDurationMs(int ms)
{
    m_minimumMs = ms;
}

void SplashScreen::onConnectedChanged(bool connected)
{
    if (connected && !m_ready)
        setProgress(kLoadingPercent, tr("Loading spaces…"));
}

void SplashScreen::onSnapshotChanged()
{
    if (!m_ready)
        markReady();
}

void SplashScreen::markReady()
{
    m_ready = true;
    setProgress(kDonePercent, tr("Ready"));
    tryFinish();
}

void SplashScreen::setProgress(int percent, const QString& status)
{
    m_progress = percent;
    m_status = status;
    update();
}

void SplashScreen::tryFinish()
{
    if (m_finished || m_finishQueued)
        return;
    const qint64 remaining = m_minimumMs - m_clock.elapsed();
    if (remaining <= 0) {
        finish();
        return;
    }
    m_finishQueued = true;
    QTimer::singleShot(static_cast<int>(remaining), this, [this] {
        m_finishQueued = false;
        tryFinish();
    });
}

void SplashScreen::finish()
{
    if (m_finished)
        return;
    m_finished = true;
    m_limit->stop();
    hide();
    emit finished();
}

void SplashScreen::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);

    QPainterPath frame;
    frame.addRoundedRect(QRectF(rect()), kRadius, kRadius);
    painter.fillPath(frame, kBackground);
    painter.setClipPath(frame);

    if (m_logo->isValid()) {
        const QRectF logoRect((width() - kLogoSize) / 2.0, kLogoTop, kLogoSize, kLogoSize);
        m_logo->render(&painter, logoRect);
    }

    QFont titleFont = theme::uiFont(18);
    titleFont.setWeight(QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(kTitle);
    painter.drawText(QRect(0, 246, width(), 30), Qt::AlignHCenter | Qt::AlignVCenter,
                     QStringLiteral("Belka IDE"));

    painter.setFont(theme::uiFont(9));
    painter.setPen(theme::statusIdle);
    painter.drawText(QRect(0, 276, width(), 22), Qt::AlignHCenter | Qt::AlignVCenter,
                     tr("Version %1").arg(QCoreApplication::applicationVersion()));
    painter.drawText(QRect(0, 326, width(), 22), Qt::AlignHCenter | Qt::AlignVCenter, m_status);

    painter.fillRect(QRect(0, height() - kBarHeight, width() * m_progress / 100, kBarHeight), kProgress);
}

}
