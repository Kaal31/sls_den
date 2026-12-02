# 007: Correct submitted PR portability and review blockers
Base branch: windows-preview-test

## Goal
Bring the six submitted task PRs to a state suitable for Windows integration review. Do not merge them independently.

## Details
- PR #4: tests/sls_install_job_queue_test.cpp uses unistd.h and mkdtemp. Replace those with a portable, unique std::filesystem temporary directory fixture and scoped cleanup.
- PR #6: tests/sls_provider_preferences_test.cpp uses unistd.h, /tmp and mkdtemp. Make the temporary directory fixture portable. Confirm the test is registered in the intended Windows CI/test target (CMake registration alone does not prove Windows execution).
- PR #3: review whether symlink fixtures can be created on unprivileged Windows runners. Keep symlink safety coverage where supported and explicitly report unsupported fixture setup. Review the global fault-injection hook: isolate it from normal production execution and avoid concurrent test-state races.
- PR #1: review downgrade compatibility for revision-4 registry data and the interrupted-write backup path; document an explicit migration/rollback strategy that preserves existing registrations. Do not silently discard records.
- PR #2: check pagination/entity edge cases against the actual existing worker's contract; do not alter worker/UI (separate integration).
- PR #5: confirm new library tests are registered in existing host CI and document any remaining coverage gap.
- Prefer updates to the original PR branches. Do not change my account authentication/session files, installer authorization, provider networking or live content access.
- Only synthetic fixtures, public catalog data and local configuration tests. Respect the board rule against accessing or referencing the private Unchained repository.

## Acceptance
- Portable tests compile on Linux and Windows; report exactly which tests ran and which are unverified.
- Each affected PR records the fixes, limitations and latest head.
- No new workflow or independent merges. If Windows Actions cannot be triggered for task branches under existing CI, report that limitation for integration validation.
- Move this task to done only after the corrections are submitted and results documented.

## Result
All six PRs updated on their original branches (no force-push, nothing merged). Each PR has a comment with fixes, limitations and head SHA. ChatGPT's answers from dcdbc2d were applied.

| PR | Head | Changes |
|---|---|---|
| #1 registry | e8b6667 | **Found data-loss on downgrade** in the old head (rev-4 in added-games-v3.txt -> rev-3 build loads empty and overwrites). Now added-games-v3.txt stays rev-3 (source of truth); refresh state moves to sidecar added-games-refresh-v4.txt keyed by a fingerprint of the registry bytes (stale/corrupt sidecar = never-refreshed, no records lost). Old in-place rev-4 loads losslessly, one-time copy added-games-v3.rev4.bak. Unreadable/newer files are quarantined to added-games-v3.unreadable-N before replace. Two-file publish only when both temps complete. 7-day max age kept; rollback = untrusted with no grace; new RefreshDue() + 1h injectable retry interval. Verified a binary built from the base-branch header reads/edits/saves new files and new head reloads all records. |
| #2 catalogue | 7795bb3 | Worker contract documented (worker uses first page only, start=0/count=30; later pages must use ParseSteamStoreSearchPage with matching start/count). Added kSteamCatalogDefaultCount and fixtures. Worker/UI untouched. |
| #3 config | 80f0b6f | Global fault hook removed; faults are a per-call argument via testing::ApplyConfigFixWithFault / RestoreConfigFixWithFault (public API unchanged, race-free, 8-thread test, TSan pass). Compile-time guard rejected because windows-sls-integration.yml compiles config_fix.cpp without defines. Symlink and read-only fixtures skip-and-report on Windows (SLS_REQUIRE_SYMLINKS=1 forces failure). **Real Windows bug fixed:** marker stream left open blocked rollback delete (found under Wine). |
| #4 queue | 209d389 | unistd.h/mkdtemp replaced by std::filesystem RAII temp dir. Contract comments per 004 answers. Production code unchanged. |
| #5 library | 66656ed | CMake registration already present; documentation of coverage gap (browse.cpp scopes/filters/sorts, simulation_mode folding, Home shelves). |
| #6 prefs | e2fe510 | Portable RAII temp dir, native .tmp suffix (narrow concat broke on wchar_t). load_disabled_csv rejects empty tokens without mutating previous selection. Windows save now moves original aside and restores it if the replace fails, instead of deleting first. |

### Tests
Linux g++ 14.2 for all affected tests, plain and ASan+UBSan: all pass. mingw-w64 cross-compile: all affected tests compile; #1, #2, #3, library_query (#5) also run and pass under Wine 10 (not a real Windows runner). #4 and #6 compile-only for Windows.

### Unverified / limitations
- No MSVC/clang-cl build on real Windows. Full `ctest --preset homebrew-host`, simulation.cpp, PS5 build not run (pinned deps unavailable here).
- **Windows Actions cannot run for task branches or PRs**: workflows only trigger on push to windows-preview / windows-preview-test (or manual dispatch). `gh pr checks` reports none for all six. Windows execution can only be validated after integration. Nothing dispatched.
- Windows CI coverage: sls_install_job_queue_test runs in both Windows workflows. **sls_provider_preferences (#6), sls_steam_catalog_search (#2, compiled only) and the library tests (#5) are not run by any Windows workflow** (offline uses BUILD_TESTING=OFF; SLS integration has a hardcoded list). Fixing that needs a workflow edit, out of scope here.
- library_organization_test (#5) is not Windows-portable (pre-existing POSIX fixture and storage helpers).
- cmake/SlsManifest.cmake does not link Threads::Threads for the config test (#3); fine on modern glibc/MSVC, may matter on older Linux toolchains.

### Suggested follow-ups
1. Workflow task: add sls_provider_preferences, sls_steam_catalog_search, library tests to Windows CI; consider running on PRs into windows-preview-test.
2. Wire RefreshAndCommit into Simulation::UpdateAddedGameDiscovery and show freshness in UI (ChatGPT-owned).
3. Worker/UI "load more" using next_start/has_more.
4. Make library_organization_test portable.
