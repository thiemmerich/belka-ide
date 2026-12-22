#include "git/repository.h"

#include <git2.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>

#ifndef _WIN32
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

namespace belka::git {

namespace {

template <typename T, void (*Free)(T*)>
struct Release {
    void operator()(T* object) const { Free(object); }
};

template <typename T, void (*Free)(T*)>
using Owned = std::unique_ptr<T, Release<T, Free>>;

using OwnedPatch = Owned<git_patch, git_patch_free>;

QString lastGitError(const char* fallback)
{
    const git_error* error = git_error_last();
    return error && error->message ? QString::fromUtf8(error->message) : QString::fromUtf8(fallback);
}

void setError(QString* error, const QString& message)
{
    if (error)
        *error = message;
}

bool findRenames(git_diff* diff, QString* error)
{
    git_diff_find_options findOptions = GIT_DIFF_FIND_OPTIONS_INIT;
    findOptions.flags = GIT_DIFF_FIND_RENAMES;
    if (git_diff_find_similar(diff, &findOptions) != 0) {
        setError(error, lastGitError("cannot detect renames"));
        return false;
    }
    return true;
}

// Keeps the pathspec strings alive for as long as the options are used.
struct PathFilter {
    QByteArray bytes;
    char* pointers[1] = {nullptr};
    git_strarray strings{pointers, 1};

