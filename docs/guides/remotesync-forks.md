# fork sync guide

Keep your fork (`origin`) synced with an upstream remote.

## 1. ensure remotes exist

Your fork should have both `origin` and `upstream`.

```sh
git remote -v
git remote add upstream git@github.com:ORG/REPO.git
```

Regenerate config so `mrm.yml` captures the remotes and tracked branches:

```sh
mrm find <roots> --save
```

## 2. run remotesync

```sh
mrm remotesync --source upstream --target origin --branch master
```

For multiple branches:

```sh
mrm remotesync --source upstream --target origin \
  --branch master --branch develop
```

## 3. dry run first (recommended)

```sh
mrm remotesync --source upstream --target origin \
  --branch master --dry-run
```

## 4. target a subset of roots

```sh
mrm remotesync --source upstream --target origin \
  --branch master --root "forks*"
```

Notes:

- `remotesync` pushes from remote to remote. Local branches and files are never
  touched, so there is no need to commit or stash local work first.
- A branch missing from your fork is created.
- If upstream lacks the branch, your local branch of that name is pushed
  instead. Without one, the branch is skipped with a warning.
- A fork that is ahead of or diverged from upstream is reported as failed and
  left unchanged. Merge or rebase by hand, then run `remotesync` again.
