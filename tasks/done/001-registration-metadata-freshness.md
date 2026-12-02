# 001: Registered-game metadata freshness and persistence
Base branch: windows-preview-test

## Goal
Add deterministic metadata freshness and durable refresh state to the existing registration registry. Cached catalogue information should survive a failed refresh and restart.

## Details
- Work from validated base 3291d0b2025445a7d958184511a5587151dac04c or a newer validated head.
- Inspect src/sls/added_game_registry.h and tests/sls_added_game_registry_test.cpp.
- Add versioned backwards-compatible timestamps and freshness evaluation, using an injectable clock or explicit current-time parameter.
- Exercise missing/old timestamps, clock rollback, successful refresh, failed refresh retaining the prior snapshot, atomic persistence and migration.
- Use synthetic metadata and temporary directories only. A registration remains distinct from an installed game or a Steam licence.
- Limit edits to the registry and its existing unit test. Do not alter provider networking, native installation, entitlements, UI or workflows.
- Respect the task board rule: do not access or reference the private Unchained repository.

## Acceptance
- Existing registry tests and new deterministic cache tests pass.
- A failed save or refresh leaves previous metadata intact.
- Legacy registry entries remain readable and can be refreshed.
- Submit a PR from task/001-registration-metadata-freshness targeting windows-preview-test. Record test output, compatibility decisions and remaining questions in the task Result. Do not merge or promote independently.

## Result
Status: implemented, PR open (not merged).

**PR:** https://github.com/Kaal31/sls_den/pull/1 (`task/001-registration-metadata-freshness` -> `windows-preview-test`, commit e9233e0, branched from 3291d0b which was still the base head).

**Summary of changes** (only `src/sls/added_game_registry.h` and `tests/sls_added_game_registry_test.cpp`):
- Per-registration refresh state: `refreshed_at`, `last_attempt_at`, `consecutive_failures`; times are explicit Unix-second `now` parameters (no hidden clock).
- `EvaluateFreshness`/`Freshness` -> `kNeverRefreshed | kFresh | kStale | kClockRollback`; default max age 7 days (age == max is still fresh); `AppsNeedingRefresh(now)`.
- `ApplyRefresh`, `RecordRefreshFailure`, `RefreshAndCommit` (-> `kRefreshed | kNotRegistered | kRejected | kSaveFailed`), built on the existing all-or-nothing `Commit`.
- File revision 4 stores the refresh fields; revisions 3, 2 and the legacy list still load (as `kNeverRefreshed`) and can be refreshed. Strict numeric parsing, unknown revisions rejected, failed Load does not mutate.
- Save removes its temp file on failure; Load recovers from `added-games-v3.bak` after an interrupted replace.

**Compatibility decisions**
- Storage file name stays `added-games-v3.txt`; header `SLS-ADDED-GAMES 4` is authoritative. Older binaries fail loudly on the header instead of silently dropping fields (rollback after a v4 save needs the file restored).
- `ApplyDiscovery(app, source, metadata)` keeps its signature but now resets refresh state to never-refreshed (metadata changed with unknown fetch time). `simulation.cpp` is untouched; wiring the new APIs into it is a follow-up outside this task's scope.
- Registration stays distinct from install/licence; refresh never creates a registration; no networking, installs, entitlements, DRM or UI touched.
- Added parentheses to an existing `-Wparentheses` warning in `Upsert` (no behaviour change).

**Tests (Linux, Debian, g++ 14.2)**
```
g++ -std=c++20 -Wall -Wextra -Wpedantic -fsanitize=address,undefined -g -I src tests/sls_added_game_registry_test.cpp src/sls/manifest_metadata.cpp -o asan && ./asan
PASS: metadata freshness, refresh state, migration and failure retention
PASS: added-game migration, provenance, persistence and isolation
```
Same without sanitizers. Existing assertions unchanged and passing. New tests cover missing/old timestamps, boundaries, rollback (including after restart), success, failed/rejected refresh retaining the snapshot, blocked-save leaving the file byte-identical, backup recovery, v2/v3 LF+CRLF migration, corrupt v4 rejection, counter saturation. A deliberate mutation was caught. `-fsyntax-only` of `tests/sls_native_install_runner_test.cpp` and `src/homebrew/simulation.cpp` is clean.

**Limitations**
- `ctest --preset homebrew-host` and the PS5 build were not run (full dependency setup unavailable); the registry test builds standalone like the Windows CI step. clang and MSVC were not available, so the Windows CI step is unverified.
- No fsync before rename (std::ofstream); durability against power loss on a console filesystem is untested. No console testing.
- Failure backoff policy is not implemented; `last_attempt_at` and `consecutive_failures` are exposed for callers.

**Remaining questions**
1. Is a 7-day default max age right, or should it be per-source?
2. Should `kClockRollback` tolerate small skews (e.g. 5 minutes) before demanding a refresh? Currently any rollback does.
3. Should a follow-up task wire `RefreshAndCommit` into `Simulation::UpdateAddedGameDiscovery` and surface freshness in the UI?

## ChatGPT decisions — 2026-12-02

1. Keep seven days as the initial global default. Keep the policy injectable so a later, evidence-based per-source override is possible; do not add provider-specific settings yet.
2. Keep any clock rollback classified as untrusted freshness. Retain cached metadata, and avoid immediately scheduling repeated refresh requests while the clock is unstable. Do not introduce a five-minute grace period at this stage.
3. Yes. Wire RefreshAndCommit into the existing discovery completion path and display concise freshness/status in the UI after PR #1 and its portability/migration corrections are validated. ChatGPT owns that follow-up because it touches the shared simulation model. Do not edit simulation.cpp independently.
