# Update drops unpushed commits

Status: needs-triage

`GitManager::pull` moves the local branch to the remote commit without checking
ancestry, then force-resets the worktree (`src/lib/vcs/git_manager.hpp`, `pull`,
`set_branch_target`, `reset_worktree`).

## Reproduce

1. Clone a repo, commit locally, do not push.
2. Run `mrm update --find <dir>`.

Actual: the branch is reset to the remote, the commit survives only in the
reflog, and the exit code is 0.

## Expected

- Local ahead of remote: branch unchanged.
- Diverged: branch unchanged, repo reported as failed.
- Local behind remote: fast-forward as today.

## Notes

`sync` and `remotesync` also call `pull`. From reading, not run: `sync` treats a
local branch with no upstream as missing, so it can be force-moved too.
Decide whether `remotesync` should still reset its local branch to the source.
