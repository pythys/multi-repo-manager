# usage

## help

```sh
mrm --help
mrm <command> --help
```

## command aliases

All commands support 2-letter aliases for brevity: `sy` (sync), `ls` (list),
`fn` (find), `di` (diff), `st` (status), `up` (update), `rs` (remotesync),
`ex` (exec), `in` (init), `co` (completion)

```sh
mrm sy             # same as: mrm sync
mrm st --modified  # same as: mrm status --modified
```

## sync

Clone and synchronize repositories from config.

```sh
mrm sync
mrm sync --config myrepos.yml
mrm sync --config myrepos.yml --jobs 12
mrm sync --config myrepos.yml --prune
mrm sync --config myrepos.yml --root "client*"
mrm sync --config myrepos.yml --prune --dry-run
```

Behavior:

- reads the config and the disk, decides every change, then applies the changes;
  `--dry-run` prints them instead
- clones missing repos from their `origin`
- adds missing remotes and updates changed remote URLs
- creates missing branches from their remote, and fails when the remote does not
  have the branch
- never moves an existing branch; at most its upstream is set. Only the default
  branch of a repository cloned in the same run starts at the commit of its
  configured remote, which may differ from `origin`
- switches to the branch with `is_current: true`. The repository fails and keeps
  its branch, files and index when the switch would overwrite an edited,
  untracked or ignored file, a merge, rebase or similar is in progress, the
  branch is checked out in another worktree, or a detached `HEAD` has commits
  that no branch, tag or remote-tracking ref contains
- leaves a repository untouched when its config entry cannot be applied, for
  example a missing repo without an `origin`
- finishes a parent repository before its children start, also when they are
  declared in different trees. The children of a failed parent are still synced,
  but when neither the parent nor the child is on disk the child is not cloned
  and fails with ``Skipped: parent `<name>` could not be cloned``
