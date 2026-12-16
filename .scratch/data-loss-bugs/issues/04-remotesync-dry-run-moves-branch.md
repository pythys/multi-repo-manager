# Remotesync dry run moves the local branch

Status: needs-triage

`sync_branch` pulls and switches branches before it checks `dry_run`
(`src/lib/command/remotesync.cpp`).

## Reproduce

1. Add a `fork` remote, commit locally and push only to `fork`.
2. Run `mrm remotesync -s origin -t fork -b master --dry-run --find <dir>`.

Actual: local `master` moves back to `origin/master`, dropping the commit
locally.

## Expected

A dry run leaves local branches, HEAD and the worktree unchanged. Fetching
remote-tracking refs is acceptable.
