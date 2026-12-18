# Implement the diff command

Status: resolved

Implement [the spec](../spec.md) in full.

## Acceptance criteria

- Keep rendering separate from disk access, so headings, colour and patch text
  can be tested from two strings.
- Tests use scenario files for YAML and cover:
  - no output right after `find --save`
  - a repo on disk but not in the config, and the reverse
  - a changed remote URL, branch set and current branch
  - hand-written formatting and comments shown as changes
  - both depth flags
  - hunk headings, including a removed repo that follows another repo
  - coloured and plain output
  - each error in the spec
- Shell completion offers the command and its options.
- `docs/usage.md` documents the command and its alias, with sections that list
  which commands support an option kept accurate.
- `make build`, `make lint`, `make test` and `make scan` pass.

## Answer

Implemented in `8a54c7b`, with review fixes in `ec53378`. Configs outside the
current directory use only the file name in patch headers, so the patch applies
from the config's own directory.
