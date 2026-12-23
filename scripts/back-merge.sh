#!/usr/bin/env bash
# Prepares back-merge/<version>: dev with main merged in. Prints branch= and conflict= for the workflow.
set -euo pipefail

if git merge-base --is-ancestor origin/main origin/dev; then
    echo "main is already in dev" >&2
    exit 0
fi

version=$(git show origin/main:CMakeLists.txt | sed -n 's/^project(.* VERSION \([0-9.]*\).*/v\1/p')
branch="back-merge/${version:-main}-$(git rev-parse --short origin/main)"
export GIT_AUTHOR_NAME="github-actions[bot]" GIT_COMMITTER_NAME="github-actions[bot]"
export GIT_AUTHOR_EMAIL="41898282+github-actions[bot]@users.noreply.github.com"
export GIT_COMMITTER_EMAIL="$GIT_AUTHOR_EMAIL"

# The squash in main repeats commits that dev already has; "ours" avoids false conflicts.
strategy=()
main_tree=$(git rev-parse 'origin/main^{tree}')
for release in $(git for-each-ref --format='%(refname)' 'refs/remotes/origin/release/v*'); do
    if [ "$(git rev-parse "$release^{tree}")" = "$main_tree" ] && git merge-base --is-ancestor "$release" origin/dev; then
        strategy=(-s ours)
        break
    fi
done

git checkout -q -B "$branch" origin/dev
conflict=false
if ! git merge -q --no-ff "${strategy[@]}" origin/main -m "Back-merge main (${version:-main})" >&2; then
    git merge --abort
    git reset -q --hard origin/main
    conflict=true
fi
echo "branch=$branch"
echo "conflict=$conflict"
