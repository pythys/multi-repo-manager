# Relative roots resolve from the current directory

Status: needs-triage

`docs/yaml-schema.md` says a `root` is relative to the config file, but
`construct_repo_path` uses it as is, so it resolves from the current directory.
Running `mrm sync --config elsewhere/mrm.yml` therefore looks for, and clones,
repos under the current directory.

## Expected

To decide: change the code or correct the docs. Remote configs have no local
directory to be relative to.
