# Fail instead of guessing

mrm stops with an error when it cannot read the config or the disk in full, and
never carries on with the part it could read. A partial picture looked like a
complete one: `find --save` wrote a config without the repos it could not open,
a misspelled `remotes` key read as "no remotes", and a repo that would not open
read as "not cloned yet". Each then fed `sync --prune`, which deleted what the
picture was missing.

## Consequences

- `find` exits `1` and writes nothing when a path is missing or any repo under
  it cannot be read, also when printing to stdout.
- A config with an unknown key, a missing or non-sequence `remotes`, or a null
  `root`, `name` or `url` is invalid. `remotes: []` stays valid.
- `sync` fails a declared repo whose directory holds a repository it cannot
  open, in a dry run too, and never plans a clone over it.
- One unreadable repo blocks `find` for the whole path until it is repaired or
  left out with the depth options.
- `find --save` over a valid config also fails when a repo it declares under the
  given paths cannot be read. Over an invalid config it fails when any directory
  cannot be listed. The old file stays until the new one is written in full.

## Exceptions

- `find` and `diff` warn and go on when a directory cannot be listed and is not
  known to be a repo. Otherwise `mrm find ~` could never succeed.
- The scan behind `--find` and `sync --prune-repos` skips a repo it cannot read.
  Skipping one never leads to a deletion or a written config.
