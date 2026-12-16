# Give sync a plan before it acts

Status: needs-triage

Type: grilling

See candidate 2 in [the review](../review.html).

## Problem

Sync decides what to delete, pull or switch in between git calls, so those
decisions cannot be tested alone.

## Direction

Observe config and disk, decide everything as data, then apply it or print it.
The roadmap's sync `--dry-run` becomes a second consumer of the plan.

## Open questions

- Does the plan cover branches, or only repos and remotes?
- How does it handle state known only after a fetch or clone?
- Should `remotesync` decisions take the same shape?

## Related

Data-loss bug 03. Best picked up together with sync `--dry-run`.
