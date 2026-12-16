# Collapse the five per-repo run loops

Status: needs-triage

Type: grilling

See candidate 3 in [the review](../review.html).

## Problem

`status`, `update`, `exec`, `remotesync` and `sync` each rebuild the thread
pool, error capture, final phase and exit code, and the copies have drifted.

## Direction

One module runs a job per repo. The job is already bound to its repo, so
commands stop passing root and name to every tracker call.

## Open questions

- How does it express sync's parent-before-child ordering?
- What happens to children when a parent fails? Today they stay `QUEUED`.
- Is the exit code derived from the tracker or tracked separately?

## Related

Data-loss bug 05.
