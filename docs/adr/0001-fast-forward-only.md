# Fast-forward only

mrm only ever moves an existing local branch by fast-forward, and never stashes.
Force-moving branches and stashing edits lost users' commits and hid their
uncommitted work, so when a fast-forward is impossible or would overwrite local
edits, mrm leaves the repo untouched and reports a failure.

## Consequences

- `update` fails on a diverged branch, and when incoming changes touch edited
  files, even where a stash and merge might have succeeded.
- `sync` creates missing branches but never moves existing ones. The branch that
  its own clone has just created is not an existing one: it starts at the commit
  of its configured remote.
- `remotesync` pushes from remote to remote without touching local branches.
