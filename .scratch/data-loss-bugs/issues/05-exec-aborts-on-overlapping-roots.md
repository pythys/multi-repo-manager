# Exec aborts when tree roots overlap

Status: needs-triage

`plan_exec` discards the tree root and repo name, and `parse_repo_path` guesses
them back from the first matching prefix (`src/lib/command/exec.cpp`). A wrong
guess throws on a pool thread with nothing to catch it.

## Reproduce

1. Declare tree `wc` with `repos: []` and tree `wc/inner` with repo `r`.
2. Run `mrm exec -m pwd`.

Actual: the process aborts with `Repo not found`, exit code 134.

## Expected

The command runs and is reported under `wc/inner`. Carry the root and name in
the plan item and delete `parse_repo_path`.
