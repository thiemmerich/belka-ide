#include "backend/installedtools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace belka::backend::installed {

namespace {

bool insideAppImage()
{
    return !qEnvironmentVariable("APPIMAGE").isEmpty();
}

QString installRoot()
{
#ifdef Q_OS_WIN
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/Programs/Belka IDE");
#else
    return QDir::homePath() + QStringLiteral("/.local/opt/belka-ide");
#endif
}

}

QString fileName(const QString& name)
{
#ifdef Q_OS_WIN
    return name + QStringLiteral(".exe");
#else
    return name;
#endif
}

QString executable(const QString& name)
{
#ifdef Q_OS_WIN
    const QString path = QDir::toNativeSeparators(QCoreApplication::applicationDirPath()) + QDir::separator() + fileName(name);
#else
    const QString path = QDir::homePath() + QStringLiteral("/.local/bin/") + name;
#endif
    const QFileInfo info(path);
    return info.isFile() && info.isExecutable() ? path : QString();
}

bool runsFromInstall(const QString& appDir)
{
    const QString root = QFileInfo(installRoot()).canonicalFilePath();
    const QString dir = QFileInfo(appDir).canonicalFilePath();
    return !root.isEmpty() && !dir.isEmpty() && dir.startsWith(root + QLatin1Char('/'));
}

QString serverExecutable(const QString& bundledDir)
{
    const QString bundled = bundledDir + QLatin1Char('/') + fileName(QStringLiteral("belka-server"));
    if (!insideAppImage() && !runsFromInstall(bundledDir))
        return bundled;
    const QString fixed = executable(QStringLiteral("belka-server"));
    return fixed.isEmpty() ? bundled : fixed;
}

QString serverBinary(const QString& bundledDir)
{
    const QString chosen = serverExecutable(bundledDir);
    if (chosen != executable(QStringLiteral("belka-server")))
        return chosen;
#ifdef Q_OS_WIN
    return chosen;
#endif
    const QString real = QFileInfo(installRoot() + QStringLiteral("/current/usr/bin/belka-server")).canonicalFilePath();
    return real.isEmpty() ? chosen : real;
}

bool serverOutsideInstall()
{
    return insideAppImage() && executable(QStringLiteral("belka-server")).isEmpty();
}

}
