# 010: Close remaining registry recovery edge cases (PR #1)
Base branch: task/001-registration-metadata-freshness
## Goal
Preserve all registrations during an interrupted replacement and failed migration.
## Details
Review the revised PR #1 head e8b6667. PublishRegistry currently removes the backup before checking whether the target exists; a sole recovery backup must never be removed before successful publication. PreserveExisting also appears to ignore failure of the revision-4 backup copy. Check filesystem probe errors, failed close/write, and repeated recovery; preserve the v3 compatibility strategy. Add bounded backoff for failed stale/never-refreshed attempts as well as clock rollback, with explicit caller-supplied time. Restrict changes to existing PR #1 files. Use synthetic local records only.
## Acceptance
Reproduce these edge cases with fixtures, verify old-format downgrade, report exact tests. Update PR #1, do not independently merge. No provider transport, entitlement changes, private Unchained access or shared UI edits.
