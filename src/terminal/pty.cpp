#include "terminal/pty.h"

#include <QSocketNotifier>

#include <QTimer>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <functional>
#include <map>
#include <optional>
#include <pthread.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace belka::terminal {

namespace {

constexpr std::size_t kReadChunk = 65536;
constexpr int kReapPollMs = 50;
constexpr int kReapMaxPolls = 100;
constexpr int kDestroyWaitMs = 200;
constexpr int kDestroyPollMs = 10;
constexpr int kUnknownExit = -1;

bool drainMaster(int fd, const std::function<void(const QByteArray&)>& onChunk)
{
    std::vector<char> buffer(kReadChunk);
    for (;;) {
        const ssize_t n = ::read(fd, buffer.data(), buffer.size());
        if (n > 0) {
            onChunk(QByteArray(buffer.data(), static_cast<qsizetype>(n)));
            continue;
        }
        if (n == 0) {
            return true;
        }
        if (errno == EINTR) {
            continue;
        }
        return errno != EAGAIN && errno != EWOULDBLOCK;
    }
}

std::vector<QByteArray> childEnvironment(const std::vector<std::pair<QByteArray, QByteArray>>& extra)
{
    std::map<QByteArray, QByteArray> values;
    for (char** entry = environ; entry && *entry; ++entry) {
        const QByteArray keyValue(*entry);
        const qsizetype separator = keyValue.indexOf('=');
        if (separator > 0) {
            values[keyValue.left(separator)] = keyValue.mid(separator + 1);
        }
    }
    for (const char* key : {"APPIMAGE", "APPDIR", "ARGV0", "OWD"}) {
        values.erase(QByteArray(key));
    }
    values["TERM"] = "xterm-256color";
    values["COLORTERM"] = "truecolor";
    for (const auto& [key, value] : extra) {
        values[key] = value;
    }
    std::vector<QByteArray> result;
    result.reserve(values.size());
    for (const auto& [key, value] : values) {
        result.push_back(key + '=' + value);
    }
    return result;
}

void resetSignalsForChild(const sigset_t& mask)
{
    struct sigaction defaultAction {};
    defaultAction.sa_handler = SIG_DFL;
    for (int sig = 1; sig < NSIG; ++sig) {
        if (sig != SIGKILL && sig != SIGSTOP) {
            ::sigaction(sig, &defaultAction, nullptr);
        }
    }
    ::sigprocmask(SIG_SETMASK, &mask, nullptr);
}

std::optional<int> reapNow(pid_t pid)
{
    int status = 0;
    pid_t reaped = 0;
    do {
        reaped = ::waitpid(pid, &status, WNOHANG);
    } while (reaped == -1 && errno == EINTR);
    if (reaped == 0) {
        return std::nullopt;
    }
    if (reaped == -1) {
        return kUnknownExit;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

bool waitBriefly(pid_t pid)
{
    for (int waited = 0; waited < kDestroyWaitMs; waited += kDestroyPollMs) {
        if (reapNow(pid)) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kDestroyPollMs));
    }
    return reapNow(pid).has_value();
}

void reapInBackground(pid_t pid)
{
    std::thread([pid] {
        int status = 0;
        while (::waitpid(pid, &status, 0) == -1 && errno == EINTR) {
        }
    }).detach();
}

}

struct Pty::Private {
    int masterFd = -1;
    pid_t pid = -1;
    QSocketNotifier* notifier = nullptr;
    QSocketNotifier* writer = nullptr;
    QByteArray pendingWrite;
    QTimer* reaper = nullptr;
    int reapPolls = 0;
    bool running = false;
    std::vector<std::pair<QByteArray, QByteArray>> extraEnvironment;
};

Pty::Pty(QObject* parent) : QObject(parent), d(std::make_unique<Private>()) {}

Pty::~Pty()
{
    delete d->notifier;
    d->notifier = nullptr;
    delete d->writer;
    d->writer = nullptr;
    if (d->running) {
        ::kill(-d->pid, SIGKILL);
        ::kill(d->pid, SIGKILL);
    }
    if (d->masterFd >= 0) {
        ::close(d->masterFd);
        d->masterFd = -1;
    }
    if (d->running && !waitBriefly(d->pid)) {
        reapInBackground(d->pid);
    }
}

void Pty::setExtraEnvironment(const QStringList& keyValues)
{
    d->extraEnvironment.clear();
    for (const QString& keyValue : keyValues) {
        const qsizetype separator = keyValue.indexOf(QLatin1Char('='));
        if (separator <= 0) {
            continue;
        }
        d->extraEnvironment.emplace_back(keyValue.left(separator).toLocal8Bit(), keyValue.mid(separator + 1).toLocal8Bit());
    }
}

