# 019-registered-library-state-audit

Docs-only map registered/installed/downloading projections, removal during active operations, version changes and restart to native library and job interfaces. Prioritized synthetic tests; no production edits, entitlement changes or shared UI. PR to windows-preview-test.

Read DECISIONS-2026-12-03.md. Record tests, limitations and questions in Result. No independent merges or private Unchained access.

## Result
PR: https://github.com/Kaal31/sls_den/pull/16 (branch `task/019-registered-library-state-audit`, head `ac545f7`, base `windows-preview-test` at `9875411`). Docs only: `docs/registered-library-state-audit.md`. Not merged. No production, entitlement, shared UI, installer, or workflow edits.

The audit maps registered / installed / downloading projections onto native interfaces:

- Library membership: `GameSummary` / `QueryLibrary` / `LibraryService` (install state is never inferred).
- Catalog registrations: `AddedGameRegistry` (not ownership, not an install).
- Jobs and managed installs: `InstallService` / `InstallSnapshot`.
- In-place imports: `ProjectInstalledLocations` and `LocalLibrarySource::Reconcile`.

It cross-references open PRs #1 (registry freshness), #5 (library query/organization fixtures; no install state), and #14 (journal restart). 016 decisions applied: progress stays unknown until the runner reports it; unregistered leftover journals are not adopted; Windows atomic replace of `.playden-games` remains a follow-up, not done here.

Existing coverage and gaps are listed, with a P0–P2 synthetic test plan for a later isolated `tests/library_install_state_test.cpp`. Tests were not added in this PR.

### Questions
1. Should a game that leaves the entitlement library while it is still installed or downloading remain visible in those projections (native snapshot wins), or should absence from `GameSummary` hide it (current `browse.cpp` join)? This plan tests both facts and does not change the UI.
2. Should composition stay a test-local helper, as PR #5 did for favorites, or is a later shared helper (Phase 2) wanted — still not `QueryLibrary` itself?
3. Is “`Install` of an already installed game is a no-op” the intended contract when catalog metadata, depot pins, or app-details sizes change, or should a separate update/reinstall flow be designed later?
4. If an added-game registration and a managed install share a Steam app id, is unregister-only still correct even when the install was created through the entitled library path?
5. For the saved Installed rail, should unavailable-volume managed installs and in-place imports count as installed (as the current live UI does)?
6. Should leftover jobs or installs whose `GameSummary` is gone surface as a follow-up UX, or is keeping them only in `InstallSnapshot` enough?
