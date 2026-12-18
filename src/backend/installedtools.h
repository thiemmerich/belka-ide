#pragma once

#include <QString>

namespace belka::backend::installed {

QString binaryName(const QString& name);
QString executable(const QString& name);
bool runsFromInstall(const QString& appDir);
QString serverExecutable(const QString& bundledDir);
QString serverBinary(const QString& bundledDir);
bool serverOutsideInstall();

}
