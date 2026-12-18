#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QtGlobal>

static void isolateUserConfig()
{
    const QByteArray dir = QDir::tempPath().toUtf8() + "/belka-test-config-"
        + QByteArray::number(QCoreApplication::applicationPid());
    qputenv("XDG_CONFIG_HOME", dir);

    QSettings settings(QStringLiteral("belka"), QStringLiteral("belka-ide"));
    settings.setValue(QStringLiteral("appearance/language"), QStringLiteral("en"));
}
Q_CONSTRUCTOR_FUNCTION(isolateUserConfig)
