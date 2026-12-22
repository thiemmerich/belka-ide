#pragma once

#include <QString>

class QLocalSocket;

namespace belka::protocol {

QString currentUserSid();
bool serverOwnedByCurrentUser(QLocalSocket& socket);

}  // namespace belka::protocol
