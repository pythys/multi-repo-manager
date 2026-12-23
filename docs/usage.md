# usage

## help

```sh
mrm --help
mrm <command> --help
```

Give exactly one command per invocation: `mrm list status` is rejected before
anything runs. `mrm` without arguments prints the help. Options that take
several values, such as `--find` and `--root`, read every following word up to
the next option as a value, also when it is the name of a command. See
[exit codes](#exit-codes) for what a rejected command line returns.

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
- never clones over a repository that is on disk but cannot be opened, for
  example because of a corrupt `.git/config`, another owner or a broken symbolic
  link in its path. It fails with the reason, in a dry run too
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
  example a missing repo without an `origin`, or a remote with an empty `url`
  that is not on disk or has a URL there
- finishes a parent repository before its children start, also when they are
  declared in different trees. The children of a failed parent are still synced,
  but when neither the parent nor the child is on disk the child is not cloned
  and fails with ``Skipped: parent `<name>` could not be cloned``. That includes
  a parent in a tree excluded by `--root`, in a dry run too
- syncs a directory declared twice only once, see
  [directories declared twice](#directories-declared-twice)
- fails a repository that appeared on disk or disappeared from it after the sync
  was planned

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--jobs <n>` (`-j`): max concurrent operations, see
  [concurrency](#concurrency)
- `--timeout <seconds>` (`-T`): how long a server may stay silent (default: 300,
  0 = no limit, negative values are rejected), see
  [network timeout](#network-timeout)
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
    deleted, including trees excluded by `--root` and repositories reached
    through symbolic links or a different spelling of the path. This is checked
    again right before each deletion
- a directory is also kept when it contains the config file in use, or the
  history of a declared repository: its git directory, the main repository of a
  linked worktree, or objects borrowed through alternates
- keeping an undeclared repository for these reasons prints a warning and does
  not affect the exit code
- when a declared repository in any tree is on disk but cannot be opened,
  `--prune-repos` deletes no repository, names the one it could not read and
  exits `1`, because the history it depends on is unknown
- `--prune-repos` exits `1` and changes nothing when a tree in scope has no
  `repos`, because every repository under its root would be deleted; write
  `repos: []` if that is meant
- does not support `--find`, `--name` or the depth options: the config decides
  what belongs on disk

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
mrm list --summary
```

With `--config`, the table shows what the config declares. It does not look at
the disk, so a declared repository that is missing there is listed too. With
`--find`, it shows what is on disk.

Output columns:

- ROOT: tree root, as written in the config or passed to `--find`
- NAME: repository name, relative to the root
- REMOTES: number of remotes
- BRANCHES: number of branches in the config or, with `--find`, of local
  branches with an upstream
- CURRENT: the branch with `is_current: true` or, with `--find`, the checked-out
  branch; empty when that branch has no upstream

`--summary` prints one line per tree instead, with the number of its
repositories, and a total. When nothing is left to list, the command exits `0`
and prints `No repositories found.`, or `No trees found.` with `--summary`.

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--find <path>` (`-f`): discover repos, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--name <pattern>` (`-n`): filter by repo name, see [filtering](#filtering)
- `--mindepth <N>` (`-l`): minimum repository depth, see [filtering](#filtering)
- `--maxdepth <N>` (`-L`): maximum repository depth, see [filtering](#filtering)
- `--summary` (`-s`): show the number of repositories in each tree
- `--quiet` (`-q`): suppress mrm status output, see [quiet mode](#quiet-mode)

See [output modes](#output-modes) for terminal-specific formatting.

## find

Scan directories for repositories and generate config.

```sh
mrm find
mrm find myrepos
mrm find myrepos --save
mrm find myrepos --save myrepos.yml
# or
mrm find myrepos > myrepos.yml
# multiple roots in one config
mrm find client fork personal --save myrepos.yml
```

Behavior:

- scans the given paths, or the current directory (`.`) when none is given, for
  Git repositories (`.git` directories)
- does not list bare repositories, or linked worktrees and submodules, whose
  `.git` is a file
- skips symbolic links to avoid discovering the same repository through aliases
- a path that is itself a repository is included, recorded with `name: .`
- outputs YAML config to stdout or saves to file
- each path becomes one `tree.root` in the generated config; the same path given
  twice, however spelled, becomes one
- lists each repository once when paths overlap, under the deepest path that
  contains it: `mrm find . r` lists `r/app` as `app` in the tree `r`. When the
  depth options exclude it there but not in a path further out, it is listed in
  that one
- `--save` writes relative roots relative to the directory of the saved file, so
  `mrm find work --save team/mrm.yml` records `../work`; absolute roots stay
  absolute, and output without `--save` keeps the paths as given
- exits `1` with a message on stderr, prints no config, and leaves an existing
  file unchanged when a path is missing or is not a directory that can be
  listed, when a repository under it cannot be read, or when the scan fails;
  repair the repository or leave it out with the depth options
- prints a warning on stderr and carries on when a directory below the path
  cannot be listed and is not known to be a repository
- `--save` over an existing config fails like that too when a repository it
  declares under the given paths cannot be read. Otherwise the saved config
  would lose that repository, and `mrm sync --prune` would delete it. When the
  existing config is invalid, `--save` fails if any directory cannot be listed,
  because the config may declare a repository there
- `--save` replaces the file only when the new one is written in full. When it
  cannot be written, for example on a full disk, `find` exits `1` with a message
  on stderr and the old file is unchanged. The file keeps its permissions, and a
  symbolic link to it stays a link
- records repository names, remotes, and local branches with upstream tracking
- records remote URLs as written in the git config, before any `insteadOf`; the
  `url` of a remote with only a `pushurl` is `""`

Options:

- `--save [file]` (`-s`): save to a file instead of stdout; without a file name,
  to `mrm.yml`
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
- regenerate config with `mrm find <roots> --save`, naming every root again:
  `mrm find --save` alone records the single root `.`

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
- lists each repository once when tree roots overlap, by the same rule as
  [find](#find)
- exits `1` with a message on stderr when a repository under a root cannot be
  read or the scan fails; a directory that cannot be listed prints a warning
  unless the config declares a repository in it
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
    [invalid](yaml-schema.md#invalid-configs) or
    [declares a directory twice](#directories-declared-twice), or when a
    repository on disk cannot be read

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

- reads the disk only; it does not fetch or compare with a remote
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
  missing, no branch is checked out, a merge or similar operation is in
  progress, or incoming changes would overwrite an edited, untracked or
  ignored file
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
- `--timeout <seconds>` (`-T`): how long a server may stay silent (default: 300,
  0 = no limit, negative values are rejected), see
  [network timeout](#network-timeout)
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
- `--timeout <seconds>` (`-T`): how long a server may stay silent (default: 300,
  0 = no limit, negative values are rejected), see
  [network timeout](#network-timeout)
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
mrm exec --command "wc -l {path}/src/*.cpp"
mrm exec --command "tar -czf /backup/{name}.tar.gz -C {root} {name}"

# Parallel execution
mrm exec --config myrepos.yml --command "git fetch --all" --jobs 12
```

Behavior:

- runs the command with `sh -c` in each targeted repository path
- passes the placeholder values as environment variables, never as part of the
  command text
- gives the command no stdin and no terminal, so it cannot ask for a password
- stops the command on Ctrl-C, see [stopping a run](#stopping-a-run)
- reports the output of the command, stdout before stderr
- finishes a repository when its command exits, with the output written so far,
  even when the command left a background process running
- fails a repository whose command exits with a code other than `0`, reports the
  code, and exits `1`
- rejects an empty command; the shell reports syntax errors
- never runs the command for a repository whose directory is missing; that
  repository fails

Placeholders:

- `{path}` (`$MRM_PATH`): full absolute path to repository (e.g.,
    `/home/user/projects/my-app`)
- `{name}` (`$MRM_NAME`): repository name as written in the config, including
  any directories (e.g., `my-app` or `libs/my-lib`)
- `{root}` (`$MRM_ROOT`): full absolute path to the tree root (e.g.,
  `/home/user/projects`)

A placeholder works outside quotes, in double quotes and in single quotes, and
always stands for the exact value, also when it holds spaces or quotes.
`${name}` with a leading `$` is a variable of the shell, not a placeholder.

Use the variables where text is parsed a second time, as in `sh -c`, or where
the shell keeps quotes, as in a here-document:

```sh
mrm exec --command "sh -c 'cd \"\$MRM_ROOT\" && ls'"
```

Options:

- `--config <file>` (`-c`): config file, see [source options](#source-options)
- `--find <path>` (`-f`): discover repos, see [source options](#source-options)
- `--root <pattern>` (`-r`): filter by tree root, see [filtering](#filtering)
- `--name <pattern>` (`-n`): filter by repo name, see [filtering](#filtering)
- `--jobs <n>` (`-j`): max concurrent operations, see
  [concurrency](#concurrency)
- `--mindepth <N>` (`-l`): minimum repository depth, see [filtering](#filtering)
- `--maxdepth <N>` (`-L`): maximum repository depth, see [filtering](#filtering)
- `--command <cmd>` (`-m`): command to execute (required)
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

- requires a completely empty current directory; hidden files count
- creates `README.md` with workspace documentation
- creates `mrm.yml` with usage instructions and no trees
- creates the repositories directory (default: `r/`)
- adds the repositories directory to `.gitignore`
- initializes a git repository on the branch `master`, without a commit; the
  `git` command is not needed

Options:

- `--repos-path <path>`: repositories directory (default: `r`)

Errors:

- fails if the current directory is not empty
- fails if a file or directory cannot be created

After initialization:

1. Clone repositories into the repos directory
2. Run `mrm find <repos-path> --save` to generate config
3. Commit `mrm.yml`

See [quick start](guides/quickstart.md) for a complete workflow example.

## source options

Commands that operate on repositories support two mutually exclusive source
options, and giving both is an error. `sync` and `diff` support `--config` only:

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
- an [invalid config](yaml-schema.md#invalid-configs) makes every command exit
  `1` with a message on stderr before doing anything

### remote config

`--config` accepts a git repository reference so the config can live in a repo
and be shared across a team. mrm shallow-clones the repo and reads the file out
of it, using the same transports and SSH authentication as repository cloning
(see [SSH authentication](#ssh-authentication)). This works with any git host
(GitHub, GitLab, Bitbucket, self-hosted): public repos over SSH or HTTPS,
private repos over SSH only (see [HTTPS](#https)).

Syntax: `<repo-url>//<path-in-repo>[?ref=<ref>]`

- `<repo-url>`: a URL that starts with a scheme (`https://host/org/repo.git`,
  `ssh://...`, `git://...`, `file://...`) or has the form `user@host:path`
  (`git@host:org/repo.git`)
- `//`: separates the repo URL from the file path inside it
- `<path-in-repo>`: path to the YAML file within the repository
- `?ref=<ref>`: optional branch, tag, or commit (defaults to the repo's default
  branch)

```sh
# SSH (uses ssh-agent or ~/.ssh keys, supports private repos)
mrm sync --config git@github.com:org/infra.git//mrm.yml

# HTTPS (public repos only)
mrm sync --config https://github.com/org/infra.git//config/mrm.yml

# Pin a branch, tag, or commit
mrm sync --config 'git@gitlab.com:org/infra.git//mrm.yml?ref=stable'

# The last commit of a repo on this machine
mrm sync --config file:///srv/git/infra.git//mrm.yml
```

Notes:

- works for any command that accepts `--config`
- quote a value that contains `?`: zsh reads it as a file pattern and stops with
  `no matches found`
- any other value is a file on this machine, whatever slashes it holds:
  `infra//mrm.yml` reads `infra/mrm.yml` with its uncommitted edits
- relative roots resolve from the current directory
- the file path is relative to the repository root; `..` and absolute paths are
  rejected

### directories declared twice

A config may lead to one directory twice, through names or trees. Only the first
declaration is handled:

- `sync`, `update`, `status`, `remotesync` and `exec` fail the second with
  ``Already declared as `<root>/<name>` `` and exit `1`
- `list` and `diff` print that message on stderr, nothing on stdout, and exit
  `1`

Paths are compared by the directory they lead to, not by spelling, so a symbolic
link and its target are one directory, and so are `App` and `app` on a
case-insensitive filesystem. The whole config is checked, but only a declaration
that the [filters](#filtering) keep can fail. It also fails when the filters
exclude the first declaration.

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
  given twice, however spelled, is used once, and when paths overlap each
  repository is listed once, by the same rule as [find](#find)
- records remotes and local branches with upstream tracking
- skips a repository that cannot be read, with a message on stderr, but passes
  silently over one whose `.git` directory cannot be listed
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
mrm exec --config myrepos.yml --name "*react*" --name "*vue*" --command "git fetch --all"
```

Filter options:

- `--root <pattern>` (`-r`): filter by tree root, matched against the root as
  written in the config or passed to `--find`
- `--name <pattern>` (`-n`): filter by repository name, matched against the
  whole name relative to the root, such as `app/plugins/auth`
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

- `*`: matches any characters, including `/`
- `?`: matches a single character
- the pattern must match the whole root or name
- case-sensitive matching
- both options are repeatable and combine with OR logic

Filter behavior:

- a repository must pass every kind of filter that is given
- depth also counts enclosing repositories that `--name` leaves out
- when nothing matches, no repository is handled and the command exits `0`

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

- `--jobs <n>` (`-j`): max concurrent repository operations (default: 10)
- `--jobs 0`: uses the default
- negative values are rejected

Notes:

- larger values can speed up operations on multiple repositories
- may increase load on disk/network resources
- applies to: `sync`, `status`, `update`, `remotesync`, `exec`
- a failed repository does not stop unrelated ones: its reason is in the report
  and the command exits `1`

## stopping a run

Press Ctrl-C to stop `sync`, `update`, `remotesync`, `status` or `exec`.
`SIGTERM` and `SIGHUP` do the same. While any command fetches a
[remote config](#remote-config), the first Ctrl-C stops the fetch, removes the
fetched files and exits `130`.

The first Ctrl-C stops cleanly:

- no further repository starts; those stay `QUEUED` in the report
- clones, fetches and pushes stop, and the repository fails with `Cancelled`. A
  push whose data is already sent is finished
- a cancelled clone is removed. An update of files or a deletion of a repository
  is never cut short: mrm finishes it, then stops
- `sync --prune-repos` deletes no further repository
- `exec` sends `SIGTERM` to the commands that are still running and the
  processes they started, and waits for them. Background processes that a
  finished command left behind keep running, as after a normal run
- mrm leaves the live view, says that it is waiting, prints the report when the
  running work has stopped, and exits `130`

The second Ctrl-C exits `130` at once, without a report, and kills the commands
of `exec`. Use it when mrm keeps waiting, for example for a command that ignores
`SIGTERM` or for a server that has gone silent: nothing can interrupt the SSH
handshake and login, and other connections end only after the
[network timeout](#network-timeout). It can cut a git operation short and leave
a `.lock` file behind, or a directory `mrm-config-<number>` in the temporary
directory when it stops the fetch of a remote config.

`sync` clones into a new directory `.mrm-clone-<number>` beside the repository,
or inside it when its directory exists and is empty, and moves the clone into
place when it is complete. mrm removes only the directory that the same run
created. A second Ctrl-C can leave one behind:

- `find` and `diff` list it, and `sync --prune-repos` deletes it like any other
  undeclared repository. You can also delete it by hand
- one beside the repository does not disturb the next `sync`. One inside it
  makes `sync` fail with its path, because the directory is no longer empty

When two `sync` runs clone the same repository at once, the first to finish
keeps its clone and the other fails. `--prune-repos` in one of them can delete
the unfinished clone of the other, which then fails.

A reader that goes away, as in `mrm sync 2>&1 | head -1`, does not stop a run.

## output modes

Commands select the output mode by themselves.

Interactive terminal, when stdin, stdout and stderr are all terminals and `TERM`
is set to something other than `dumb`:

- `sync`, `update`, `remotesync`, `status`, `exec`: live TUI with progress
  tracking (FTXUI), then a colored report
- `list`: colored table, printed directly without the TUI

Otherwise, also when only one of the three is piped or redirected, and always
with [`--quiet`](#quiet-mode):

- `sync`, `update`, `remotesync`, `status`, `exec`: plain text report at
  completion
- `list`: plain text table output

`find`, `init`, `completion` and `sync --dry-run` always print plain text.

`diff` prints a colored unified diff when stdout is a terminal, whatever stdin
and stderr are, and a plain one otherwise, when `NO_COLOR` is non-empty or when
`TERM` is `dumb`. No other command reads `NO_COLOR`.

In plain text, `sync`, `update`, `remotesync`, `status` and `exec` also print
one line per repository to stderr as soon as it finishes,
`[SUCCEEDED] <root>/<name>` or `[FAILED] <root>/<name>`. The lines come in the
order in which repositories finish, leave out those that `status --modified`
hides, and are not printed with `--quiet` or by `sync --dry-run`. The report on
stdout is the same with or without them, so `mrm status > report.txt` still
shows progress in the terminal, and `2>/dev/null` hides it.

TUI controls:

- arrow keys: scroll up/down
- mouse wheel: scroll up/down
- Ctrl-C: stop, see [stopping a run](#stopping-a-run)

### quiet mode

Pass `--quiet` (`-q`) to `sync`, `list`, `status`, `update`, `remotesync` or
`exec` to remove the mrm report framing:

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

## exit codes

- `0`: success, also when there was nothing to do, a warning was printed or
  `diff` found differences
- `1`: a repository failed, or the command could not run, for example because
  the config is missing or invalid, a path does not exist or the depth options
  contradict each other
- `130`: stopped by Ctrl-C, `SIGTERM` or `SIGHUP`, see
  [stopping a run](#stopping-a-run)

`104` and higher, except `130`, mean that the command line was rejected before
anything ran. The reason is on stderr:

- `104`: a value has the wrong type, such as `--mindepth abc`
- `105`: a value is not allowed, such as `--jobs -1` or `mrm completion fish`
- `106`: the command or a required option is missing
- `108`: `--config` and `--find` are given together
- `109`: an unknown command or option, or a second command
- `114`: an option without its value, or given more often than allowed

## SSH authentication

For each connection mrm tries, in this order:

1. ssh-agent, once, with all the keys it holds
2. the private keys in `~/.ssh` that have a readable `.pub` file beside them,
   such as `id_ed25519` with `id_ed25519.pub`, in filename order

When none is accepted the repository fails with `SSH authentication failed` and
the list of what was tried.

- mrm never asks for a passphrase. A key file protected by one is passed over,
  so add it to the agent with `ssh-add ~/.ssh/id_ed25519`.
- `~/.ssh/config` is not read.
- The URL must name the user, as in `git@host:org/repo.git`.
- Servers limit the attempts per connection, often to six. With many keys, load
  the right one into the agent first.
- An RSA key file ends the attempt when the server accepts no RSA signatures.
  Keys in the agent do not have this limit.

## HTTPS

HTTPS works for public repositories only. mrm does not use git credential
helpers and never asks for a password, so use SSH for private repositories.

## network timeout

`--timeout <seconds>` fails a repository when its server has been silent for
that long. It never limits the total duration: a slow transfer goes on as long
as data keeps arriving. It covers connecting, cloning, fetching and pushing, and
`0` waits forever. Commands without the option use the default of 300 seconds
when they read a [remote config](#remote-config). When a host has several
addresses and one times out while connecting, the others are not tried.

Over SSH it covers connecting and transferring, but not the handshake and login
in between: a server that accepts the connection and then says nothing is waited
for until the connection closes, or until you press
[Ctrl-C twice](#stopping-a-run). A silent SSH transfer can take up to about
three times the timeout to fail, because closing the session waits for the
server too.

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
