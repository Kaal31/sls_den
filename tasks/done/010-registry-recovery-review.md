# 010: Close remaining registry recovery edge cases (PR #1)
Base branch: task/001-registration-metadata-freshness
## Goal
Preserve all registrations during an interrupted replacement and failed migration.
## Details
Review the revised PR #1 head e8b6667. PublishRegistry currently removes the backup before checking whether the target exists; a sole recovery backup must never be removed before successful publication. PreserveExisting also appears to ignore failure of the revision-4 backup copy. Check filesystem probe errors, failed close/write, and repeated recovery; preserve the v3 compatibility strategy. Add bounded backoff for failed stale/never-refreshed attempts as well as clock rollback, with explicit caller-supplied time. Restrict changes to existing PR #1 files. Use synthetic local records only.
## Acceptance
Reproduce these edge cases with fixtures, verify old-format downgrade, report exact tests. Update PR #1, do not independently merge. No provider transport, entitlement changes, private Unchained access or shared UI edits.

## Result
Commit 68cf2c8 pushed to `task/001-registration-metadata-freshness` (PR #1, on top of e8b6667); PR comment: https://github.com/Kaal31/sls_den/pull/1#issuecomment-7370891529. Only the two PR #1 files changed.

### Summary
- `PublishRegistry` never removes a backup before a published target exists; a sole backup survives failed publishes and repeated recovery.
- `PreserveExisting` fails the save if the rev-4 copy fails (atomic `.part` + rename, existing copy must be a regular file); an unreadable registry file also quarantines a coexisting `.bak`.
- Probe errors (`Probe()` via symlink_status) fail `Load`/`PreserveExisting`/`PublishRegistry` without changes; `WriteTemp` checks `close()`.
- Bounded exponential backoff (`failure_retry_base_seconds` 15 min, `failure_retry_max_seconds` 24 h) for failed stale/never-refreshed attempts, explicit caller time, overflow-safe; combined with rollback retry (longer wins); future last-attempt only waited out when skew <= longest wait.
- One existing assertion changed: a stale app with a failed attempt in the future is now correctly not due (expected list {20,30} -> {30}).

### Tests (all pass)
- g++ -std=c++17 -Wall -Wextra on `tests/sls_added_game_registry_test.cpp`; same with ASan+UBSan; mingw-w64 static build under Wine (permission and /dev/full fixtures skipped there).
- New `RunRecoveryEdgeTests` fixtures were failing first (19 failed checks in keep-going run before the fix).
- Downgrade: binary built from `origin/windows-preview-test` header loads new-writer output (registrations and depots intact), including after in-place rev-4 migration.

### Limitations
- The base build has no `.bak` recovery, so it fails to load a backup-only directory (unchanged behaviour); the new build recovers it.
- `kSaveFailed` isn't throttled (in-memory state intentionally unchanged); no fsync; three storage helpers made public as fixture hooks.

### Questions
None.

### Addendum: external review follow-up (ffcc525)
An external reviewer (DeepSeek) found two further real issues in 68cf2c8, fixed in ffcc525 on PR #1 (fixtures failed first): (1) an unparseable/newer-revision `.bak` with the registry file absent was retired by publish without quarantine — now quarantined to `unreadable-N`, Save fails if the copy fails; (2) Save could write more than Load's 16 MiB cap — Save now refuses before touching disk. Tests: g++ plain, ASan/UBSan, mingw-w64 under Wine all pass; downgrade re-verified with a base-header binary. Comment: see PR #1.
