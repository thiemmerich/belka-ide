#include "protocol/winsecurity.h"

#ifdef Q_OS_WIN
#include <QLocalSocket>

#include <windows.h>
#include <sddl.h>

#include <vector>
#endif

namespace belka::protocol {

#ifdef Q_OS_WIN
namespace {

bool processUser(HANDLE process, std::vector<char>& buffer)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) {
        return false;
    }
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    bool ok = size > 0;
    if (ok) {
        buffer.resize(size);
        ok = GetTokenInformation(token, TokenUser, buffer.data(), size, &size) != FALSE;
    }
    CloseHandle(token);
    return ok;
}

TOKEN_USER* tokenUserOf(std::vector<char>& buffer)
{
    return reinterpret_cast<TOKEN_USER*>(buffer.data());
}

}  // namespace

QString currentUserSid()
{
    std::vector<char> buffer;
    if (!processUser(GetCurrentProcess(), buffer)) {
        return {};
    }
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(tokenUserOf(buffer)->User.Sid, &text)) {
        return {};
    }
    const QString sid = QString::fromWCharArray(text);
    LocalFree(text);
    return sid;
}

bool serverOwnedByCurrentUser(QLocalSocket& socket)
{
    const auto pipe = reinterpret_cast<HANDLE>(socket.socketDescriptor());
    DWORD serverPid = 0;
    if (pipe == INVALID_HANDLE_VALUE || !GetNamedPipeServerProcessId(pipe, &serverPid)) {
        return false;
    }
    HANDLE server = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, serverPid);
    if (!server) {
        return false;
    }
    std::vector<char> serverBuffer;
    std::vector<char> ownBuffer;
    const bool ok = processUser(server, serverBuffer) && processUser(GetCurrentProcess(), ownBuffer);
    CloseHandle(server);
    return ok && EqualSid(tokenUserOf(serverBuffer)->User.Sid, tokenUserOf(ownBuffer)->User.Sid);
}
#else
QString currentUserSid()
{
    return {};
}

bool serverOwnedByCurrentUser(QLocalSocket&)
{
    return true;
}
#endif

}  // namespace belka::protocol
