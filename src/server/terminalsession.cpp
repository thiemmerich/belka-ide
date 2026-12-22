#include "server/terminalsession.h"

#include <QLocalSocket>
#include <QRegularExpression>

#include <utility>

namespace belka::server {

namespace {

constexpr int kObserveIntervalMs = 500;
constexpr int kExitSettleMs = 150;
constexpr qint64 kReportWindowMs = 30000;
constexpr int kRawTailBytes = 64 * 1024;
constexpr int kTypeDelayMs = 300;

QStringList plainLines(const QByteArray& raw)
{
    static const QRegularExpression escapes(
        QStringLiteral("\x1B\\[[0-?]*[ -/]*[@-~]|\x1B\\][^\x07\x1B]*(\x07|\x1B\\\\)|\x1B[@-Z\\\\-_]"));
    QString text = QString::fromUtf8(raw);
    text.remove(escapes);
    text.remove(QLatin1Char('\r'));
    return text.split(QLatin1Char('\n'));
}

}

TerminalSession::TerminalSession(QObject* parent)
    : QObject(parent), m_pty(std::make_unique<terminal::Pty>()), m_screen(QSize(80, 24))
{
    connect(m_pty.get(), &terminal::Pty::dataReceived, this, &TerminalSession::handleOutput);
    connect(m_pty.get(), &terminal::Pty::finished, this, &TerminalSession::handleExit);
    m_timer.setInterval(kObserveIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, [this] { observe(QDateTime::currentDateTime()); });
    m_inputTimer.setSingleShot(true);
    connect(&m_inputTimer, &QTimer::timeout, this, &TerminalSession::flushPendingInput);
}

TerminalSession::~TerminalSession() = default;

bool TerminalSession::start(const QStringList& command, const QString& workingDirectory, QSize cells,
                            const QStringList& environment)
{
    if (command.isEmpty()) {
        return false;
    }
    m_pty->setExtraEnvironment(environment);
    if (!m_pty->start(command.first(), command.mid(1), workingDirectory, cells)) {
        return false;
    }
    m_screen.resize(cells);
    m_timer.start();
    return true;
}

void TerminalSession::attach(QLocalSocket* socket, const QByteArray& pending)
{
    socket->setParent(this);
    m_clients.append(socket);
    connect(socket, &QLocalSocket::readyRead, this, [this, socket] { m_pty->write(socket->readAll()); });
    connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
        m_clients.removeOne(socket);
        socket->deleteLater();
    });
    const QByteArray redrawBytes = m_screen.redraw();
    if (!redrawBytes.isEmpty()) {
        socket->write(redrawBytes);
    }
    if (!pending.isEmpty()) {
        m_pty->write(pending);
    }
}

void TerminalSession::write(const QByteArray& data)
{
    m_pty->write(data);
}

void TerminalSession::resize(QSize cells)
{
    m_screen.resize(cells);
    m_pty->resize(cells);
    const QByteArray repaint = m_screen.redraw(0);
    for (QLocalSocket* client : std::as_const(m_clients)) {
        client->write(repaint);
    }
}

void TerminalSession::terminate()
{
    m_pty->terminate();
}

void TerminalSession::typeWhenReady(const QByteArray& input)
{
    if (input.isEmpty()) {
        return;
    }
    m_pendingInput = input;
    m_inputTimer.start(kTypeDelayMs);
}

bool TerminalSession::hasPendingInput() const
{
    return !m_pendingInput.isEmpty();
}

void TerminalSession::flushPendingInput()
{
    m_inputTimer.stop();
    if (m_pendingInput.isEmpty()) {
        return;
    }
    const QByteArray input = std::exchange(m_pendingInput, {});
    if (isRunning()) {
        m_pty->write(input);
    }
}

void TerminalSession::report(protocol::Status status, const QDateTime& now)
{
    m_reportedStatus = status;
    m_reportedAt = now;
    m_tracker.report(status, now);
    observe(now);
}

bool TerminalSession::isRunning() const
{
    return m_pty->isRunning();
}

QString TerminalSession::readText(int lines) const
{
    QStringList screen = m_screen.lines();
    if (screen.isEmpty()) {
        screen = plainLines(m_rawTail);
    }
    const int first = qMax(0, static_cast<int>(screen.size()) - lines);
    return screen.mid(first).join(QLatin1Char('\n'));
}

QString TerminalSession::agent() const
{
    return m_agent;
}

protocol::Status TerminalSession::status() const
{
    return m_status;
}

QString TerminalSession::foregroundProcess() const
{
    return foregroundProcessName(m_pty->foregroundPid());
}

bool TerminalSession::shellInForeground() const
{
    return isRunning() && m_pty->foregroundPid() == m_pty->pid();
}

QString TerminalSession::foregroundCwd() const
{
    return m_foregroundCwd;
}

void TerminalSession::handleOutput(const QByteArray& chunk)
{
    m_screen.feed(chunk);
    m_rawTail.append(chunk);
    if (m_rawTail.size() > kRawTailBytes) {
        m_rawTail.remove(0, m_rawTail.size() - kRawTailBytes);
    }
    for (QLocalSocket* client : std::as_const(m_clients)) {
        client->write(chunk);
    }
    const QByteArray answer = m_screen.takeOutputToPty();
    if (!answer.isEmpty()) {
        m_pty->write(answer);
    }
    if (!m_pendingInput.isEmpty()) {
        flushPendingInput();
    }
}

void TerminalSession::handleExit(int exitCode)
{
    m_timer.stop();
    m_inputTimer.stop();
    m_pendingInput.clear();
    QTimer::singleShot(kExitSettleMs, this, [this, exitCode] {
        observe(QDateTime::currentDateTime());
        emit exited(exitCode);
    });
}

void TerminalSession::observe(const QDateTime& now)
{
    const QString process = foregroundProcessName(m_pty->foregroundPid());
    const AgentTracker::Update update = m_tracker.observe(process, m_screen.lines(), now);

    QString agent = update.agent;
    protocol::Status status = update.status;
    QString blockedReason = update.blockedReason;
    if (blockedReason.isEmpty() && m_reportedAt.isValid() && m_reportedAt.msecsTo(now) < kReportWindowMs) {
        status = m_reportedStatus;
        if (agent.isEmpty()) {
            agent = QStringLiteral("claude");
        }
    }
    if (agent.isEmpty()) {
        status = protocol::Status::Unknown;
    }
    if (status != protocol::Status::Blocked) {
        blockedReason.clear();
    }
    if (agent != m_agent || status != m_status || blockedReason != m_blockedReason) {
        m_agent = agent;
        m_status = status;
        m_blockedReason = blockedReason;
        emit statusChanged(agent, status, blockedReason);
    }

    const QString title = m_screen.title();
    if (title != m_title) {
        m_title = title;
        emit titleChanged(title);
    }

    const QString cwd = server::foregroundCwd(m_pty->foregroundPid());
    if (cwd != m_foregroundCwd) {
        m_foregroundCwd = cwd;
        emit foregroundCwdChanged(cwd);
    }
}

}
