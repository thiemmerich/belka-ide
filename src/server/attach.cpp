#include "server/attach.h"

#include "protocol/protocol.h"
#include "protocol/winsecurity.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <cerrno>
#include <cstring>

#ifdef Q_OS_WIN

#include <QEventLoop>
#include <QLocalSocket>
#include <QMetaObject>
#include <QTimer>

#include <windows.h>

#include <thread>

namespace belka::server {

namespace {

constexpr int kConnectTimeoutMs = 5000;
constexpr int kReplyTimeoutMs = 10000;
constexpr int kSizePollMs = 200;
constexpr DWORD kWriteChunk = 1 << 16;

struct ConsoleState {
    HANDLE input = INVALID_HANDLE_VALUE;
    HANDLE output = INVALID_HANDLE_VALUE;
    DWORD inputMode = 0;
    DWORD outputMode = 0;
    UINT inputCodePage = 0;
    UINT outputCodePage = 0;
    bool inputChanged = false;
    bool outputChanged = false;
};

ConsoleState g_console;

void restoreConsole()
{
    if (g_console.inputChanged) {
        SetConsoleMode(g_console.input, g_console.inputMode);
        SetConsoleCP(g_console.inputCodePage);
        g_console.inputChanged = false;
    }
    if (g_console.outputChanged) {
        SetConsoleMode(g_console.output, g_console.outputMode);
        SetConsoleOutputCP(g_console.outputCodePage);
        g_console.outputChanged = false;
    }
}

BOOL WINAPI onConsoleControl(DWORD event)
{
    if ((event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT) && g_console.inputChanged) {
        return TRUE;
    }
    restoreConsole();
    ExitProcess(0);
}

void enterConsoleMode()
{
    SetConsoleCtrlHandler(onConsoleControl, TRUE);
    DWORD mode = 0;
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (GetConsoleMode(input, &mode)) {
        g_console.input = input;
        g_console.inputMode = mode;
        g_console.inputCodePage = GetConsoleCP();
        SetConsoleCP(CP_UTF8);
        SetConsoleMode(input, (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT));
        g_console.inputChanged = true;
    }
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (GetConsoleMode(output, &mode)) {
        g_console.output = output;
        g_console.outputMode = mode;
        g_console.outputCodePage = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        g_console.outputChanged = true;
    }
}

bool connectSocket(QLocalSocket& socket, const QString& path, QString& error)
{
    socket.connectToServer(path);
    if (!socket.waitForConnected(kConnectTimeoutMs)) {
        error = QCoreApplication::translate("CLI", "server does not respond");
        return false;
    }
    if (!protocol::serverOwnedByCurrentUser(socket)) {
        socket.abort();
        error = QCoreApplication::translate("CLI", "belka-server pipe is owned by another user");
        return false;
    }
    return true;
}

bool readLine(QLocalSocket& socket, QByteArray& pending, QByteArray& line)
{
    for (;;) {
        const qsizetype newline = pending.indexOf('\n');
        if (newline >= 0) {
            line = pending.left(newline);
            pending.remove(0, newline + 1);
            return true;
        }
        const bool ready = socket.waitForReadyRead(kReplyTimeoutMs);
        if (!ready && socket.bytesAvailable() == 0) {
            return false;
        }
        pending.append(socket.readAll());
    }
}

bool writeStdout(const QByteArray& data)
{
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    qsizetype offset = 0;
    while (offset < data.size()) {
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(qMin<qsizetype>(data.size() - offset, kWriteChunk));
        if (!WriteFile(output, data.constData() + offset, chunk, &written, nullptr)) {
            return false;
        }
        offset += written;
    }
    return true;
}

bool currentWindowSize(int& cols, int& rows)
{
    CONSOLE_SCREEN_BUFFER_INFO info {};
    if (!GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        return false;
    }
    cols = info.srWindow.Right - info.srWindow.Left + 1;
    rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    return cols > 0 && rows > 0;
}

void sendSize(const QString& socketPath, const QString& terminalId, int cols, int rows)
{
    QLocalSocket socket;
    QString error;
    if (!connectSocket(socket, socketPath, error)) {
        return;
    }
    const QJsonObject params {{QStringLiteral("terminalId"), terminalId},
                              {QStringLiteral("cols"), cols},
                              {QStringLiteral("rows"), rows}};
    socket.write(protocol::encodeLine({{QStringLiteral("id"), 1},
                                       {QStringLiteral("method"), QStringLiteral("terminal.resize")},
                                       {QStringLiteral("params"), params}}));
    QByteArray pending;
    QByteArray line;
    if (socket.waitForBytesWritten(kConnectTimeoutMs)) {
        readLine(socket, pending, line);
    }
    socket.disconnectFromServer();
}

void forwardInput(HANDLE input, QLocalSocket* socket, QEventLoop* loop)
{
    char buffer[4096];
    for (;;) {
        DWORD count = 0;
        if (!ReadFile(input, buffer, sizeof buffer, &count, nullptr) || count == 0) {
            QMetaObject::invokeMethod(qApp, [loop] { loop->quit(); }, Qt::QueuedConnection);
            return;
        }
        const QByteArray bytes(buffer, static_cast<qsizetype>(count));
        QMetaObject::invokeMethod(qApp, [socket, bytes] { socket->write(bytes); }, Qt::QueuedConnection);
    }
}

int printAttachError(const QString& message)
{
    QTextStream(stderr) << message << Qt::endl;
    return 1;
}

}

int runAttach(const QStringList& arguments)
{
    if (arguments.size() != 3) {
        return printAttachError(QCoreApplication::translate("CLI", "usage: belka-server attach <terminalId>"));
    }
    const QString terminalId = arguments.at(2);
    const QString socketPath = protocol::defaultSocketPath();

    QLocalSocket socket;
    QString error;
    if (!connectSocket(socket, socketPath, error)) {
        return printAttachError(error);
    }

    const QJsonObject params {{QStringLiteral("terminalId"), terminalId}};
    socket.write(protocol::encodeLine({{QStringLiteral("id"), 1},
                                       {QStringLiteral("method"), QStringLiteral("terminal.attach")},
                                       {QStringLiteral("params"), params}}));
    QByteArray pending;
    QByteArray line;
    if (!readLine(socket, pending, line)) {
        return printAttachError(QCoreApplication::translate("CLI", "server did not respond"));
    }
    const QJsonObject reply = QJsonDocument::fromJson(line).object();
    if (reply.contains(QStringLiteral("error"))) {
        return printAttachError(
            reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString());
    }

    enterConsoleMode();
    int cols = 0;
    int rows = 0;
    if (currentWindowSize(cols, rows)) {
        sendSize(socketPath, terminalId, cols, rows);
    }
    if (!pending.isEmpty()) {
        writeStdout(pending);
    }

    QEventLoop loop;
    QObject::connect(&socket, &QLocalSocket::readyRead, &socket, [&socket] { writeStdout(socket.readAll()); });
    QObject::connect(&socket, &QLocalSocket::disconnected, &loop, &QEventLoop::quit);

    QTimer sizeTimer;
    QObject::connect(&sizeTimer, &QTimer::timeout, &socket, [&] {
        int newCols = 0;
        int newRows = 0;
        if (currentWindowSize(newCols, newRows) && (newCols != cols || newRows != rows)) {
            cols = newCols;
            rows = newRows;
            sendSize(socketPath, terminalId, cols, rows);
        }
    });
    sizeTimer.start(kSizePollMs);

    std::thread(forwardInput, GetStdHandle(STD_INPUT_HANDLE), &socket, &loop).detach();
    loop.exec();

    restoreConsole();
    return 0;
}

}

