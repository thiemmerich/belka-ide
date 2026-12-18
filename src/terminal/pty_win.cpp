#include "terminal/pty.h"

#include <QMetaObject>
#include <QProcessEnvironment>
#include <QStringList>
#include <QWinEventNotifier>

#include <algorithm>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

namespace belka::terminal {

namespace {

constexpr DWORD kReadChunk = 65536;
constexpr std::size_t kWriteChunk = 1 << 20;

class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE handle) : m_handle(handle) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    HANDLE get() const { return m_handle; }
    HANDLE* put()
    {
        reset();
        return &m_handle;
    }
    HANDLE release()
    {
        HANDLE handle = m_handle;
        m_handle = nullptr;
        return handle;
    }
    void reset()
    {
        if (m_handle) {
            CloseHandle(m_handle);
        }
        m_handle = nullptr;
    }

private:
    HANDLE m_handle = nullptr;
};

using OwnerTask = std::function<void(Pty*)>;

struct Channel {
    std::mutex mutex;
    std::condition_variable writeReady;
    Pty* owner = nullptr;
    QByteArray pending;
    bool closed = false;
};

void postToOwner(const std::shared_ptr<Channel>& channel, const OwnerTask& task)
{
    std::lock_guard lock(channel->mutex);
    if (Pty* owner = channel->owner) {
        QMetaObject::invokeMethod(owner, [owner, task] { task(owner); }, Qt::QueuedConnection);
    }
}

bool writeAll(HANDLE handle, const QByteArray& data)
{
    qsizetype offset = 0;
    while (offset < data.size()) {
        const auto chunk = static_cast<DWORD>(std::min<qsizetype>(data.size() - offset, kWriteChunk));
        DWORD written = 0;
        if (!WriteFile(handle, data.constData() + offset, chunk, &written, nullptr) || written == 0) {
            return false;
        }
        offset += written;
    }
    return true;
}

void readOutput(std::shared_ptr<Channel> channel, HANDLE output)
{
    Handle guard(output);
    std::vector<char> buffer(kReadChunk);
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(output, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) || read == 0) {
            return;
        }
        const QByteArray chunk(buffer.data(), static_cast<qsizetype>(read));
        postToOwner(channel, [chunk](Pty* owner) { emit owner->dataReceived(chunk); });
    }
}

void writeInput(std::shared_ptr<Channel> channel, HANDLE input)
{
    Handle guard(input);
    for (;;) {
        QByteArray chunk;
        {
            std::unique_lock lock(channel->mutex);
            channel->writeReady.wait(lock, [&] { return channel->closed || !channel->pending.isEmpty(); });
            if (channel->closed) {
                return;
            }
            chunk = std::move(channel->pending);
            channel->pending.clear();
        }
        if (!writeAll(input, chunk)) {
            std::lock_guard lock(channel->mutex);
            channel->closed = true;
            channel->pending.clear();
            return;
        }
    }
}

std::wstring quoteArgument(const std::wstring& argument)
{
    if (!argument.empty() && argument.find_first_of(L" \t\"") == std::wstring::npos) {
        return argument;
    }
    std::wstring quoted = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
            continue;
        }
        if (character == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
        } else {
            quoted.append(backslashes, L'\\');
        }
        quoted.push_back(character);
        backslashes = 0;
    }
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

