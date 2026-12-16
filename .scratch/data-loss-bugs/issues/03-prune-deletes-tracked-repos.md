# Prune deletes tracked repos

Status: needs-triage

`prune_untracked_repos` compares names within one tree, then calls `remove_all`
on the whole directory (`src/lib/command/sync.cpp`).

## Reproduce: undeclared parent

1. Have repo `app` on disk with a nested repo `app/auth`.
2. Declare only `app/auth` in the config.
3. Run `mrm sync --prune-repos`.

Actual: `app` is deleted along with `auth`, and `auth` is re-cloned without its
local commits. Exit code 0.

## Reproduce: overlapping trees

1. Declare tree `p2` with `repos: []` and tree `p2/work` with repo `x`.
2. Run `mrm sync --prune-repos --root p2`.

Actual: `p2/work/x` is deleted and not re-cloned. Exit code 0.

## Expected

Prune never deletes a directory that is, or contains, a repo declared in any
tree, including trees excluded by `--root`.
