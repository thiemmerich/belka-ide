#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

namespace belka::git {

enum class ChangeKind { Added, Modified, Deleted, Renamed, Untracked };

struct FileChange {
    QString path;
    QString oldPath;
    ChangeKind kind = ChangeKind::Modified;
    int additions = 0;
    int deletions = 0;
    bool binary = false;
};

enum class LineKind { Context, Added, Removed };

// oldLine/newLine are 1-based like git; -1 when the line does not exist on that side.
struct DiffLine {
    LineKind kind = LineKind::Context;
    int oldLine = -1;
    int newLine = -1;
    QString text;
};

struct Hunk {
    int oldStart = 0;
    int oldCount = 0;
    int newStart = 0;
    int newCount = 0;
    QList<DiffLine> lines;
};

struct FileDiff {
    FileChange change;
    QString oldText;
    QString newText;
    QList<Hunk> hunks;
};

struct CommitInfo {
    QString oid;
    QString shortOid;
    QString author;
    QDateTime time;
    QString summary;
};

struct AheadBehind {
    int ahead = 0;
    int behind = 0;
    bool known = false;
};

}
