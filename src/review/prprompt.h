#pragma once

#include "protocol/protocol.h"

#include <QString>

namespace belka::review {

QString pullRequestPrompt(const protocol::PullRequest& pr);

}
