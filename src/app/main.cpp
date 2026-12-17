#include "language.h"
#include "mainwindow.h"
#include "splashscreen.h"
#include "theme/theme.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTextStream>
#include <QTimer>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include <cstdio>
#include <cstring>
#include <vector>

#ifdef Q_OS_MACOS
#include <mach-o/dyld.h>
#endif

namespace {

QString executablePath(const char* argv0)
{
#ifdef Q_OS_WIN
    return QCoreApplication::applicationFilePath();
#elif defined(Q_OS_MACOS)
    char buffer[4096];
    uint32_t size = sizeof buffer;
    if (_NSGetExecutablePath(buffer, &size) == 0) {
        return QFileInfo(QString::fromLocal8Bit(buffer)).canonicalFilePath();
    }
#else
    const QString linked = QFile::symLinkTarget(QStringLiteral("/proc/self/exe"));
    if (!linked.isEmpty()) {
        return linked;
    }
#endif
    return QFileInfo(QString::fromLocal8Bit(argv0)).canonicalFilePath();
}

int runMcp(int argc, char** argv)
{
#ifdef Q_OS_WIN
    Q_UNUSED(argc)
    Q_UNUSED(argv)
    QTextStream(stderr) << QStringLiteral("belka-mcp is not supported yet on Windows") << Qt::endl;
    return 1;
#else
    const QString mcpPath = QFileInfo(executablePath(argv[0])).absolutePath() + QStringLiteral("/belka-mcp");
    const QByteArray mcpPathBytes = QFile::encodeName(mcpPath);
    std::vector<char*> arguments {const_cast<char*>(mcpPathBytes.constData())};
    for (int i = 2; i < argc; ++i) {
        arguments.push_back(argv[i]);
    }
    arguments.push_back(nullptr);
    execv(mcpPathBytes.constData(), arguments.data());
    std::perror("belka-mcp");
    return 1;
#endif
}

}

int main(int argc, char** argv)
{
    if (argc > 1 && std::strcmp(argv[1], "mcp") == 0) {
        return runMcp(argc, argv);
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Belka IDE"));
    QApplication::setApplicationVersion(QStringLiteral(BELKA_VERSION));
    belka::app::language::installFromSettings(&app);
    belka::theme::loadBundledFonts();

    const QStringList args = QApplication::arguments();
    const qsizetype shot = args.indexOf(QStringLiteral("--screenshot"));
    const bool screenshot = shot >= 0 && shot + 1 < args.size();
    const bool useSplash = !screenshot
        && QSettings(QStringLiteral("belka"), QStringLiteral("belka-ide"))
               .value(QStringLiteral("appearance/splash"), true)
               .toBool();

    belka::app::SplashScreen splash;
    if (useSplash) {
        splash.show();
        QApplication::processEvents();
    }

    belka::app::MainWindow window;
    if (useSplash) {
        QObject::connect(&splash, &belka::app::SplashScreen::finished, &window, &QWidget::show);
        splash.bind(window.backend());
    } else {
        window.show();
    }

    if (screenshot) {
        const QString path = args.at(shot + 1);
        QTimer::singleShot(qEnvironmentVariableIntValue("BELKA_SCREENSHOT_DELAY_MS") > 0 ? qEnvironmentVariableIntValue("BELKA_SCREENSHOT_DELAY_MS") : 3000, &window, [&window, path] {
            window.grab().save(path);
            QApplication::quit();
        });
    }
    return QApplication::exec();
}
