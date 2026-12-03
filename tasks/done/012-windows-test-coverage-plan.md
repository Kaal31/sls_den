# 012: Windows validation coverage and command plan
Base branch: windows-preview-test
## Goal
Prepare an exact low-cost validation plan for the new agent tests without changing CI configuration.
## Details
Audit existing workflows and CMake targets. Task 007 found that several parser, preference and library tests are not executed by Windows CI. Identify which tests can be compiled/run with the existing clang-cl/MSVC environment, dependencies, source lists and portable equivalents for POSIX-only organization fixtures. Draft a minimal proposed patch as documentation (not an actual workflow change). Identify coverage that truly needs a host or PS5 environment.
## Acceptance
Submit docs-only PR with reproducible commands, expected results, limitations and recommended existing workflow additions. No new workflows, changes to CI, production code or private repositories.

## Result
PR: https://github.com/Kaal31/sls_den/pull/12
Branch: `task/012-windows-test-coverage-plan` (`843b62d`) on top of `windows-preview-test` (`f409262`). Docs-only: `docs/windows-test-coverage-plan.md`. No workflow, CMake, or production changes. Nothing merged.

### Summary
Verified the task-007 CI claims against the current base and PRs #1–#6:

- Both Windows workflows still trigger only on push to `windows-preview` / `windows-preview-test` (plus `workflow_dispatch`). They do not run for PRs or `task/*` branches.
- Offline still uses `BUILD_TESTING=OFF`, but `cmake/SlsManifest.cmake`'s `WIN32` block still builds `sls_install_job_queue_test` (also `sls_playden_handoff_test` and `sls_zip_inflate_test`). Those four explicit test steps (handoff, native runner, job queue, zip inflate) are what the offline job runs.
- The SLS integration job's hardcoded `$cases` list already includes registry, config-fix, job-queue, luatools-auth, and others, but omits `sls_steam_catalog_search`, `sls_source_catalog`, `sls_provider_preferences`, and the library tests. `steam_catalog_search.cpp` and `source_catalog.cpp` are already in `$sources`. `sls_added_game_registry` and `sls_windows_integration` have no CMake targets at all; they run only because they are in that list.
- `library_organization_test` is not Windows-portable: the fixture uses `unistd.h` / `mkdtemp`, `mkdir(path, 0700)`, `utimes`, and `st_mode == 0600`. `geteuid` / `fsync` / `O_CLOEXEC` are in the POSIX storage stack (`storage.cpp`, `durable_storage.cpp`, `managed_directory.cpp`). CMake already switches Windows to `storage_windows.cpp`. A portable fixture sketch is in the doc; it was not applied.

The recommended first workflow change is to add the missing portable tests to the existing SLS `$cases` list (and a small `library_query` compile), shown in the doc as a diff block only. Pull-request triggers and flipping `BUILD_TESTING=ON` in the offline job are explicitly not recommended in this change.

### Commands proven here
mingw-w64 GCC 14-posix + Wine 10 (`/usr/lib/wine/wine64`; no `wine64` on `PATH`). All of the following built as PE32+ and passed under Wine, including the PR-head trees for #1–#6 where the test changed: `sls_steam_catalog_search` (base and PR #2), `sls_source_catalog`, `sls_source_list`, `sls_config_fix` (base and PR #3; PR #3 skipped 4 symlink/read-only fixture groups as designed), `sls_added_game_registry` (base and PR #1), `sls_install_job_queue` (base and PR #4; needs the workflow `$sources` list), `sls_luatools_auth` (link `json.cpp`), `sls_provider_preferences` (PR #6), `library_query` (base and PR #5).

### Limitations
- No clang-cl / MSVC / `windows-2022` run. Wine is not real Windows.
- `library_organization_test` did not compile (POSIX fixture). Linking it to `storage_windows.cpp` also failed under MinGW (`mode_t` conflict, `char` vs `char8_t`); that path remains clang-cl/MSVC-only and unverified.
- Full `ctest --preset homebrew-host`, PS5 builds, simulation/UI, and the Hubcap live smoke test were not run.
- Symlink coverage in PR #3 is skip-and-report unless the runner can create symlinks.

### Questions
1. Is extending the existing SLS `$cases` list the preferred first workflow change, or should these tests go into the offline CMake job instead?
2. Should `library_query` be added in the same SLS job (direct compile proven here) or only after a CMake `WIN32` special-case?
3. Do you want a follow-up that ports `library_organization_test` fixtures before any Windows job runs it?
4. Should `sls_added_game_registry` and `sls_windows_integration` get CMake targets so host `ctest` matches the Windows SLS job?
5. Was omitting `sls_source_catalog` from `$cases` deliberate? The plan treats it as an oversight and recommends adding it.