#else

#include <csignal>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <termios.h>
#include <unistd.h>

namespace belka::server {

namespace {

constexpr int kPollTimeoutMs = 100;

volatile sig_atomic_t g_rawMode = 0;
volatile sig_atomic_t g_sizeChanged = 0;
termios g_original {};

void restoreTerminal()
{
    if (g_rawMode) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_original);
        g_rawMode = 0;
    }
}

void onTerminalSignal(int signal)
{
    restoreTerminal();
    _exit(128 + signal);
}

void onWindowResize(int)
{
    g_sizeChanged = 1;
}

void installHandler(int signal, void (*handler)(int))
{
    struct sigaction action {};
    action.sa_handler = handler;
    sigemptyset(&action.sa_mask);
    sigaction(signal, &action, nullptr);
}

void installSignals()
{
    std::signal(SIGPIPE, SIG_IGN);
    for (const int signal : {SIGHUP, SIGINT, SIGQUIT, SIGTERM}) {
        installHandler(signal, onTerminalSignal);
    }
    installHandler(SIGWINCH, onWindowResize);
}

int connectTo(const QString& path)
{
    const QByteArray encoded = path.toLocal8Bit();
    sockaddr_un address {};
    if (encoded.size() >= static_cast<qsizetype>(sizeof(address.sun_path))) {
        return -1;
    }
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, encoded.constData(), static_cast<size_t>(encoded.size()));
    if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof address) < 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool writeAll(int fd, const char* data, qsizetype size)
{
    while (size > 0) {
        const ssize_t written = ::write(fd, data, static_cast<size_t>(size));
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        data += written;
        size -= written;
    }
    return true;
}

bool writeAll(int fd, const QByteArray& data)
{
    return writeAll(fd, data.constData(), data.size());
}

