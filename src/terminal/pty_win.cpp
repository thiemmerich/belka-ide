#include "terminal/pty.h"

namespace belka::terminal {

struct Pty::Private {};

Pty::Pty(QObject* parent)
    : QObject(parent)
    , d(std::make_unique<Private>())
{
}

Pty::~Pty() = default;

void Pty::setExtraEnvironment(const QStringList&)
{
}

bool Pty::start(const QString&, const QStringList&, const QString&, QSize)
{
    return false;
}

void Pty::write(const QByteArray&)
{
}

void Pty::resize(QSize)
{
}

void Pty::terminate()
{
}

bool Pty::isRunning() const
{
    return false;
}

qint64 Pty::pid() const
{
    return -1;
}

int Pty::masterFd() const
{
    return -1;
}

void Pty::flushPendingWrite()
{
}

}
