#pragma once

#include "protocol/protocol.h"

#include <QString>

namespace belka::review {

QString pullRequestPrompt(const protocol::PullRequest& pr);
QString pullRequestReviewKey(const QString& pullRequestId);
QString pullRequestReviewPrompt(const protocol::PullRequest& pr, const QString& worktree, const QString& agentPrompt);
QString pullRequestThreadPrompt(const protocol::PullRequest& pr, const protocol::PullRequestThread& thread);

}
