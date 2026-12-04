#!/usr/bin/env bash
# Picks the folder whose code "make build", "make run" and "make play" use:
# the main branch's.  On that branch (or a detached HEAD at its tip) it is
# the clone itself; on any other branch it is a separate worktree of the
# branch, detached at its tip, so the clone's own branch, its uncommitted
# changes and its build folder are left alone.  Prints the folder.
#
#   scripts/make-main.sh prepare <branch> <worktree>
#       creates the worktree, or moves it to the branch's tip; refuses when
#       the worktree has changes of its own
#   scripts/make-main.sh where <branch> <worktree>
#       the folder as it is, without creating or moving the worktree
#   scripts/make-main.sh remove <branch> <worktree>
#       removes the worktree (git refuses when it has changes)
#
# Linux only (the Makefile's helper); the Windows build does not use it.
set -euo pipefail

die() { echo "make-main: $*" >&2; exit 1; }

[ $# -eq 3 ] || die "usage: $0 prepare|where|remove <branch> <worktree>"
action=$1 branch=$2 wt=$3

top=$(git rev-parse --show-toplevel) || die "not inside a git clone"
tip=$(git rev-parse --verify -q "refs/heads/$branch^{commit}") \
    || die "no local branch '$branch'"
common=$(cd "$(git rev-parse --git-common-dir)" && pwd -P)

# Is `$1' a worktree of this clone?
own_worktree() {
    [ -d "$1" ] || return 1
    local c
    c=$(git -C "$1" rev-parse --git-common-dir 2>/dev/null) || return 1
    c=$(cd "$1" && cd "$c" && pwd -P) || return 1
    [ "$c" = "$common" ] && [ "$(git -C "$1" rev-parse --show-toplevel)" = "$(cd "$1" && pwd -P)" ]
}

if [ "$action" = remove ]; then
    own_worktree "$wt" || die "$wt is not a worktree of this clone"
    git worktree remove "$wt"
    exit 0
fi

current=$(git symbolic-ref --short -q HEAD || true)
if [ "$current" = "$branch" ] \
        || { [ -z "$current" ] && [ "$(git rev-parse HEAD)" = "$tip" ]; }; then
    echo "$top"
    exit 0
fi

case $action in
where)
    own_worktree "$wt" \
        || die "no worktree of '$branch' at $wt: run 'make build' first"
    ;;
prepare)
    if [ -e "$wt" ]; then
        own_worktree "$wt" || die "$wt exists and is not a worktree of this clone"
        changes=$(git -C "$wt" status --porcelain --untracked-files=normal)
        if [ -n "$changes" ]; then
            echo "make-main: the worktree $wt has changes; commit them on a branch or discard them:" >&2
            echo "$changes" >&2
            exit 1
        fi
        git -C "$wt" checkout --detach --quiet "$branch"
    else
        git worktree prune
        echo "make-main: creating the worktree of '$branch' at $wt (its first build is a full one)" >&2
        git worktree add --detach --quiet "$wt" "$branch"
    fi
    echo "make-main: building '$branch' at $(git -C "$wt" log -1 --format='%h %s') in $wt" >&2
    ;;
*)
    die "unknown action '$action'"
    ;;
esac
echo "$(cd "$wt" && pwd -P)"
