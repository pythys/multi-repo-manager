# Failed fetch leaves edits in a hidden stash

Status: needs-triage

`GitManager::pull` stashes before it fetches and pops only on success
(`src/lib/vcs/git_manager.hpp`).

## Reproduce

1. Clone a repo, edit a tracked file and add an untracked one.
2. Point `origin` at a path that does not exist.
3. Run `mrm update --find <dir>`.

Actual: the worktree looks clean and the edits sit in `mrm pre-pull stash`,
which the report does not mention.

## Expected

Uncommitted edits and untracked files are still in the worktree after any
failure. Fetching before stashing fixes this case; later failures need recovery.