std::vector<wchar_t> environmentBlock(const QStringList& extra)
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const char* key : {"APPIMAGE", "APPDIR", "ARGV0", "OWD"}) {
        environment.remove(QString::fromLatin1(key));
    }
    environment.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    environment.insert(QStringLiteral("COLORTERM"), QStringLiteral("truecolor"));
    for (const QString& keyValue : extra) {
        const qsizetype separator = keyValue.indexOf(QLatin1Char('='));
        if (separator > 0) {
            environment.insert(keyValue.left(separator), keyValue.mid(separator + 1));
        }
    }
    QStringList entries = environment.toStringList();
    entries.sort(Qt::CaseInsensitive);
    std::vector<wchar_t> block;
    for (const QString& entry : entries) {
        const std::wstring wide = entry.toStdWString();
        block.insert(block.end(), wide.begin(), wide.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

COORD toCoord(QSize cells)
{
    return COORD {static_cast<SHORT>(cells.width()), static_cast<SHORT>(cells.height())};
}

ULONGLONG creationTimeOf(DWORD pid)
{
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    FILETIME created {};
    FILETIME exited {};
    FILETIME kernel {};
    FILETIME user {};
    if (!process.get() || !GetProcessTimes(process.get(), &created, &exited, &kernel, &user)) {
        return 0;
    }
    return (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
}

// Descendente vivo mais fundo do raiz; em empate, o criado por último. Sem filhos, devolve a raiz.
DWORD deepestDescendant(HANDLE snapshot, DWORD root)
{
    std::unordered_map<DWORD, std::vector<DWORD>> children;
    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof entry;
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        children[entry.th32ParentProcessID].push_back(entry.th32ProcessID);
    }

    DWORD best = root;
    std::size_t bestDepth = 0;
    ULONGLONG bestCreated = creationTimeOf(root);
    std::unordered_set<DWORD> seen {root};
    std::vector<std::pair<DWORD, std::size_t>> stack {{root, 0}};
    while (!stack.empty()) {
        const auto [pid, depth] = stack.back();
        stack.pop_back();
        const auto found = children.find(pid);
        if (found == children.end()) {
            continue;
        }
        for (const DWORD child : found->second) {
            if (!seen.insert(child).second) {
                continue;
            }
            const std::size_t childDepth = depth + 1;
            const ULONGLONG created = creationTimeOf(child);
            if (childDepth > bestDepth || (childDepth == bestDepth && created > bestCreated)) {
                best = child;
                bestDepth = childDepth;
                bestCreated = created;
            }
            stack.emplace_back(child, childDepth);
        }
    }
    return best;
}

}

struct Pty::Private {
    HPCON console = nullptr;
    HANDLE process = nullptr;
    HANDLE job = nullptr;
    DWORD pid = 0;
    bool running = false;
    std::shared_ptr<Channel> channel;
    std::thread reader;
    std::thread writer;
    QWinEventNotifier* exitNotifier = nullptr;
    QStringList extraEnvironment;

    void closeConsole()
    {
        if (console) {
            ClosePseudoConsole(console);
            console = nullptr;
        }
    }

    void onProcessExited()
    {
        DWORD code = 0;
        GetExitCodeProcess(process, &code);
        running = false;
        exitNotifier->setEnabled(false);
        exitNotifier->deleteLater();
        exitNotifier = nullptr;

        closeConsole();
        if (reader.joinable()) {
            reader.join();
        }
        {
            std::lock_guard lock(channel->mutex);
            channel->closed = true;
        }
        channel->writeReady.notify_all();
        if (writer.joinable()) {
            writer.detach();
        }
        CloseHandle(process);
        process = nullptr;
        if (job) {
            CloseHandle(job);
            job = nullptr;
        }
        postToOwner(channel, [code](Pty* owner) { emit owner->finished(static_cast<int>(code)); });
    }
};

Pty::Pty(QObject* parent) : QObject(parent), d(std::make_unique<Private>()) {}

Pty::~Pty()
{
    if (d->channel) {
        {
            std::lock_guard lock(d->channel->mutex);
            d->channel->owner = nullptr;
            d->channel->closed = true;
        }
        d->channel->writeReady.notify_all();
    }
    delete d->exitNotifier;
    d->exitNotifier = nullptr;
    if (d->job) {
        CloseHandle(d->job);
        d->job = nullptr;
    }
    d->closeConsole();
    if (d->reader.joinable()) {
        d->reader.detach();
    }
    if (d->writer.joinable()) {
        d->writer.detach();
    }
    if (d->process) {
        CloseHandle(d->process);
        d->process = nullptr;
    }
}

void Pty::setExtraEnvironment(const QStringList& keyValues)
{
    d->extraEnvironment = keyValues;
}

bool Pty::start(const QString& program, const QStringList& arguments, const QString& workingDirectory, QSize cells)
{
    if (d->running || d->channel) {
        return false;
    }

    Handle inputRead;
    Handle inputWrite;
    Handle outputRead;
    Handle outputWrite;
    if (!CreatePipe(inputRead.put(), inputWrite.put(), nullptr, 0)
        || !CreatePipe(outputRead.put(), outputWrite.put(), nullptr, 0)) {
        return false;
    }

    HPCON console = nullptr;
    if (FAILED(CreatePseudoConsole(toCoord(cells), inputRead.get(), outputWrite.get(), 0, &console))) {
        return false;
    }
    inputRead.reset();
    outputWrite.reset();

    Handle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.get() || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        ClosePseudoConsole(console);
        return false;
    }

    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    std::vector<unsigned char> attributeBuffer(attributeSize);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeBuffer.data());
    const bool initialized = InitializeProcThreadAttributeList(attributes, 1, 0, &attributeSize);
    if (!initialized
        || !UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console, sizeof(console),
                                      nullptr, nullptr)) {
        if (initialized) {
            DeleteProcThreadAttributeList(attributes);
        }
        ClosePseudoConsole(console);
        return false;
    }

    STARTUPINFOEXW startup {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.lpAttributeList = attributes;

    std::wstring commandLine = quoteArgument(program.toStdWString());
    for (const QString& argument : arguments) {
        commandLine.push_back(L' ');
        commandLine += quoteArgument(argument.toStdWString());
    }
    std::vector<wchar_t> commandBuffer(commandLine.begin(), commandLine.end());
    commandBuffer.push_back(L'\0');
    std::vector<wchar_t> environment = environmentBlock(d->extraEnvironment);
    const std::wstring directory = workingDirectory.toStdWString();

    PROCESS_INFORMATION info {};
    const BOOL created = CreateProcessW(nullptr, commandBuffer.data(), nullptr, nullptr, FALSE,
                                        EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
                                        environment.data(),
                                        directory.empty() ? nullptr : directory.c_str(), &startup.StartupInfo, &info);
    DeleteProcThreadAttributeList(attributes);
    if (!created) {
        ClosePseudoConsole(console);
        return false;
    }
    Handle thread(info.hThread);
    Handle process(info.hProcess);
    if (!AssignProcessToJobObject(job.get(), info.hProcess)) {
        TerminateProcess(info.hProcess, 1);
        ClosePseudoConsole(console);
        return false;
    }
    ResumeThread(info.hThread);

    d->console = console;
    d->process = process.release();
    d->job = job.release();
    d->pid = info.dwProcessId;
    d->running = true;
    d->channel = std::make_shared<Channel>();
    d->channel->owner = this;
    d->reader = std::thread(readOutput, d->channel, outputRead.release());
    d->writer = std::thread(writeInput, d->channel, inputWrite.release());
    d->exitNotifier = new QWinEventNotifier(d->process, this);
    connect(d->exitNotifier, &QWinEventNotifier::activated, this, [this] { d->onProcessExited(); });
    return true;
}