    void applyTo(git_diff_options& options, const QString& path)
    {
        bytes = path.toUtf8();
        pointers[0] = bytes.data();
        options.pathspec = strings;
        options.flags |= GIT_DIFF_DISABLE_PATHSPEC_MATCH;
    }
};

bool commitOid(git_repository* repo, const QString& ref, git_oid& out)
{
    const QByteArray bytes = ref.toUtf8();
    git_object* rawObject = nullptr;
    if (git_revparse_single(&rawObject, repo, bytes.constData()) != 0)
        return false;
    Owned<git_object, git_object_free> object(rawObject);

    git_object* rawCommit = nullptr;
    if (git_object_peel(&rawCommit, object.get(), GIT_OBJECT_COMMIT) != 0)
        return false;
    Owned<git_object, git_object_free> commit(rawCommit);

    out = *git_object_id(commit.get());
    return true;
}

bool mergeBaseOid(git_repository* repo, const QString& baseRef, git_oid& out)
{
    git_oid base{};
    git_oid head{};
    if (!commitOid(repo, baseRef, base) || git_reference_name_to_id(&head, repo, "HEAD") != 0)
        return false;
    return git_merge_base(&out, repo, &base, &head) == 0;
}

struct Comparison {
    Owned<git_tree, git_tree_free> baseTree;
    Owned<git_diff, git_diff_free> diff;
};

bool compare(git_repository* repo, const QString& baseRef, const QString* path, Comparison& out, QString* error)
{
    git_oid base{};
    if (!mergeBaseOid(repo, baseRef, base)) {
        setError(error, "cannot resolve base " + baseRef);
        return false;
    }

    git_commit* rawCommit = nullptr;
    if (git_commit_lookup(&rawCommit, repo, &base) != 0) {
        setError(error, lastGitError("cannot read base commit"));
        return false;
    }
    Owned<git_commit, git_commit_free> commit(rawCommit);

    git_tree* rawTree = nullptr;
    if (git_commit_tree(&rawTree, commit.get()) != 0) {
        setError(error, lastGitError("cannot read base tree"));
        return false;
    }
    out.baseTree.reset(rawTree);

    PathFilter filter;
    git_diff_options options = GIT_DIFF_OPTIONS_INIT;
    options.flags = GIT_DIFF_INCLUDE_UNTRACKED | GIT_DIFF_RECURSE_UNTRACKED_DIRS | GIT_DIFF_SHOW_UNTRACKED_CONTENT;
    options.context_lines = 3;
    if (path)
        filter.applyTo(options, *path);

    git_diff* rawDiff = nullptr;
    if (git_diff_tree_to_workdir_with_index(&rawDiff, repo, out.baseTree.get(), &options) != 0) {
        setError(error, lastGitError("cannot diff base against working tree"));
        return false;
    }
    out.diff.reset(rawDiff);
    return findRenames(out.diff.get(), error);
}

bool treeOfCommit(git_repository* repo, const git_oid& id, Owned<git_tree, git_tree_free>& out, QString* error)
{
    git_commit* rawCommit = nullptr;
    if (git_commit_lookup(&rawCommit, repo, &id) != 0) {
        setError(error, lastGitError("cannot read commit"));
        return false;
    }
    Owned<git_commit, git_commit_free> commit(rawCommit);

    git_tree* rawTree = nullptr;
    if (git_commit_tree(&rawTree, commit.get()) != 0) {
        setError(error, lastGitError("cannot read commit tree"));
        return false;
    }
    out.reset(rawTree);
    return true;
}

struct Range {
    Owned<git_tree, git_tree_free> baseTree;
    Owned<git_tree, git_tree_free> headTree;
};

bool rangeTrees(git_repository* repo, const QString& baseRef, const QString& headRef, Range& out, QString* error)
{
    git_oid base{};
    if (!commitOid(repo, baseRef, base)) {
        setError(error, "cannot resolve base " + baseRef);
        return false;
    }
    git_oid head{};
    if (!commitOid(repo, headRef, head)) {
        setError(error, "cannot resolve head " + headRef);
        return false;
    }
    git_oid mergeBase{};
    if (git_merge_base(&mergeBase, repo, &base, &head) != 0) {
        setError(error, "no common ancestor of " + baseRef + " and " + headRef);
        return false;
    }
    return treeOfCommit(repo, mergeBase, out.baseTree, error) && treeOfCommit(repo, head, out.headTree, error);
}

bool diffRangeTrees(git_repository* repo, const Range& range, Owned<git_diff, git_diff_free>& out, QString* error)
{
    git_diff_options options = GIT_DIFF_OPTIONS_INIT;
    options.context_lines = 3;

    git_diff* rawDiff = nullptr;
    if (git_diff_tree_to_tree(&rawDiff, repo, range.baseTree.get(), range.headTree.get(), &options) != 0) {
        setError(error, lastGitError("cannot diff the two trees"));
        return false;
    }
    out.reset(rawDiff);
    return findRenames(out.get(), error);
}

std::optional<FileChange> changeOf(const git_diff_delta* delta)
{
    FileChange change;
    switch (delta->status) {
    case GIT_DELTA_ADDED:
        change.kind = ChangeKind::Added;
        break;
    case GIT_DELTA_DELETED:
        change.kind = ChangeKind::Deleted;
        break;
    case GIT_DELTA_MODIFIED:
    case GIT_DELTA_TYPECHANGE:
        change.kind = ChangeKind::Modified;
        break;
    case GIT_DELTA_RENAMED:
        change.kind = ChangeKind::Renamed;
        break;
    case GIT_DELTA_UNTRACKED:
        change.kind = ChangeKind::Untracked;
        break;
    default:
        return std::nullopt;
    }

    const char* path = change.kind == ChangeKind::Deleted ? delta->old_file.path : delta->new_file.path;
    change.path = QString::fromUtf8(path);
    if (change.kind == ChangeKind::Renamed)
        change.oldPath = QString::fromUtf8(delta->old_file.path);
    change.binary = (delta->flags & GIT_DIFF_FLAG_BINARY) != 0;
    return change;
}

OwnedPatch patchAt(git_diff* diff, std::size_t index)
{
    git_patch* raw = nullptr;
    if (git_patch_from_diff(&raw, diff, index) != 0)
        raw = nullptr;
    return OwnedPatch(raw);
}

void applyLineStats(git_patch* patch, FileChange& change)
{
    std::size_t additions = 0;
    std::size_t deletions = 0;
    if (git_patch_line_stats(nullptr, &additions, &deletions, patch) == 0) {
        change.additions = int(additions);
        change.deletions = int(deletions);
    }
}

std::optional<LineKind> lineKindOf(char origin)
{
    switch (origin) {
    case '+':
        return LineKind::Added;
    case '-':
        return LineKind::Removed;
    case ' ':
        return LineKind::Context;
    default:
        return std::nullopt;
    }
}

QList<Hunk> hunksOf(git_patch* patch)
{
    QList<Hunk> hunks;
    const std::size_t hunkCount = git_patch_num_hunks(patch);
    for (std::size_t h = 0; h < hunkCount; ++h) {
        const git_diff_hunk* rawHunk = nullptr;
        std::size_t lineCount = 0;
        if (git_patch_get_hunk(&rawHunk, &lineCount, patch, h) != 0)
            continue;

        Hunk hunk;
        hunk.oldStart = rawHunk->old_start;
        hunk.oldCount = rawHunk->old_lines;
        hunk.newStart = rawHunk->new_start;
        hunk.newCount = rawHunk->new_lines;
        for (std::size_t l = 0; l < lineCount; ++l) {
            const git_diff_line* rawLine = nullptr;
            if (git_patch_get_line_in_hunk(&rawLine, patch, h, l) != 0)
                continue;
            const std::optional<LineKind> kind = lineKindOf(rawLine->origin);
            if (!kind)
                continue;

            DiffLine line;
            line.kind = *kind;
            line.oldLine = rawLine->old_lineno;
            line.newLine = rawLine->new_lineno;
            line.text = QString::fromUtf8(rawLine->content, qsizetype(rawLine->content_len));
            if (line.text.endsWith(u'\n'))
                line.text.chop(1);
            hunk.lines.append(line);
        }
        hunks.append(hunk);
    }
    return hunks;
}

QString treeText(git_repository* repo, git_tree* tree, const QString& path)
{
    const QByteArray pathBytes = path.toUtf8();
    git_tree_entry* rawEntry = nullptr;
    if (git_tree_entry_bypath(&rawEntry, tree, pathBytes.constData()) != 0)
        return {};
    Owned<git_tree_entry, git_tree_entry_free> entry(rawEntry);

    git_blob* rawBlob = nullptr;
    if (git_blob_lookup(&rawBlob, repo, git_tree_entry_id(entry.get())) != 0)
        return {};
    Owned<git_blob, git_blob_free> blob(rawBlob);

    const char* content = static_cast<const char*>(git_blob_rawcontent(blob.get()));
    return QString::fromUtf8(content, qsizetype(git_blob_rawsize(blob.get())));
}

QString symlinkText(const QString& link)
{
#ifdef _WIN32
    const QFileInfo info(link);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    return QDir::fromNativeSeparators(info.readSymLink());
#else
    const QString target = info.symLinkTarget();
    if (target.isEmpty())
        return {};
    return QDir::fromNativeSeparators(QDir(info.absolutePath()).relativeFilePath(target));
#endif
#else
    const QByteArray encoded = QFile::encodeName(link);
    std::array<char, 4096> buffer{};
    const ssize_t length = ::readlink(encoded.constData(), buffer.data(), buffer.size());
    if (length < 0 || static_cast<std::size_t>(length) >= buffer.size())
        return {};
    return QString::fromUtf8(buffer.data(), static_cast<qsizetype>(length));
#endif
}

QString workdirText(const QString& file)
{
    const QFileInfo info(file);
    if (info.isSymLink())
        return symlinkText(file);
    if (!info.isFile())
        return {};
    QFile device(file);
    if (!device.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(device.readAll());
}

QList<FileChange> changeList(git_diff* diff)
{
    QList<FileChange> result;
    const std::size_t count = git_diff_num_deltas(diff);
    for (std::size_t i = 0; i < count; ++i) {
        const std::optional<FileChange> change = changeOf(git_diff_get_delta(diff, i));
        if (!change)
            continue;
        FileChange entry = *change;
        if (const OwnedPatch patch = patchAt(diff, i))
            applyLineStats(patch.get(), entry);
        result.append(entry);
    }

    std::sort(result.begin(), result.end(), [](const FileChange& a, const FileChange& b) { return a.path < b.path; });
    return result;
}

std::optional<FileDiff> fileDiffAt(git_diff* diff, std::size_t index)
{
    const std::optional<FileChange> change = changeOf(git_diff_get_delta(diff, index));
    if (!change)
        return std::nullopt;

    FileDiff result;
    result.change = *change;
    if (const OwnedPatch patch = patchAt(diff, index)) {
        applyLineStats(patch.get(), result.change);
        result.hunks = hunksOf(patch.get());
    }
    return result;
}

CommitInfo commitInfoOf(git_commit* commit, const git_oid& id)
{
    CommitInfo info;
    info.oid = QString::fromUtf8(git_oid_tostr_s(&id));
    info.shortOid = info.oid.left(7);
    info.author = QString::fromUtf8(git_commit_author(commit)->name);
    info.time = QDateTime::fromSecsSinceEpoch(git_commit_time(commit));
    info.summary = QString::fromUtf8(git_commit_summary(commit));
    return info;
}

std::optional<std::size_t> deltaIndexOf(git_diff* diff, const QString& path)
{
    const std::size_t count = git_diff_num_deltas(diff);
    for (std::size_t i = 0; i < count; ++i) {
        const std::optional<FileChange> change = changeOf(git_diff_get_delta(diff, i));
        if (change && change->path == path)
            return i;
    }
    return std::nullopt;
}

}

struct Repository::Private {
    git_repository* repo = nullptr;