bool readLine(int fd, QByteArray& pending, QByteArray& line)
{
    for (;;) {
        const qsizetype newline = pending.indexOf('\n');
        if (newline >= 0) {
            line = pending.left(newline);
            pending.remove(0, newline + 1);
            return true;
        }
        char chunk[1024];
        const ssize_t count = ::read(fd, chunk, sizeof chunk);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        pending.append(chunk, static_cast<qsizetype>(count));
    }
}

bool pump(int from, int to, char* buffer, size_t size)
{
    const ssize_t count = ::read(from, buffer, size);
    if (count < 0) {
        return errno == EINTR;
    }
    return count > 0 && writeAll(to, buffer, count);
}

bool currentWindowSize(int& cols, int& rows)
{
    winsize size {};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != 0 || size.ws_col == 0 || size.ws_row == 0) {
        return false;
    }
    cols = size.ws_col;
    rows = size.ws_row;
    return true;
}

void sendSize(const QString& socketPath, const QString& terminalId, int cols, int rows)
{
    const int fd = connectTo(socketPath);
    if (fd < 0) {
        return;
    }
    const QJsonObject params {{QStringLiteral("terminalId"), terminalId},
                              {QStringLiteral("cols"), cols},
                              {QStringLiteral("rows"), rows}};
    const QByteArray request = protocol::encodeLine({{QStringLiteral("id"), 1},
                                                     {QStringLiteral("method"), QStringLiteral("terminal.resize")},
                                                     {QStringLiteral("params"), params}});
    QByteArray pending;
    QByteArray line;
    if (writeAll(fd, request)) {
        readLine(fd, pending, line);
    }
    ::close(fd);
}

void sendCurrentSize(const QString& socketPath, const QString& terminalId)
{
    int cols = 0;
    int rows = 0;
    if (currentWindowSize(cols, rows)) {
        sendSize(socketPath, terminalId, cols, rows);
    }
}

bool enterRawMode()
{
    if (!isatty(STDIN_FILENO) || tcgetattr(STDIN_FILENO, &g_original) != 0) {
        return false;
    }
    termios raw = g_original;
    cfmakeraw(&raw);
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0) {
        return false;
    }
    g_rawMode = 1;
    return true;
}

void relay(int socketFd, const QString& socketPath, const QString& terminalId)
{
    pollfd descriptors[2] = {{STDIN_FILENO, POLLIN, 0}, {socketFd, POLLIN, 0}};
    char buffer[4096];
    for (;;) {
        if (g_sizeChanged) {
            g_sizeChanged = 0;
            sendCurrentSize(socketPath, terminalId);
        }
        const int ready = ::poll(descriptors, 2, kPollTimeoutMs);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        if (ready == 0) {
            continue;
        }
        if (descriptors[0].revents != 0 && !pump(STDIN_FILENO, socketFd, buffer, sizeof buffer)) {
            return;
        }
        if (descriptors[1].revents != 0 && !pump(socketFd, STDOUT_FILENO, buffer, sizeof buffer)) {
            return;
        }
    }
}

int printAttachError(const QString& message)
{
    QTextStream(stderr) << message << Qt::endl;
    return 1;
}

}

int runAttach(const QStringList& arguments)
{
    if (arguments.size() != 3) {
        return printAttachError(QCoreApplication::translate("CLI", "usage: belka-server attach <terminalId>"));
    }
    const QString terminalId = arguments.at(2);
    const QString socketPath = protocol::defaultSocketPath();

    const int fd = connectTo(socketPath);
    if (fd < 0) {
        return printAttachError(QCoreApplication::translate("CLI", "server does not respond"));
    }

    const QJsonObject params {{QStringLiteral("terminalId"), terminalId}};
    const QByteArray request = protocol::encodeLine({{QStringLiteral("id"), 1},
                                                     {QStringLiteral("method"), QStringLiteral("terminal.attach")},
                                                     {QStringLiteral("params"), params}});
    QByteArray pending;
    QByteArray line;
    if (!writeAll(fd, request) || !readLine(fd, pending, line)) {
        ::close(fd);
        return printAttachError(QCoreApplication::translate("CLI", "server did not respond"));
    }
    const QJsonObject reply = QJsonDocument::fromJson(line).object();
    if (reply.contains(QStringLiteral("error"))) {
        ::close(fd);
        return printAttachError(
            reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString());
    }

    installSignals();
    enterRawMode();
    sendCurrentSize(socketPath, terminalId);
    if (!pending.isEmpty()) {
        writeAll(STDOUT_FILENO, pending);
    }
    relay(fd, socketPath, terminalId);
    restoreTerminal();
    ::close(fd);
    return 0;
}

}

#endif
