#include "review/reviewsender.h"

#include <QCoreApplication>
#include <QProcess>

#include <functional>
#include <memory>

namespace belka::review {

namespace {

struct ProcessResult {
    bool ok = false;
    QString out;
    QString err;

    QString failureText() const { return err.isEmpty() ? out : err; }
};

CommandLine withOverride(CommandLine command, const QString& programOverride)
{
    if (!programOverride.isEmpty())
        command.program = programOverride;
    return command;
}

void runProcess(QObject* parent, const CommandLine& command, const QString& workingDirectory,
                std::function<void(const ProcessResult&)> done)
{
    auto* process = new QProcess(parent);
    process->setWorkingDirectory(workingDirectory);

    QObject::connect(process, &QProcess::errorOccurred, process,
                     [process, done](QProcess::ProcessError error) {
                         if (error != QProcess::FailedToStart)
                             return;
                         done(ProcessResult{false, {}, process->errorString()});
                         process->deleteLater();
                     });

    QObject::connect(process, &QProcess::finished, process,
                     [process, done](int exitCode, QProcess::ExitStatus status) {
                         ProcessResult result;
                         result.out = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
                         result.err = QString::fromUtf8(process->readAllStandardError()).trimmed();
                         result.ok = status == QProcess::NormalExit && exitCode == 0;
                         done(result);
                         process->deleteLater();
                     });

    process->start(command.program, command.arguments);
}

}

CommandLine pullRequestCommentCommand(const QString& repoSlug, int pullRequest, const QString& commitId,
                                      const PullRequestComment& comment)
{
    return {QStringLiteral("gh"),
            {QStringLiteral("api"),
             QStringLiteral("repos/") + repoSlug + QStringLiteral("/pulls/") + QString::number(pullRequest)
                 + QStringLiteral("/comments"),
             QStringLiteral("-f"), QStringLiteral("body=") + comment.body,
             QStringLiteral("-f"), QStringLiteral("commit_id=") + commitId,
             QStringLiteral("-f"), QStringLiteral("path=") + comment.path,
             QStringLiteral("-F"), QStringLiteral("line=") + QString::number(comment.line),
             QStringLiteral("-f"), QStringLiteral("side=") + comment.side}};
}

struct ReviewSender::Private {
    QString programOverride;
    backend::AgentBackend* backend = nullptr;
};

ReviewSender::ReviewSender(QObject* parent) : QObject(parent), d(std::make_unique<Private>()) {}
ReviewSender::~ReviewSender() = default;

void ReviewSender::setProgramOverride(const QString& program)
{
    d->programOverride = program;
}

void ReviewSender::setBackend(backend::AgentBackend* backend)
{
    d->backend = backend;
}

void ReviewSender::sendToAgent(const QString& paneId, const QString& prompt, const QString&)
{
    if (!d->backend) {
        emit finished(false, QCoreApplication::translate("ReviewSender", "No agent backend"));
        return;
    }
    d->backend->prompt(paneId, prompt, [this](bool ok, const QString&, const QString& error) {
        emit finished(ok, ok ? QCoreApplication::translate("ReviewSender", "Review sent to the agent") : error);
    });
}

void ReviewSender::sendToPullRequest(int pullRequest, const QList<PullRequestComment>& comments,
                                     const QString& workingDirectory)
{
    const QString programOverride = d->programOverride;
    const CommandLine repoView{QStringLiteral("gh"),
                               {QStringLiteral("repo"), QStringLiteral("view"), QStringLiteral("--json"),
                                QStringLiteral("nameWithOwner"), QStringLiteral("-q"),
                                QStringLiteral(".nameWithOwner")}};

    runProcess(this, withOverride(repoView, programOverride), workingDirectory,
               [this, pullRequest, comments, workingDirectory, programOverride](const ProcessResult& repo) {
        if (!repo.ok) {
            emit finished(false, QStringLiteral("repo view: ") + repo.failureText());
            return;
        }
        const QString slug = repo.out.trimmed();

        const CommandLine prView{QStringLiteral("gh"),
                                 {QStringLiteral("pr"), QStringLiteral("view"), QString::number(pullRequest),
                                  QStringLiteral("--json"), QStringLiteral("headRefOid"), QStringLiteral("-q"),
                                  QStringLiteral(".headRefOid")}};

        runProcess(this, withOverride(prView, programOverride), workingDirectory,
                   [this, pullRequest, comments, workingDirectory, programOverride, slug](const ProcessResult& pr) {
            if (!pr.ok) {
                emit finished(false, QStringLiteral("pr view: ") + pr.failureText());
                return;
            }
            const QString commit = pr.out.trimmed();

            auto step = std::make_shared<std::function<void(int)>>();
            std::weak_ptr<std::function<void(int)>> weakStep = step;
            *step = [this, weakStep, pullRequest, comments, workingDirectory, programOverride, slug, commit](int index) {
                if (index == comments.size()) {
                    emit finished(true, QCoreApplication::translate("ReviewSender", "%1 comments posted on PR #%2")
                                            .arg(comments.size())
                                            .arg(pullRequest));
                    return;
                }
                const CommandLine command = withOverride(
                    pullRequestCommentCommand(slug, pullRequest, commit, comments.at(index)), programOverride);
                auto self = weakStep.lock();
                runProcess(this, command, workingDirectory, [this, self, index](const ProcessResult& result) {
                    if (!result.ok) {
                        emit finished(false, QStringLiteral("api: ") + result.failureText());
                        return;
                    }
                    (*self)(index + 1);
                });
            };
            (*step)(0);
        });
    });
}

}
