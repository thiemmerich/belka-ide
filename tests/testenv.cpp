#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QtGlobal>

static void isolateUserConfig()
{
    const QByteArray dir = QDir::tempPath().toUtf8() + "/belka-test-config-"
        + QByteArray::number(QCoreApplication::applicationPid());
    qputenv("XDG_CONFIG_HOME", dir);
}
Q_CONSTRUCTOR_FUNCTION(isolateUserConfig)