void Pty::write(const QByteArray& data)
{
    if (!d->running || !d->channel || data.isEmpty()) {
        return;
    }
    {
        std::lock_guard lock(d->channel->mutex);
        if (d->channel->closed) {
            return;
        }
        d->channel->pending.append(data);
    }
    d->channel->writeReady.notify_one();
}

void Pty::resize(QSize cells)
{
    if (d->running && d->console) {
        ResizePseudoConsole(d->console, toCoord(cells));
    }
}

void Pty::terminate()
{
    if (!d->running) {
        return;
    }
    if (d->job) {
        TerminateJobObject(d->job, 1);
    }
    d->closeConsole();
}

bool Pty::isRunning() const { return d->running; }

qint64 Pty::pid() const { return d->pid == 0 ? -1 : static_cast<qint64>(d->pid); }

qint64 Pty::foregroundPid() const
{
    if (!d->running || d->pid == 0) {
        return -1;
    }
    const HANDLE raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (raw == INVALID_HANDLE_VALUE) {
        return d->pid;
    }
    Handle snapshot(raw);
    return static_cast<qint64>(deepestDescendant(snapshot.get(), d->pid));
}

void clearInheritedCtrlCIgnore()
{
    SetConsoleCtrlHandler(nullptr, FALSE);
}

}
