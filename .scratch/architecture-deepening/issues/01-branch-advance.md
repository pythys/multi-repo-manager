# Deepen branch advance inside the git module

Status: needs-triage

Type: grilling

See candidate 1 in [the review](../review.html).

## Problem

`pull` looks safe but force-moves the branch. Callers must know about ancestry,
dirty files and recovery to use it correctly.

## Direction

One operation in the git module owns fetch, ancestry, dirty files, recovery and
reporting what happened. Move the implementation out of the header.

## Open questions

- What should each caller do when the branch is ahead or diverged?
- Should `get_branches` expose branches with no upstream?
- Does `remotesync` need this operation, or only a fetch and compare?

## Related

Data-loss bugs 01, 02 and 04. Their regression tests should survive this change.
