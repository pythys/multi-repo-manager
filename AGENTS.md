# AGENTS

**mrm (multi-repo-manager)** is a C++ project built with CMake and orchestrated
by Make. List targets with `make help`

## Development Flow

Run in order:

1. `make clean`
2. `make build`
3. `make lint`
4. `make test`
5. Fix failures
6. `make scan` (slow ~ 1-5 minutes)
7. Repeat until complete

- Do not run `make clean build` as it leads to race conditions.

## Notes for Agents

- Commit only on branches you create, never on master or a maintainer's
  branch, and never push. Maintainers squash your branch into theirs with
  their own message.
- Write tests for critical functionality without breaking public signatures.
- Do not inline yaml in testing code, instead use well named scenario files.
- Keep documentation in "/docs" in sync with code changes.
- Library source code used in this project can be found at ~/.conan2/p.
- Prefer terse, functional and portable (linux, macos, windows) code.
- Avoid code comments.
- Trim trailing whitespace.
- Use "master" not "main" as the default branch.

## Agent skills

### Issue tracker

Issues and specs are local markdown files under `.scratch/<feature>/`. See
`docs/agents/issue-tracker.md`.

### Triage labels

The five default roles, recorded as a `Status:` line in each issue file. See
`docs/agents/triage-labels.md`.

### Domain docs

Single-context: `GLOSSARY.md` and `docs/adr/` at the repo root. See
`docs/agents/domain.md`.