- syncs a repository declared twice, through names or trees that resolve to the
  same path, only once; the second declaration fails with
  ``Already declared as `<root>/<name>` ``

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--find <path>` (`-f`): discover repos, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--name <pattern>` (`-n`): filter by repo name, see [filtering](#filtering)
- `--jobs <n>` (`-j`): max concurrent operations, see
  [concurrency](#concurrency)
- `--timeout <seconds>` (`-T`): network operation timeout in seconds (default:
    300, 0 = disabled)
- `--prune-remotes` (`-R`): remove remotes not declared in config
- `--prune-branches` (`-B`): remove local tracked branches not declared in
  config
- `--prune-repos` (`-P`): remove repository directories not declared in config
- `--prune` (`-p`): enable `--prune-remotes`, `--prune-branches`, and
  `--prune-repos`
- `--dry-run` (`-d`): print what sync would do without changing anything, see
  [sync dry run](#sync-dry-run)
- `--quiet` (`-q`): suppress mrm status output, see [quiet mode](#quiet-mode)

Notes:

- all prune options are opt-in
- when pruning branches, the checked-out branch is never deleted; other branches
  are deleted even with unpushed commits
- an empty `branches` list leaves the branches of a repository alone, even with
  `--prune-branches`
- pruning branches skips the default branch of a repository cloned in the same
  run; the next run prunes it when it is not in the config
- when pruning repos, entire repository directories are deleted from disk, even
  with unpushed or uncommitted work
- a directory that is, or contains, a repository declared in any tree is never
  deleted, including trees excluded by `--root` and repositories reached through
  symbolic links
- a directory is also kept when it contains the config file in use, or the
  history of a declared repository: its git directory, the main repository of a
  linked worktree, or objects borrowed through alternates
- keeping an undeclared repository for these reasons prints a warning and does
  not affect the exit code
- `--prune-repos` exits `1` and changes nothing when a tree in scope has no
  `repos`, because every repository under its root would be deleted; write
  `repos: []` if that is meant
- does not support `--find` (requires parent/child dependencies from config)

See [output modes](#output-modes) for terminal-specific formatting.

### sync dry run

`--dry-run` prints the plan as plain text, also in a terminal. It fetches
nothing and changes no file, branch or git config, so a problem that only a
fetch or clone can reveal is not reported. For example, with `--prune-repos`:

```text
work/app
  change remote `origin` to git@github.com:org/app.git
  create branch `dev` tracking `origin/dev`
  switch to branch `master`
  keep branch `old`: not in config
work/tool
  clone git@github.com:org/tool.git
delete repo `work/obsolete`
keep repo `work/plugins`: contains `work/plugins/auth`
```

- repositories without changes are not listed
- prints `Nothing would change` when that is the case, except with `--quiet`
- exits `0`, or `1` when the plan has an error, such as a repository to clone
  without an `origin` or one that is declared twice; errors are part of the
  printed plan

## list

Display repositories in table format.

```sh
mrm list
mrm list --config myrepos.yml
mrm list --config myrepos.yml --root "fork*"
mrm list --config myrepos.yml --name "*frontend*"
mrm list --find myrepos
```

Output columns:

- ROOT: tree root path
- NAME: repository name
- REMOTES: count of configured remotes
- BRANCHES: count of local branches
- CURRENT: currently checked-out branch name

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--find <path>` (`-f`): discover repos, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--name <pattern>` (`-n`): filter by repo name, see [filtering](#filtering)
- `--mindepth <N>` (`-l`): minimum repository depth, see [filtering](#filtering)
- `--maxdepth <N>` (`-L`): maximum repository depth, see [filtering](#filtering)
- `--quiet` (`-q`): suppress mrm status output, see [quiet mode](#quiet-mode)

See [output modes](#output-modes) for terminal-specific formatting.

## find

Scan directories for repositories and generate config.

```sh
mrm find myrepos
mrm find myrepos --save
mrm find myrepos --save myrepos.yml
# or
mrm find myrepos > myrepos.yml
# multiple roots in one config
mrm find client fork personal --save myrepos.yml
```

Behavior:

- scans specified paths for Git repositories (`.git` directories)
- skips symbolic links to avoid discovering the same repository through aliases
- a path that is itself a repository is included, recorded with `name: .`
- outputs YAML config to stdout or saves to file
- each path becomes one `tree.root` in the generated config
- `--save` writes relative roots relative to the directory of the saved file, so
  `mrm find work --save team/mrm.yml` records `../work`; absolute roots stay
  absolute, and output without `--save` keeps the paths as given
- exits `1` with a message on stderr when the file cannot be written
- records repository names, remotes, and local branches with upstream tracking

Options:

- `--save` (`-s`): save to file instead of stdout (default: `mrm.yml`)
- `--mindepth <N>` (`-l`): minimum depth of repositories to record;
    `--mindepth 1` excludes the search path itself while keeping nested
    repositories
- `--maxdepth <N>` (`-L`): maximum depth of repositories to record;
    `--maxdepth 0` keeps only the search path itself; default is unlimited

Depth is repository hierarchy depth, not directory depth. If the searched path
is a repository it has depth `0`; repositories nested anywhere beneath it have
depth `1`; repositories nested beneath those have depth `2`; intermediate
non-repository directories do not count. If the searched path is not a
repository, the outermost repositories below it have depth `1`. Both bounds are
inclusive.

Recommended workflow:

- make changes in repositories first (remotes, branches, layout)
- regenerate config with `mrm find -s`

## diff

Show a git-style diff from the config file as written to the config that
`mrm find --save` would write now. It is read-only.

```sh
mrm diff
mrm diff --config myrepos.yml
mrm diff --config myrepos.yml --maxdepth 1
mrm diff | git apply
```

Behavior:

- scans each tree root declared in the config, resolving relative roots as
  described in [source options](#source-options)
- lines starting with `-` are in the config file only; lines starting with `+`
  are on disk only
- compares the exact text, so comments, custom ordering, and hand formatting
    show as changes
- keeps tree roots as written; a tree root missing from disk shows all its
  repositories as removed
- compares only what the config can record: repositories, remotes, and local
  branches with upstream tracking
- prints nothing when there are no differences

The output is a unified diff that `git apply` accepts. Run both commands from
the same directory. When the config file is outside the current directory, the
headers hold only its file name, so apply the patch from the directory of the
config file instead:

```sh
mrm diff --config ../mrm.yml | (cd .. && git apply)
```

Each hunk heading names the repository of the first changed line:

```diff
--- a/mrm.yml
+++ b/mrm.yml
@@ -4,7 +4,7 @@ work/api
       - name: api
         remotes:
           - name: origin
-            url: https://example.com/api.git
+            url: https://example.com/new-api.git
         branches:
           - name: master
             remote: origin
```

The heading is the tree root alone when the line is in a tree but in no
repository, and is absent when the line is in no tree.

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--mindepth <N>` (`-l`): minimum depth of repositories to scan on disk
- `--maxdepth <N>` (`-L`): maximum depth of repositories to scan on disk

The depth options work as in [find](#find) and never filter the config side, so
declared repositories outside the range show as removed.

Exit codes:

- `0` with or without differences
- `1` with a message on stderr and no diff when the config is missing,
    malformed, or has no `trees` sequence, or when a repository on disk cannot
    be read

See [output modes](#output-modes) for when the output is colored.

## status

Show working tree status for repositories.

```sh
mrm status
mrm status --config myrepos.yml
mrm status --config myrepos.yml --jobs 12
mrm status --config myrepos.yml --root "fork*"
mrm status --config myrepos.yml --name "*frontend*"
mrm status --find ~/projects
```

Behavior:

- reports uncommitted changes in each repository
- shows staged changes ready for commit
- shows unstaged changes in working tree
- highlights conflicted files

Output includes:

- staged: new, modified, deleted, renamed, type-changed
- unstaged: new, modified, deleted, renamed, type-changed
- conflicted

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--find <path>` (`-f`): discover repos, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--name <pattern>` (`-n`): filter by repo name, see [filtering](#filtering)
- `--jobs <n>` (`-j`): max concurrent operations, see
  [concurrency](#concurrency)
- `--mindepth <N>` (`-l`): minimum repository depth, see [filtering](#filtering)
- `--maxdepth <N>` (`-L`): maximum repository depth, see [filtering](#filtering)
- `--modified` (`-m`): show only repositories with changes
- `--quiet` (`-q`): suppress mrm status output, see [quiet mode](#quiet-mode)

See [output modes](#output-modes) for terminal-specific formatting.

## update

Fast-forward the current branch of each repository to its upstream, like
`git pull --ff-only`.

```sh
mrm update
mrm update --config myrepos.yml
mrm update --config myrepos.yml --jobs 12
mrm update --config myrepos.yml --root "client*"
mrm update --config myrepos.yml --name "*backend*"
mrm update --find ~/projects
```

Behavior:

- fetches the upstream of the current branch, then fast-forwards when the branch
  is behind it
- keeps unrelated edits, staged changes, untracked files and nested repositories
- leaves a branch that is up to date or ahead unchanged, and says so
- fails and changes nothing when the branch has diverged, its upstream is
  missing, a merge or similar operation is in progress, or incoming changes
  would overwrite an edited, untracked or ignored file
- never stashes
- does not check out submodules, and keeps the directory of a submodule removed
  upstream

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--find <path>` (`-f`): discover repos, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--name <pattern>` (`-n`): filter by repo name, see [filtering](#filtering)
- `--jobs <n>` (`-j`): max concurrent operations, see
  [concurrency](#concurrency)
- `--mindepth <N>` (`-l`): minimum repository depth, see [filtering](#filtering)
- `--maxdepth <N>` (`-L`): maximum repository depth, see [filtering](#filtering)
- `--timeout <seconds>` (`-T`): network operation timeout in seconds (default:
    300, 0 = disabled)
- `--quiet` (`-q`): suppress mrm status output, see [quiet mode](#quiet-mode)

See [output modes](#output-modes) for terminal-specific formatting.

## remotesync

Synchronize branches between remotes.

```sh
mrm remotesync --source upstream --target origin --branch master
mrm remotesync --config myrepos.yml --source upstream --target origin --branch master
mrm remotesync --config myrepos.yml --source upstream --target origin --branch master --jobs 12
mrm remotesync --config myrepos.yml --source upstream --target origin --branch master --branch develop --dry-run
mrm remotesync --find ~/forks --source upstream --target origin --branch master
```

Behavior:

- syncs only explicitly selected `--branch` values
- fetches the branch from both remotes, then pushes the source commit straight
  to the target branch, creating it when the target does not have it
- never touches local branches, `HEAD`, staged changes or files, so repositories
  with uncommitted changes sync too
- if the source remote is reachable but lacks the branch, pushes the local
  branch of that name instead; without one, skips the branch with a warning
- never force-pushes: a target that is ahead or diverged fails
- an unreachable remote or a refused push also fails; the other branches still
  run, but the repository ends `FAILED` and the command exits `1`
- `--dry-run` fetches and compares, but never pushes

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--find <path>` (`-f`): discover repos, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--name <pattern>` (`-n`): filter by repo name, see [filtering](#filtering)
- `--jobs <n>` (`-j`): max concurrent operations, see
  [concurrency](#concurrency)
- `--mindepth <N>` (`-l`): minimum repository depth, see [filtering](#filtering)
- `--maxdepth <N>` (`-L`): maximum repository depth, see [filtering](#filtering)
- `--timeout <seconds>` (`-T`): network operation timeout in seconds (default:
    300, 0 = disabled)
- `--source <remote>` (`-s`): source remote name (required)
- `--target <remote>` (`-t`): target remote name (required)
- `--branch <name>` (`-b`): branch to sync (repeatable, required)
- `--dry-run` (`-d`): report what would be pushed without changing remotes
- `--quiet` (`-q`): suppress mrm status output, see [quiet mode](#quiet-mode)

See [output modes](#output-modes) for terminal-specific formatting.

## exec

Execute arbitrary commands in repositories with context substitution.

```sh
# VCS commands (must specify full command)
mrm exec --command "git remote get-url origin"
mrm exec --config myrepos.yml --command "git status -sb"
mrm exec --find ~/projects --name "*api*" --command "git log --oneline -5"

# Arbitrary commands with placeholders
mrm exec --command "echo {name}: repo at {path}"
mrm exec --command "du -sh {path}"
mrm exec --command "find {path} -name '*.cpp' -type f"
mrm exec --command "wc -l {path}/src/**/*.cpp"
mrm exec --command "tar -czf /backup/{name}.tar.gz -C {root} {name}"

# Parallel execution
mrm exec --config myrepos.yml --command "git fetch --all" --jobs 12
```

Behavior:

- runs command in each targeted repository path
- substitutes placeholders with repository context before execution
- displays command output to stdout/stderr
- never runs the command for a repository whose directory is missing; that
  repository fails

Placeholders:

- `{path}`: full absolute path to repository (e.g.,
    `/home/user/projects/my-app`)
- `{name}`: repository name only (e.g., `my-app`)
- `{root}`: full absolute path to the tree root (e.g., `/home/user/projects`)

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--find <path>` (`-f`): discover repos, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--name <pattern>` (`-n`): filter by repo name, see [filtering](#filtering)
- `--jobs <n>` (`-j`): max concurrent operations, see
  [concurrency](#concurrency)
- `--mindepth <N>` (`-l`): minimum repository depth, see [filtering](#filtering)
- `--maxdepth <N>` (`-L`): maximum repository depth, see [filtering](#filtering)
- `--command <cmd>`: command to execute (required)
- `--quiet` (`-q`): suppress mrm status output, see [quiet mode](#quiet-mode)

See [output modes](#output-modes) for terminal-specific formatting.

## init

Initialize a new mrm workspace with recommended structure.

```sh
mkdir my-repos
cd my-repos
mrm init
```

Behavior:

- creates `README.md` with workspace documentation
- creates empty `mrm.yml` with usage instructions
- creates repositories directory (default: `r/`)
- initializes git repository
- adds repositories directory to `.gitignore`
- requires empty directory (no existing `mrm.yml` or `.git`)

Options:

- `--repos-path <path>`: repositories directory name (default: `r`)

Errors:

- fails if `mrm.yml` already exists
- fails if `.git` already exists
- fails if git command is not available

After initialization:

1. Clone repositories into the repos directory
2. Run `mrm find <repos-path> --save` to generate config
3. Commit `mrm.yml` to track your workspace

See [quick start](guides/quickstart.md) for a complete workflow example.

## source options

Commands that operate on repositories support two mutually exclusive source
options. `sync` and `diff` support `--config` only:

### --config (default)

```sh
mrm status --config myrepos.yml
mrm update  # uses mrm.yml by default
mrm sync --config git@github.com:org/infra.git//mrm.yml
```

Load repository configuration from YAML file:

- default: `mrm.yml` in current directory
- short form: `-c`
- supports [filtering](#filtering) to target subset of repos, except in `diff`
- accepts a git repository reference, see [remote config](#remote-config)
- relative roots resolve from the directory of the config file, whatever the
  current directory is; reports show the root as written in the config
- an invalid config (malformed YAML or no `trees` sequence) makes every command
  exit `1` with a message on stderr before doing anything; `trees: []` is valid

### remote config

`--config` accepts a git repository reference so the config can live in a repo
and be shared across a team. mrm shallow-clones the repo and reads the file out
of it, using the same transports and SSH authentication as repository cloning
(see [SSH authentication](#ssh-authentication)). This works with any git host
(GitHub, GitLab, Bitbucket, self-hosted) over SSH or HTTPS, public or private.

Syntax: `<repo-url>//<path-in-repo>[?ref=<ref>]`

- `<repo-url>`: any URL mrm can clone (`git@host:org/repo.git`,
  `https://host/org/repo.git`, `ssh://...`)
- `//`: separates the repo URL from the file path inside it
- `<path-in-repo>`: path to the YAML file within the repository
- `?ref=<ref>`: optional branch, tag, or commit (defaults to the repo's default
  branch)

```sh
# SSH (uses ssh-agent or ~/.ssh keys, supports private repos)
mrm sync --config git@github.com:org/infra.git//mrm.yml

# HTTPS
mrm sync --config https://github.com/org/infra.git//config/mrm.yml

# Pin a branch, tag, or commit
mrm sync --config git@gitlab.com:org/infra.git//mrm.yml?ref=stable
```

Notes:

- works for any command that accepts `--config`
- relative roots resolve from the current directory
- the file path is relative to the repository root; `..` and absolute paths are
  rejected
- private repos work whenever `git clone` of that repo would work for you

### --find (adhoc)

```sh
mrm status --find ~/projects
mrm update --find ~/work ~/personal --jobs 8
```

Discover repositories by scanning directories:

- scans specified paths for Git repositories (`.git` directories)
- a path that is itself a repository is included, recorded with `name: .`
- creates in-memory structure equivalent to config file
- each path becomes one tree root, resolved from the current directory; a path
  passed twice is used once
- records remotes and local branches with upstream tracking
- repeatable: `--find ~/work --find ~/personal`
- short form: `-f`
- `--mindepth <N>` (`-l`): minimum discovery depth; `--mindepth 1` excludes the
  search path itself while keeping nested repositories
- `--maxdepth <N>` (`-L`): maximum discovery depth; `--maxdepth 0` keeps only
  the search path itself; default is unlimited
- depth counts enclosing repositories, not directories: a repository at the
  search path is `0`, repositories nested anywhere beneath it are `1`, and so
  on; intermediate non-repository directories do not count
- if the search path is not a repository, its outermost repositories are `1`
- both bounds are inclusive
- the same depth filters also apply to repositories loaded from a config file,
  see [filtering](#filtering), except in `diff`, where they limit the disk scan
- supports [filtering](#filtering) to target subset of repos
- `sync` and `diff` do not support it as they require a yaml file

## filtering

Most commands support filtering to target specific repositories:

```sh
# Filter by tree root
mrm status --config myrepos.yml --root "client*"

# Filter by repo name
mrm update --config myrepos.yml --name "*frontend*"

# Combine filters
mrm status --find ~/work ~/personal --root "*work" --name "*api*"

# Multiple patterns (OR logic)
mrm exec --config myrepos.yml --name "*react*" --name "*vue*" --command "fetch --all"
```

Filter options:

- `--root <pattern>` (`-r`): filter by tree root (top-level directories),
    matched against the root as written in the config or passed to `--find`
- `--name <pattern>` (`-n`): filter by repository name
- `--mindepth <N>` (`-l`): minimum repository depth
- `--maxdepth <N>` (`-L`): maximum repository depth

`sync` supports `--root` only. `find` and `diff` support the depth options only,
and apply them to the disk scan.

Depth counts enclosing repositories, not directories. For repositories loaded
from a config file, enclosing repositories are determined by repository name
prefixes within the same tree. A repository at the tree root has depth `0`; if
the tree has no root repository, its outermost repositories have depth `1`.
Both bounds are inclusive.

Pattern syntax:

- `*`: matches any characters
- `?`: matches single character
- case-sensitive matching
- both options are repeatable and combine with OR logic

Filter behavior:

- filters apply sequentially: `--root` first, then `--name`
- empty trees are pruned after filtering
- no match results in empty operation (not an error)

## concurrency

Commands that perform operations on multiple repositories support the `--jobs`
flag:

```sh
mrm sync --jobs 12
mrm status --config myrepos.yml --jobs 8
mrm update --config myrepos.yml --jobs 8
mrm remotesync --find ~/forks --source upstream --target origin --branch master --jobs 4
mrm exec --config myrepos.yml --command "git fetch --all" --jobs 12
```

Options:

- `--jobs <n>` (`-j`): max concurrent repository operations
- `--jobs 0` (default): uses built-in fallback value

Notes:

- larger values can speed up operations on multiple repositories
- may increase load on disk/network resources
- applies to: `sync`, `status`, `update`, `remotesync`, `exec`
- a failed repository does not stop unrelated ones: its reason is in the report
  and the command exits `1`

## output modes

Commands auto-select output mode based on terminal state:

Interactive terminal (TTY):

- `sync`, `update`, `remotesync`: live TUI with progress tracking (FTXUI)
- `status`: colored phase and message output
- `list`: colored table output
- `diff`: colored unified diff
- `exec`: colored command output

Non-interactive (piped/redirected):

- `sync`, `update`, `remotesync`: plain text summary report at completion
- `status`: plain text phase and message output
- `list`: plain text table output
- `diff`: plain unified diff
- `exec`: plain text command output

`diff` looks only at stdout to detect a terminal, and prints plain output when
`NO_COLOR` is non-empty or `TERM` is `dumb`.

TUI controls:

- arrow keys: scroll up/down
- mouse wheel: scroll up/down
- after completion, final plain text report is printed

### quiet mode

Pass `--quiet` (`-q`) to any command that uses the shared progress output
(`sync`, `list`, `status`, `update`, `remotesync`, `exec`) to remove the mrm
report framing:

- forces plain text output instead of the TUI
- omits report headers, tree roots, phase lines, and progress messages
- `exec`, `status`, and `update` print only command or status output
- `remotesync` prints only branch result lines
- `list` prints the table or summary without the `mrm list` title
- `sync` prints nothing on success; with `--dry-run` it still prints the plan
- warnings and errors are still written to stderr with the repository path
- exit codes are unchanged

Example:

```sh
mrm exec --quiet --command "echo {path}"
```

## SSH authentication

SSH auth fallback order:

1. ssh-agent
2. key files under `~/.ssh` (all private keys, tried in filename order)

If using agent:

```sh
ssh-add ~/.ssh/id_ed25519
```

## shell completion

Shell completion is a one-time setup. Add to your shell config:

zsh:

```sh
echo 'source <(mrm completion zsh)' >> ~/.zshrc
```

bash:

```sh
echo 'source <(mrm completion bash)' >> ~/.bashrc
```

Repeatable positional arguments complete multiple values, so tab completion
works for each path in `mrm find one two three`.

## guides

- [Quick Start](guides/quickstart.md)
- [Fork Sync Guide](guides/remotesync-forks.md)
- [Nested Repos Guide](guides/nested-repos.md)
- [Best Practices](guides/best-practices.md)

## schema reference

- [YAML Schema](yaml-schema.md)
