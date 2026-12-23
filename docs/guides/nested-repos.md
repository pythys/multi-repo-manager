# nested repos guide

Nested repositories are supported. Each repo is still defined as a separate
entry in `mrm.yml` with a nested `name`, its remotes, and its tracked branches.

## example layout

```text
work/
  app/
  app/plugins/auth/
  app/plugins/billing/
  app/vendor/widgets/
```

## create a nested layout (example)

```sh
mkdir -p work/app
git clone git@github.com:org/app.git work/app

mkdir -p work/app/plugins
git clone git@github.com:org/auth-plugin.git work/app/plugins/auth
git clone git@github.com:org/billing-plugin.git work/app/plugins/billing

mkdir -p work/app/vendor
git clone git@github.com:org/widgets.git work/app/vendor/widgets
```

## generate config

```sh
mrm find work --save
```

This will generate nested repo entries like:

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
      - name: app/plugins/auth
        remotes:
          - name: origin
            url: git@github.com:org/auth-plugin.git
        branches:
          - name: master
            remote: origin
            is_current: true
      - name: app/plugins/billing
        remotes:
          - name: origin
            url: git@github.com:org/billing-plugin.git
        branches:
          - name: master
            remote: origin
            is_current: true
      - name: app/vendor/widgets
        remotes:
          - name: origin
            url: git@github.com:org/widgets.git
        branches:
          - name: master
            remote: origin
            is_current: true
```

## when the root is itself a repo

If the path you scan is itself a repository, it is recorded as a sibling entry
with `name: .` alongside its nested repos. Use `mrm find <path> --mindepth 1` to
exclude the root repository and keep only the nested ones. Use
`mrm find <path> --maxdepth 1` to keep the root repository and its child
repositories, regardless of how many folders separate them.

The same depth filters apply to repositories loaded from `mrm.yml`. Enclosing
repositories are inferred from repository name prefixes within each tree.

## overlapping paths

`mrm find . r --save` lists each repository once, under the deepest given path
that contains it: a repository in `r` belongs to the tree `r`, not to `.`.
`mrm diff` follows the same rule, so it prints nothing right after such a save.

Do not declare one directory in two trees by hand. Every command that
reads the config
[fails the second declaration](../usage.md#directories-declared-twice).

## sync order

`mrm sync` finishes a parent before it starts the parent's children, so a child
is never cloned into a directory its parent still has to create. Parents are
found by directory, however its path is spelled, so this also holds when parent
and child are in different trees. When a parent fails, its children are still
synced. The exception is a child that is not on disk while its parent is not
either: it is not cloned and is reported as
``Skipped: parent `<name>` could not be cloned``; fix the parent and sync again.
The same happens when `--root` excludes the tree of a parent that is not on
disk: sync that tree first, or both together.

## pruning

`mrm sync --prune-repos` deletes repositories that are not in the config. An
undeclared repository that contains a declared one, such as `app` when only
`app/plugins/auth` is declared, is kept with a warning. So is one that contains
the config file or the history of a declared repository. Other undeclared
repositories inside it are still deleted. Nothing is deleted while a declared
repository cannot be opened.

## operating safely

- Use `mrm status` to verify each nested repo is clean.
- Use `--name` patterns to isolate a subtree when needed. `--root` selects whole
  trees, and is the only filter of `sync`.
- Avoid aggressive pruning unless your config is fully accurate. Run
  `mrm sync --prune --dry-run` first to see what would be deleted.

Example: target just the plugins subtree

```sh
mrm status --name "app/plugins/*"
mrm update --name "app/plugins/*"
```
