#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QtTest>

namespace {

struct CliRun {
    int exitCode = -1;
    QString stderrText;
};

CliRun runCli(const QStringList& arguments, const QString& lang)
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANGUAGE", "BELKA_TERMINAL_TOKEN"}) {
        env.remove(QString::fromLatin1(name));
    }
    env.insert(QStringLiteral("LANG"), lang);

    QProcess process;
    process.setProcessEnvironment(env);
    process.start(QStringLiteral(BELKA_SERVER_PATH), arguments);
    if (!process.waitForFinished(10000)) {
        return {};
    }
    return {process.exitCode(), QString::fromUtf8(process.readAllStandardError()).trimmed()};
}

}

class TstCli : public QObject
{
    Q_OBJECT

private slots:
    void attachUsageFollowsPortugueseLocale()
    {
        const CliRun run = runCli({QStringLiteral("attach")}, QStringLiteral("pt_BR.UTF-8"));
        QCOMPARE(run.exitCode, 1);
        QCOMPARE(run.stderrText, QStringLiteral("uso: belka-server attach <terminalId>"));
    }

    void attachUsageFollowsEnglishLocale()
    {
        const CliRun run = runCli({QStringLiteral("attach")}, QStringLiteral("en_US.UTF-8"));
        QCOMPARE(run.exitCode, 1);
        QCOMPARE(run.stderrText, QStringLiteral("usage: belka-server attach <terminalId>"));
    }

    void reportUsageFollowsLocale()
    {
        const QStringList arguments {QStringLiteral("report"), QStringLiteral("--status"), QStringLiteral("bogus")};
        QCOMPARE(runCli(arguments, QStringLiteral("pt_BR.UTF-8")).stderrText,
                 QStringLiteral("uso: belka-server report --status idle|working|blocked|done [--session ID]"));
        QCOMPARE(runCli(arguments, QStringLiteral("en_US.UTF-8")).stderrText,
                 QStringLiteral("usage: belka-server report --status idle|working|blocked|done [--session ID]"));
    }

    void unknownArgumentIsTranslated()
    {
        const QStringList arguments {QStringLiteral("report"), QStringLiteral("--nope")};
        QCOMPARE(runCli(arguments, QStringLiteral("pt_BR.UTF-8")).stderrText,
                 QStringLiteral("argumento desconhecido: --nope"));
        QCOMPARE(runCli(arguments, QStringLiteral("en_US.UTF-8")).stderrText,
                 QStringLiteral("unknown argument: --nope"));
    }

    void missingTokenIsTranslated()
    {
        const QStringList arguments {QStringLiteral("report"), QStringLiteral("--status"), QStringLiteral("idle")};
        QCOMPARE(runCli(arguments, QStringLiteral("pt_BR.UTF-8")).stderrText,
                 QStringLiteral("BELKA_TERMINAL_TOKEN ausente: não está num terminal do belka"));
        QCOMPARE(runCli(arguments, QStringLiteral("en_US.UTF-8")).stderrText,
                 QStringLiteral("BELKA_TERMINAL_TOKEN missing: not running in a Belka terminal"));
    }
};

QTEST_GUILESS_MAIN(TstCli)
#include "tst_cli.moc"
