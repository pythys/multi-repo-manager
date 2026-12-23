# yaml schema

This page describes the schema of `mrm.yml`. It is a reference for the YAML
that `mrm find` writes and `mrm sync` reads, not a primary configuration guide.

If `--config` is omitted, `mrm.yml` in the current directory is used. `--config`
also accepts a git repository reference (`<repo-url>//<path>[?ref=<ref>]`) so
the config can be fetched from a repo over SSH or HTTPS, or from one on this
machine with `file://`. `<repo-url>` must start with a scheme or have the form
`user@host:path`; any other value is a local file. See
[remote config](usage.md#remote-config).

## recommended workflow

Use repo-first changes, then regenerate config with `mrm find`.

```sh
mrm find <path> --save # defaults to mrm.yml
mrm find <path> --save <config.yml>
```

Prefer not to hand-write or hand-edit YAML. Regeneration keeps the schema
aligned with actual repositories.

## schema

```yaml
trees:
  - root: <path>
    repos:
      - name: <relative/repo/path>
        remotes:
          - name: <remote-name>
            url: <remote-url>
        branches:
          - name: <branch-name>
            remote: <remote-name>
            is_current: true | false
```

- Each file contains a list of trees. `trees` is required and must be a
  sequence, which may be empty (`trees: []`).
- A `tree` is a set of repositories under a common root directory.
- A `root` is an absolute path, or a path relative to the directory of the
  config file. In a [remote config](usage.md#remote-config) it is relative to
  the current directory.
- The `repos` are a collection of repositories under the tree. A tree without
  `repos` is empty, but `mrm sync --prune-repos` requires `repos: []` to say so.
- A repository may be declared only once. When two declarations lead to the same
  directory, every command that reads the config
  [fails the second one](usage.md#directories-declared-twice).
- Each repo has a `name` (relative to the tree root), a list of `remotes`, and a
  list of `branches`. When the tree root is itself a repository, its `name` is
  `.`.
- Each remote has a `name` and a `url`. An empty `url` (`""`) stands for a
  remote without a fetch URL. `mrm sync` leaves such a remote alone when it has
  no URL on disk either, and otherwise fails the repo: it cannot add the remote,
  clear its URL or clone from it.
- Each branch has a `name`, a `remote` it tracks, and a boolean `is_current`
  indicating if it is the currently selected branch.
- `branches` contains local branches that track a remote branch. Local branches
  without upstream tracking are not written by `mrm find`.
- `mrm sync` creates missing branches from `<remote>/<name>`, sets the upstream
  of existing ones when needed without moving them, and switches to the branch
  with `is_current: true`. In a repository it has just cloned, the default
  branch also starts at `<remote>/<name>`.

## invalid configs

Every command rejects an invalid config before doing anything: it names the
problem on stderr and exits `1`. A config is invalid when:

- it is not valid YAML, or holds more than one YAML document
- `trees` is missing or not a sequence
- a tree, repo, remote or branch is not a mapping
- any level has a key that the [schema](#schema) does not list
- a key appears twice in the same mapping
- `remotes` is missing or not a sequence; `remotes: []` is valid
- `repos` or `branches` has a value that is not a sequence; both may be left out
  or empty
- a `root`, `name`, `url`, `remote` or `is_current` is missing or null (`null`,
  `~` or no value); quote a name that is literally `"null"`
- `is_current` is not a boolean
- a tree declares the same `name` twice, or two trees with the same `root` do
- a repo has two remotes or two branches with the same `name`

## minimal example

```yaml
trees:
  - root: myrepos
    repos:
      - name: fd
        remotes:
          - name: origin
            url: https://github.com/sharkdp/fd
        branches:
          - name: master
            remote: origin
            is_current: true
```

## example with branches

```yaml
trees:
  - root: work
    repos:
      - name: app
        remotes:
          - name: origin
            url: git@github.com:org/app.git
        branches:
          - name: master
            remote: origin
            is_current: true
```

## example with multiple trees

```yaml
trees:
  - root: work
    repos:
      - name: app
        remotes:
          - name: origin
            url: https://git.mycompany.com/org/app.git
        branches:
          - name: master
            remote: origin
            is_current: true
  - root: personal
    repos:
      - name: blog
        remotes:
          - name: origin
            url: https://git.example.com/user/blog.git
        branches:
          - name: main
            remote: origin
            is_current: true
```

## notes

- `name` is relative to `root`.
- Nested repo paths are allowed (for example `parent/child`).
- `remotes` is required for each repo; `origin` is required when `sync` needs to
  clone a missing repo.
- `branches` may be empty, which leaves local branches alone even with
  `--prune-branches`. Each entry requires `name`, `remote`, and `is_current`.
- During `sync`, missing repos are cloned and existing repos are reconciled.

## guides

- [Best Practices](guides/best-practices.md)
