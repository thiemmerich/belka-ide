#pragma once

#include "git/gittypes.h"

#include <QString>

#include <memory>
#include <optional>

namespace belka::git {

void initializeLibgit2();

class Repository {
public:
    static std::optional<Repository> open(const QString& path, QString* error = nullptr);

    Repository(Repository&&) noexcept;
    Repository& operator=(Repository&&) noexcept;
    ~Repository();

    QString workdir() const;
    QString currentBranch() const;
    bool hasRef(const QString& ref) const;
    QString gitDirectory() const;
    std::optional<QString> mergeBase(const QString& baseRef) const;

    QList<FileChange> changes(const QString& baseRef, QString* error = nullptr) const;
    std::optional<FileDiff> fileDiff(const QString& baseRef, const QString& path, QString* error = nullptr) const;
    QList<FileChange> changesBetween(const QString& baseRef, const QString& headRef, QString* error = nullptr) const;
    std::optional<FileDiff> fileDiffBetween(const QString& baseRef, const QString& headRef, const QString& path,
                                            QString* error = nullptr) const;
    QList<CommitInfo> commitsBetween(const QString& baseRef, const QString& headRef, QString* error = nullptr) const;
    AheadBehind aheadBehind(const QString& localRef, const QString& oid) const;

private:
    Repository();
    struct Private;
    std::unique_ptr<Private> d;
};

}