    ~Private()
    {
        if (repo)
            git_repository_free(repo);
    }
};

void initializeLibgit2()
{
    [[maybe_unused]] static const bool initialized = git_libgit2_init() >= 0;
}

Repository::Repository() : d(std::make_unique<Private>())
{
    initializeLibgit2();
}
Repository::Repository(Repository&&) noexcept = default;
Repository& Repository::operator=(Repository&&) noexcept = default;
Repository::~Repository() = default;

std::optional<Repository> Repository::open(const QString& path, QString* error)
{
    Repository repository;
    if (git_repository_open_ext(&repository.d->repo, path.toUtf8().constData(), 0, nullptr) != 0) {
        setError(error, lastGitError("cannot open repository"));
        return std::nullopt;
    }
    return std::optional<Repository>(std::move(repository));
}

QString Repository::workdir() const
{
    const char* path = git_repository_workdir(d->repo);
    if (!path)
        return {};
    QString result = QString::fromUtf8(path);
    if (result.endsWith(u'/'))
        result.chop(1);
    return result;
}

QString Repository::gitDirectory() const
{
    const char* path = git_repository_path(d->repo);
    if (!path)
        return {};
    QString result = QString::fromUtf8(path);
    if (result.endsWith(u'/'))
        result.chop(1);
    return result;
}

bool Repository::hasRef(const QString& ref) const
{
    git_reference* rawRef = nullptr;
    if (git_reference_dwim(&rawRef, d->repo, ref.toUtf8().constData()) != 0)
        return false;
    git_reference_free(rawRef);
    return true;
}

QString Repository::currentBranch() const
{
    git_reference* rawHead = nullptr;
    if (git_repository_head(&rawHead, d->repo) != 0)
        return {};
    Owned<git_reference, git_reference_free> head(rawHead);

    if (git_repository_head_detached(d->repo) == 1)
        return QString::fromUtf8(git_oid_tostr_s(git_reference_target(head.get()))).left(7);
    return QString::fromUtf8(git_reference_shorthand(head.get()));
}

std::optional<QString> Repository::mergeBase(const QString& baseRef) const
{
    git_oid base{};
    if (!mergeBaseOid(d->repo, baseRef, base))
        return std::nullopt;
    return QString::fromUtf8(git_oid_tostr_s(&base));
}

QList<FileChange> Repository::changes(const QString& baseRef, QString* error) const
{
    Comparison comparison;
    if (!compare(d->repo, baseRef, nullptr, comparison, error))
        return {};
    return changeList(comparison.diff.get());
}

std::optional<FileDiff> Repository::fileDiff(const QString& baseRef, const QString& path, QString* error) const
{
    Comparison comparison;
    if (!compare(d->repo, baseRef, &path, comparison, error))
        return std::nullopt;

    const std::optional<FileDiff> diff =
        git_diff_num_deltas(comparison.diff.get()) == 0 ? std::nullopt : fileDiffAt(comparison.diff.get(), 0);
    if (!diff) {
        setError(error, QCoreApplication::translate("Repository", "No changes in %1").arg(path));
        return std::nullopt;
    }

    FileDiff result = *diff;
    const QString basePath = result.change.kind == ChangeKind::Renamed ? result.change.oldPath : path;
    result.oldText = treeText(d->repo, comparison.baseTree.get(), basePath);
    result.newText = workdirText(workdir() + u'/' + path);
    return result;
}

QList<FileChange> Repository::changesBetween(const QString& baseRef, const QString& headRef, QString* error) const
{
    Range range;
    Owned<git_diff, git_diff_free> diff;
    if (!rangeTrees(d->repo, baseRef, headRef, range, error) || !diffRangeTrees(d->repo, range, diff, error))
        return {};
    return changeList(diff.get());
}

std::optional<FileDiff> Repository::fileDiffBetween(const QString& baseRef, const QString& headRef, const QString& path,
                                                    QString* error) const
{
    Range range;
    Owned<git_diff, git_diff_free> diff;
    if (!rangeTrees(d->repo, baseRef, headRef, range, error) || !diffRangeTrees(d->repo, range, diff, error))
        return std::nullopt;

    const std::optional<std::size_t> index = deltaIndexOf(diff.get(), path);
    const std::optional<FileDiff> found = index ? fileDiffAt(diff.get(), *index) : std::nullopt;
    if (!found) {
        setError(error, QCoreApplication::translate("Repository", "No changes in %1").arg(path));
        return std::nullopt;
    }

    FileDiff result = *found;
    const QString basePath = result.change.kind == ChangeKind::Renamed ? result.change.oldPath : path;
    result.oldText = treeText(d->repo, range.baseTree.get(), basePath);
    result.newText = treeText(d->repo, range.headTree.get(), path);
    return result;
}

QList<CommitInfo> Repository::commitsBetween(const QString& baseRef, const QString& headRef, QString* error) const
{
    git_oid base{};
    if (!commitOid(d->repo, baseRef, base)) {
        setError(error, "cannot resolve base " + baseRef);
        return {};
    }
    git_oid head{};
    if (!commitOid(d->repo, headRef, head)) {
        setError(error, "cannot resolve head " + headRef);
        return {};
    }

    git_revwalk* rawWalk = nullptr;
    if (git_revwalk_new(&rawWalk, d->repo) != 0) {
        setError(error, lastGitError("cannot start the commit walk"));
        return {};
    }
    Owned<git_revwalk, git_revwalk_free> walk(rawWalk);
    git_revwalk_sorting(walk.get(), GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME);
    if (git_revwalk_push(walk.get(), &head) != 0 || git_revwalk_hide(walk.get(), &base) != 0) {
        setError(error, lastGitError("cannot walk the commits"));
        return {};
    }

    QList<CommitInfo> result;
    git_oid id{};
    while (git_revwalk_next(&id, walk.get()) == 0) {
        git_commit* rawCommit = nullptr;
        if (git_commit_lookup(&rawCommit, d->repo, &id) != 0)
            continue;
        Owned<git_commit, git_commit_free> commit(rawCommit);
        result.append(commitInfoOf(commit.get(), id));
    }
    return result;
}

AheadBehind Repository::aheadBehind(const QString& localRef, const QString& oid) const
{
    git_oid local{};
    git_oid other{};
    if (!commitOid(d->repo, localRef, local) || !commitOid(d->repo, oid, other))
        return {};

    std::size_t ahead = 0;
    std::size_t behind = 0;
    if (git_graph_ahead_behind(&ahead, &behind, d->repo, &local, &other) != 0)
        return {};
    return AheadBehind{int(ahead), int(behind), true};
}

}
