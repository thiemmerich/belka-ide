#include "server/processinfo_win.h"

#include <QFileInfo>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <winternl.h>

#include <memory>
#include <vector>

namespace belka::server::winproc {

namespace {

using ProcessHandle = std::unique_ptr<void, decltype(&CloseHandle)>;
using NtQueryInformationProcessFn = NTSTATUS(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);

ProcessHandle openProcess(qint64 pid, DWORD access)
{
    return ProcessHandle(OpenProcess(access, FALSE, static_cast<DWORD>(pid)), &CloseHandle);
}

NtQueryInformationProcessFn ntQueryInformationProcess()
{
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) {
        return nullptr;
    }
    return reinterpret_cast<NtQueryInformationProcessFn>(GetProcAddress(ntdll, "NtQueryInformationProcess"));
}

template <typename T>
bool readRemote(HANDLE process, const void* address, T& value)
{
    SIZE_T read = 0;
    return ReadProcessMemory(process, address, &value, sizeof value, &read) && read == sizeof value;
}

}

QString imageName(qint64 pid)
{
    const ProcessHandle process = openProcess(pid, PROCESS_QUERY_LIMITED_INFORMATION);
    if (!process) {
        return {};
    }
    std::vector<wchar_t> buffer(32768);
    DWORD size = static_cast<DWORD>(buffer.size());
    if (!QueryFullProcessImageNameW(process.get(), 0, buffer.data(), &size)) {
        return {};
    }
    return QFileInfo(QString::fromWCharArray(buffer.data(), static_cast<qsizetype>(size))).completeBaseName().toLower();
}

// Lê a linha de comando do PEB do processo (NtQueryInformationProcess). Não há API documentada para isso.
QStringList commandLine(qint64 pid)
{
    static const NtQueryInformationProcessFn query = ntQueryInformationProcess();
    if (!query) {
        return {};
    }
    const ProcessHandle process = openProcess(pid, PROCESS_QUERY_INFORMATION | PROCESS_VM_READ);
    if (!process) {
        return {};
    }

    PROCESS_BASIC_INFORMATION basic {};
    if (query(process.get(), ProcessBasicInformation, &basic, sizeof basic, nullptr) != 0 || !basic.PebBaseAddress) {
        return {};
    }
    PEB peb {};
    if (!readRemote(process.get(), basic.PebBaseAddress, peb) || !peb.ProcessParameters) {
        return {};
    }
    RTL_USER_PROCESS_PARAMETERS parameters {};
    if (!readRemote(process.get(), peb.ProcessParameters, parameters)) {
        return {};
    }
    const USHORT bytes = parameters.CommandLine.Length;
    if (bytes == 0 || !parameters.CommandLine.Buffer) {
        return {};
    }
    std::wstring text(bytes / sizeof(wchar_t), L'\0');
    SIZE_T read = 0;
    if (!ReadProcessMemory(process.get(), parameters.CommandLine.Buffer, text.data(), bytes, &read) || read != bytes) {
        return {};
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(text.c_str(), &argc);
    if (!argv) {
        return {};
    }
    QStringList arguments;
    for (int i = 0; i < argc; ++i) {
        arguments.append(QString::fromWCharArray(argv[i]));
    }
    LocalFree(argv);
    return arguments;
}

}
