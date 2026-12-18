#pragma once

#include <QString>
#include <QStringList>

namespace belka::server::winproc {

QString imageName(qint64 pid);
QStringList commandLine(qint64 pid);

}
