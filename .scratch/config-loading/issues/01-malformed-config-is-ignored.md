# Malformed config is silently treated as empty

Status: needs-triage

`parse_config_text` prints YAML errors and a missing `trees` key to stderr, then
returns whatever it parsed so far (`src/lib/persistence/config.cpp`). Commands
carry on with an empty or partial config and can exit 0. The unit tests
`GetConfigMalformedYamlIsGraceful` and its missing-`trees` counterpart lock this
in.

## Expected

To decide: should every command fail with exit 1, as `diff` is specified to?