bool Pty::start(const QString& program, const QStringList& arguments, const QString& workingDirectory, QSize cells)
{
    struct winsize ws {};
    ws.ws_col = static_cast<unsigned short>(cells.width());
    ws.ws_row = static_cast<unsigned short>(cells.height());

    std::vector<QByteArray> argStore;
    argStore.push_back(program.toLocal8Bit());
    for (const QString& argument : arguments) {
        argStore.push_back(argument.toLocal8Bit());
    }
    std::vector<char*> argv;
    argv.reserve(argStore.size() + 1);
    for (QByteArray& argument : argStore) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    const QByteArray cwd = workingDirectory.toLocal8Bit();
    std::vector<QByteArray> envStore = childEnvironment(d->extraEnvironment);
    std::vector<char*> envp;
    envp.reserve(envStore.size() + 1);
    for (QByteArray& entry : envStore) {
        envp.push_back(entry.data());
    }
    envp.push_back(nullptr);

    sigset_t all {};
    sigset_t previous {};
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &previous);
    const pid_t child = forkpty(&d->masterFd, nullptr, nullptr, &ws);
    if (child == 0) {
        resetSignalsForChild(previous);
        if (!cwd.isEmpty()) {
            [[maybe_unused]] const int changed = ::chdir(cwd.constData());
        }
        environ = envp.data();
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    if (child == -1) {
        return false;
    }

    d->pid = child;
    ::fcntl(d->masterFd, F_SETFL, O_NONBLOCK);
    d->notifier = new QSocketNotifier(d->masterFd, QSocketNotifier::Read, this);
    d->running = true;

    connect(d->notifier, &QSocketNotifier::activated, this, [this] {
        const bool closed = drainMaster(d->masterFd, [this](const QByteArray& chunk) { emit dataReceived(chunk); });
        if (!closed) {
            return;
        }
        d->notifier->setEnabled(false);
        d->notifier->deleteLater();
        d->notifier = nullptr;
        if (d->writer) {
            d->writer->setEnabled(false);
            d->writer->deleteLater();
            d->writer = nullptr;
        }
        d->pendingWrite.clear();

        d->reaper = new QTimer(this);
        d->reaper->setInterval(kReapPollMs);
        connect(d->reaper, &QTimer::timeout, this, [this] {
            std::optional<int> code = reapNow(d->pid);
            if (!code && ++d->reapPolls < kReapMaxPolls) {
                return;
            }
            d->reaper->stop();
            d->reaper->deleteLater();
            d->reaper = nullptr;
            if (!code) {
                reapInBackground(d->pid);
                code = kUnknownExit;
            }
            d->running = false;
            ::close(d->masterFd);
            d->masterFd = -1;
            emit finished(*code);
        });
        d->reaper->start();
    });

    return true;
}

void Pty::write(const QByteArray& data)
{
    if (!d->running || d->masterFd < 0 || data.isEmpty()) {
        return;
    }
    const bool idle = d->pendingWrite.isEmpty();
    d->pendingWrite.append(data);
    if (idle) {
        flushPendingWrite();
    }
}

void Pty::flushPendingWrite()
{
    qsizetype offset = 0;
    while (offset < d->pendingWrite.size()) {
        const ssize_t n = ::write(d->masterFd, d->pendingWrite.constData() + offset,
                                  static_cast<std::size_t>(d->pendingWrite.size() - offset));
        if (n > 0) {
            offset += n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && errno == EAGAIN) {
            break;
        } else {
            offset = d->pendingWrite.size();
        }
    }
    d->pendingWrite.remove(0, offset);
    const bool waiting = !d->pendingWrite.isEmpty();
    if (waiting && !d->writer) {
        d->writer = new QSocketNotifier(d->masterFd, QSocketNotifier::Write, this);
        connect(d->writer, &QSocketNotifier::activated, this, [this] { flushPendingWrite(); });
    }
    if (d->writer) {
        d->writer->setEnabled(waiting);
    }
}

void Pty::resize(QSize cells)
{
    if (!d->running) {
        return;
    }
    struct winsize ws {};
    ws.ws_col = static_cast<unsigned short>(cells.width());
    ws.ws_row = static_cast<unsigned short>(cells.height());
    ::ioctl(d->masterFd, TIOCSWINSZ, &ws);
}

void Pty::terminate()
{
    if (d->running) {
        ::kill(d->pid, SIGHUP);
    }
}

bool Pty::isRunning() const { return d->running; }
qint64 Pty::pid() const { return d->pid; }
qint64 Pty::foregroundPid() const
{
    if (!d->running || d->masterFd < 0)
        return -1;
    const pid_t group = tcgetpgrp(d->masterFd);
    return group > 0 ? static_cast<qint64>(group) : -1;
}

void clearInheritedCtrlCIgnore() {}

}
