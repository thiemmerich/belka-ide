#include "review/reviewsender.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace belka::review {

namespace {

QString writeScript(const QTemporaryDir& dir, const QString& name, const QString& body)
{
    const QString path = dir.filePath(name);
    QFile file(path);
    file.open(QIODevice::WriteOnly | QIODevice::Text);
    file.write(("#!/bin/sh\n" + body + "\n").toUtf8());
    file.close();
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return path;
}

QString writeFakeGh(const QTemporaryDir& dir)
{
#ifdef Q_OS_WIN
    const QString path = dir.filePath(QStringLiteral("gh-fake.cmd"));
    QFile file(path);
    file.open(QIODevice::WriteOnly | QIODevice::Text);
    file.write("@echo off\r\n"
               "if \"%1\"==\"repo\" echo owner/repo\r\n"
               "if \"%1\"==\"pr\" echo abc123\r\n"
               "exit /b 0\r\n");
    file.close();
    return path;
#else
    return writeScript(dir, QStringLiteral("gh-fake"),
                       "case \"$1\" in\n"
                       "  repo) echo owner/repo ;;\n"
                       "  pr) echo abc123 ;;\n"
                       "  api) exit 0 ;;\n"
                       "esac");
#endif
}

class StubBackend : public backend::AgentBackend {
public:
    bool ok = true;
    QString error;
    QString lastPrompt;

    QString name() const override { return QStringLiteral("stub"); }
    void start() override {}
    bool isConnected() const override { return true; }
    const herdr::Snapshot& snapshot() const override { return m_snapshot; }
    QStringList attachCommand(const QString&) const override { return {}; }
    void createSpace(const QString&, const QString&, backend::Done) override {}
    void renameSpace(const QString&, const QString&, backend::Done) override {}
    void createTerminal(const QString&, const QString&, const QString&, const QString&, backend::Done) override {}
    void renameTerminal(const QString&, const QString&, backend::Done) override {}
    void prompt(const QString&, const QString& text, backend::Done done) override
    {
        lastPrompt = text;
        done(ok, {}, error);
    }

private:
    herdr::Snapshot m_snapshot;
};

}

class TstReviewSender : public QObject {
    Q_OBJECT

private slots:
    void pullRequestCommandHasExactArguments();
    void sendToAgentSucceeds();
    void sendToAgentReportsBackendFailure();
    void sendToPullRequestPublishesEachComment();
};

void TstReviewSender::pullRequestCommandHasExactArguments()
{
    const PullRequestComment comment{QStringLiteral("src/a.cpp"), 12, QStringLiteral("RIGHT"),
                                     QStringLiteral("Falta teste.")};
    const CommandLine command = pullRequestCommentCommand(QStringLiteral("owner/repo"), 7,
                                                          QStringLiteral("abc123"), comment);
    QCOMPARE(command.program, QStringLiteral("gh"));
    QCOMPARE(command.arguments,
             (QStringList{QStringLiteral("api"), QStringLiteral("repos/owner/repo/pulls/7/comments"),
                          QStringLiteral("-f"), QStringLiteral("body=Falta teste."),
                          QStringLiteral("-f"), QStringLiteral("commit_id=abc123"),
                          QStringLiteral("-f"), QStringLiteral("path=src/a.cpp"),
                          QStringLiteral("-F"), QStringLiteral("line=12"),
                          QStringLiteral("-f"), QStringLiteral("side=RIGHT")}));
}

void TstReviewSender::sendToAgentSucceeds()
{
    StubBackend agent;
    ReviewSender sender;
    sender.setBackend(&agent);

    QSignalSpy spy(&sender, &ReviewSender::finished);
    sender.sendToAgent(QStringLiteral("w1:p1"), QStringLiteral("prompt"), QString());

    QCOMPARE(agent.lastPrompt, QStringLiteral("prompt"));
    QCOMPARE(spy.count(), 1);
    QVERIFY(spy.first().at(0).toBool());
    QCOMPARE(spy.first().at(1).toString(), QStringLiteral("Review sent to the agent"));
}

void TstReviewSender::sendToAgentReportsBackendFailure()
{
    StubBackend agent;
    agent.ok = false;
    agent.error = QStringLiteral("O agente está aguardando permissão. Responda no terminal e envie de novo.");
    ReviewSender sender;
    sender.setBackend(&agent);

    QSignalSpy spy(&sender, &ReviewSender::finished);
    sender.sendToAgent(QStringLiteral("w1:p1"), QStringLiteral("prompt"), QString());

    QCOMPARE(spy.count(), 1);
    QVERIFY(!spy.first().at(0).toBool());
    QCOMPARE(spy.first().at(1).toString(), agent.error);
}

void TstReviewSender::sendToPullRequestPublishesEachComment()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    ReviewSender sender;
    sender.setProgramOverride(writeFakeGh(dir));

    const QList<PullRequestComment> comments{
        {QStringLiteral("src/a.cpp"), 1, QStringLiteral("RIGHT"), QStringLiteral("um")},
        {QStringLiteral("src/b.cpp"), 5, QStringLiteral("RIGHT"), QStringLiteral("dois")},
    };

    QSignalSpy spy(&sender, &ReviewSender::finished);
    sender.sendToPullRequest(7, comments, dir.path());

    QTRY_COMPARE(spy.count(), 1);
    QVERIFY(spy.first().at(0).toBool());
    QCOMPARE(spy.first().at(1).toString(), QStringLiteral("2 comments posted on PR #7"));
}

}

QTEST_GUILESS_MAIN(belka::review::TstReviewSender)
#include "tst_reviewsender.moc"
