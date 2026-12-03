# Windows validation coverage and command plan

Audit of how the new agent tests (PRs #1–#6) and nearby SLS/library
fixtures are built and run on Windows, and a low-cost plan to cover the
gaps **without changing CI in this PR**.

This document only. It does not edit workflows, CMake, or production
code. Recommended workflow and CMake additions are shown below as diffs
to apply later, if wanted.

Audited against `origin/windows-preview-test` at
`f409262` (2026-12-03 09:18:25 Asia/Jerusalem) and the open PR heads
below. `git merge-tree` against the current base was clean for all six
PRs; their merge-bases are older (`3291d0b` or `dffc060`).

| PR | Branch | Head | Focus |
| --- | --- | --- | --- |
| #1 | `task/001-registration-metadata-freshness` | `e8b6667` | `sls_added_game_registry` freshness / downgrade |
| #2 | `task/002-catalog-pagination` | `7795bb3` | `sls_steam_catalog_search` pagination |
| #3 | `task/003-reversible-config-regression` | `80f0b6f` | `sls_config_fix` edges, per-call faults |
| #4 | `task/004-install-queue-regression` | `209d389` | `sls_install_job_queue` lifecycle |
| #5 | `task/006-library-filter-regression` | `66656ed` | `library_query`, `library_organization` filters |
| #6 | `task/005-provider-preference-regression` | `e2fe510` | `sls_provider_preferences` |

## Current Windows CI (verified)

Two workflows matter. Neither runs on pull requests or `task/*`
branches. They fire on `push` to `windows-preview` /
`windows-preview-test`, or on `workflow_dispatch`. `gh pr checks` is
empty for PRs #1–#6 for that reason. Windows Actions will only see
these tests after they land on a trigger branch (or someone dispatches
the workflow).

### `windows-sls-integration.yml`

Runs on `windows-2022` with `clang-cl /nologo /std:c++20 /EHsc`. It
does **not** use CMake. It compiles a shared source list to objects,
then links and runs a hardcoded case list:

```text
$sources = manifest_metadata.cpp, source_catalog.cpp, source_resolver.cpp,
           source_list.cpp, json.cpp, config_fix.cpp, steam_catalog_search.cpp

$cases   = sls_config_fix, sls_windows_integration, sls_install_metadata,
           sls_source_resolver, sls_luatools_auth, sls_authorized_depot_plan,
           sls_source_list, sls_manifest_metadata, sls_install_job_queue,
           sls_added_game_registry, sls_zip_inflate
```

`zip_inflate.cpp` is added only for `sls_zip_inflate`. Path filters are
`src/sls/**`, `tests/sls_*`, the workflow file, and
`src/steam/backend/steam_install_runner.cpp`. A change under
`src/library/**` or `tests/library_*` does not start this job.

A second step, only on `windows-preview-test`, is a live read-only
Hubcap account-status smoke test. It needs the `HUBCAP_API` secret and
is not a synthetic fixture.

### `windows-playden-offline.yml`

Configures CMake with `BUILD_TESTING=OFF`,
`PLAYDEN_WINDOWS_OFFLINE_ONLY=ON`, clang-cl, Ninja, and vcpkg, then
builds the Windows app and a short, explicit test list:

- `sls_playden_handoff_test`
- `sls_native_install_runner_test`
- `sls_install_job_queue_test`
- `sls_zip_inflate_test`

Those last two (and handoff) exist as CMake targets even with
`BUILD_TESTING=OFF` because `cmake/SlsManifest.cmake` has a
`if(WIN32 AND NOT PLAYDEN_PLATFORM_PS5)` block that always adds them.
`sls_native_install_runner_test` is similarly gated in
`cmake/SteamBackend.cmake` by `BUILD_TESTING OR WIN32`. Every other
`add_test` / `add_executable(*_test)` in CMake is behind
`BUILD_TESTING AND NOT PLAYDEN_PLATFORM_PS5`, so the offline job cannot
`--target` `sls_steam_catalog_search_test`, `library_query_test`, or
`sls_provider_preferences_test` today.

Offline path filters include `src/sls/**`, `tests/sls_*`, `cmake/**`,
and several other trees, but **not** `src/library/**` or
`tests/library_*`.

### Host / macOS CI (for contrast)

`.github/workflows/sls-den-macos.yml` runs `ctest --preset homebrew-host`
only on `sls-manifest-integration` (plus `workflow_dispatch`). It does
not run for `windows-preview-test` or for these task PRs.

## CMake registration versus what Windows actually runs

| Test | CMake target on the base | Windows SLS job | Windows offline job |
| --- | --- | --- | --- |
| `sls_config_fix` | Yes, `BUILD_TESTING` | Yes | No |
| `sls_windows_integration` | **No target** | Yes | No |
| `sls_install_metadata` | Yes, `BUILD_TESTING` | Yes | No |
| `sls_source_resolver` | Yes, `BUILD_TESTING` | Yes | No |
| `sls_luatools_auth` | Yes, `BUILD_TESTING` | Yes | No |
| `sls_authorized_depot_plan` | Yes, `BUILD_TESTING` | Yes | No |
| `sls_source_list` | Yes, `BUILD_TESTING` | Yes | No |
| `sls_manifest_metadata` | Yes, `BUILD_TESTING` | Yes | No |
| `sls_install_job_queue` | Yes, **WIN32 even if testing is off** | Yes | Yes |
| `sls_added_game_registry` | **No target** | Yes | No |
| `sls_zip_inflate` | Yes, **WIN32 even if testing is off** | Yes | Yes |
| `sls_steam_catalog_search` | Yes, `BUILD_TESTING` | **No** (`.cpp` is in `$sources`, the test is not in `$cases`) | No |
| `sls_source_catalog` | Yes, `BUILD_TESTING` | **No** (same: source compiled, test not run) | No |
| `sls_playden_handoff` | Yes, **WIN32 even if testing is off** | No | Yes |
| `sls_native_install_runner` | Yes, `BUILD_TESTING OR WIN32` | No | Yes |
| `sls_provider_preferences` | Only on PR #6, and only under `BUILD_TESTING` | **No** | No |
| `library_query` | Yes, `BUILD_TESTING` (`PlaydenCore.cmake` foreach) | **No** | No |
| `library_organization` | Yes, `BUILD_TESTING` | **No** | No |
| `library_cache`, `library_store` | Yes, `BUILD_TESTING` | No | No |

`sls_added_game_registry` and `sls_windows_integration` therefore run
on Windows only because they are hardcoded in the SLS job. A host
`ctest --preset homebrew-host` never builds them.

Recent account-renewal coverage landed in `sls_luatools_auth_test.cpp`
on the base (`626caec`…`f409262`). That file is already in `$cases`, so
those fixtures are already on the Windows SLS job once they are on a
trigger branch.

## Agent-test implications

- **PRs #1, #3, #4:** once merged to a trigger branch, the new
  assertions run on the existing Windows SLS job. #4 also runs in the
  offline job. No workflow change is required for those three.
- **PR #2:** `steam_catalog_search.cpp` is already compiled in the SLS
  job; the test binary is not. Pagination fixtures will not run on
  Windows until `$cases` grows.
- **PR #6:** the test is portable (`std::filesystem` temp dirs) and is
  header-only with the production sources. It is registered in CMake
  only when `BUILD_TESTING` is on, so neither Windows workflow will
  build or run it.
- **PR #5 `library_query`:** already a CMake test when `BUILD_TESTING`
  is on. The test itself is portable (no POSIX APIs). It needs
  `query.cpp`, `store.cpp`, and pinned `utf8proc` — not the SLS shared
  `$sources`. Windows CI never runs it. Path filters would also miss
  `tests/library_*` and `src/library/**`.
- **PR #5 `library_organization`:** not Windows-portable as written.
  See below. Do not add it to a Windows job until the fixture is
  changed.

## What compiled and ran in this audit

Toolchain on this Linux box, 2026-12-03 (Asia/Jerusalem):

- `x86_64-w64-mingw32-g++` (GCC 14-posix, Debian 14.2.0)
- Wine 10.0 (`wine64` package). There is no `wine64` on `PATH`; the
  64-bit loader is `/usr/lib/wine/wine64`.
- The posix MinGW runtime needs `libwinpthread-1.dll` unless you pass
  `-static`. This audit used `-static-libgcc -static-libstdc++` plus a
  copy of `/usr/x86_64-w64-mingw32/lib/libwinpthread-1.dll` next to the
  exe (or `-static`).

Wine is not a `windows-2022` / clang-cl runner. It is a cheap
cross-check that the sources and tests are portable enough to compile
as 64-bit Windows PE and execute.

### Commands (proven here)

From the repository root. Shared SLS objects match the workflow
`$sources` list. `WINEPREFIX` must be a directory the current user
owns (Wine refuses to initialize under `/tmp` if that directory is not
yours).

```sh
CXX=x86_64-w64-mingw32-g++
FLAGS="-std=c++20 -O0 -g -static-libgcc -static-libstdc++ -static -I src -I tests"
SLS_SOURCES="
  src/sls/manifest_metadata.cpp
  src/sls/source_catalog.cpp
  src/sls/source_resolver.cpp
  src/sls/source_list.cpp
  src/steam/backend/json.cpp
  src/sls/config_fix.cpp
  src/sls/steam_catalog_search.cpp"

# Parser / preference / registry tests that need only the test file
# plus, where noted, json.cpp or the shared SLS sources:
$CXX $FLAGS tests/sls_source_catalog_test.cpp src/sls/source_catalog.cpp \
  -o sls_source_catalog_test.exe
$CXX $FLAGS tests/sls_source_list_test.cpp src/sls/source_list.cpp \
  src/sls/source_catalog.cpp -o sls_source_list_test.exe
$CXX $FLAGS tests/sls_steam_catalog_search_test.cpp \
  src/sls/steam_catalog_search.cpp src/steam/backend/json.cpp \
  -o sls_steam_catalog_search_test.exe
$CXX $FLAGS tests/sls_config_fix_test.cpp src/sls/config_fix.cpp \
  -o sls_config_fix_test.exe
$CXX $FLAGS tests/sls_added_game_registry_test.cpp \
  -o sls_added_game_registry_test.exe
$CXX $FLAGS tests/sls_luatools_auth_test.cpp src/steam/backend/json.cpp \
  -o sls_luatools_auth_test.exe
$CXX $FLAGS tests/sls_install_job_queue_test.cpp $SLS_SOURCES \
  -o sls_install_job_queue_test.exe

# library_query: QueryLibrary + GameId, no Storage
$CXX $FLAGS -I third_party/utf8proc -DUTF8PROC_STATIC \
  tests/library_query_test.cpp src/library/query.cpp src/library/store.cpp \
  third_party/utf8proc/utf8proc.c -o library_query_test.exe

# PR #6 only (file does not exist on the current base):
$CXX $FLAGS tests/sls_provider_preferences_test.cpp \
  -o sls_provider_preferences_test.exe

export WINEDEBUG=-all
export WINEPREFIX="$PWD/.wine-prefix"
/usr/lib/wine/wine64 ./sls_steam_catalog_search_test.exe
# …and the other exes the same way
```

Equivalent on a Windows runner that already has the workflow's
clang-cl environment (not run here):

```text
clang-cl /nologo /std:c++20 /EHsc /I src /c <each $sources file> /Fo:<name>.obj
clang-cl /nologo /std:c++20 /EHsc /I src /I third_party/stb ^
  tests/sls_steam_catalog_search_test.cpp *.obj /Fe:sls_steam_catalog_search.exe
```

For `library_query`, add `/I tests /I third_party/utf8proc
/DUTF8PROC_STATIC` and the three sources listed above. For
`sls_provider_preferences`, the test file plus the shared objects (or
just `/I src`) is enough; the implementation is header-only.

### Results

All of the following built as PE32+ x86-64 and passed under Wine 10.
PR trees were compiled from the PR heads, not mixed with the base
headers.

| Binary | Tree | Result |
| --- | --- | --- |
| `sls_steam_catalog_search` | base `f409262` | PASS (no stdout; asserts) |
| `sls_steam_catalog_search` | PR #2 `7795bb3` | PASS |
| `sls_source_catalog` | base | PASS |
| `sls_source_list` | base | PASS |
| `sls_config_fix` | base | `PASS: reversible config fixes and path safety` |
| `sls_config_fix` | PR #3 `80f0b6f` | PASS, 4 skipped fixture groups (see below) |
| `sls_added_game_registry` | base | `PASS: added-game migration, provenance, persistence and isolation` |
| `sls_added_game_registry` | PR #1 `e8b6667` | PASS, including freshness / downgrade / interrupted-write |
| `sls_install_job_queue` | base | PASS (needs the full `$sources` list) |
| `sls_install_job_queue` | PR #4 `209d389` | PASS, including snapshot regressions |
| `sls_luatools_auth` | base | PASS (link `json.cpp`) |
| `sls_provider_preferences` | PR #6 `e2fe510` | `sls_provider_preferences_test: all assertions passed` |
| `library_query` | base | `library_query_test passed` |
| `library_query` | PR #5 `66656ed` | `library_query_test passed` |

PR #3 under Wine skipped, and reported, four fixture groups:

- file symlink, directory symlink, and symlink backup sidecar:
  “Function not implemented”
- read-only directory: “not enforced on this platform/user”

That matches the skip-and-report design already on the PR. Symlink
coverage is **not** proven here. On a real Windows runner it still
depends on Developer Mode or `SeCreateSymbolicLinkPrivilege`; set
`SLS_REQUIRE_SYMLINKS=1` to fail instead of skip.

### What did not compile under MinGW

`library_organization_test.cpp` fails to compile, as expected:

- test fixture: `mkdtemp`, `mkdir(path, 0700)`, `utimes` (from
  `<unistd.h>`, `<sys/stat.h>`, `<sys/time.h>`)
- `stat` / `st_mode == 0600` owner-only checks

`geteuid`, `fsync`, and `O_CLOEXEC` / `O_NOFOLLOW` are **not** in the
test file. They live in the POSIX storage stack
(`src/platform/storage.cpp`, `src/platform/durable_storage.cpp`,
`src/platform/managed_directory.cpp`). CMake already switches Windows
non-PS5 builds to `windows-playden/storage_windows.cpp`,
`ntfs_security.cpp`, and the Windows managed-directory sources. The
fixture, not the production Windows storage path, is what blocks a
Windows test build.

Compiling the test against those Windows sources under MinGW GCC 14
still failed, for reasons that look toolchain-specific rather than
test-logic:

- `using mode_t = unsigned int` in `managed_directory.h` conflicts
  with MinGW `sys/types.h`
- `storage_windows.cpp` assigns `std::u8string` to `std::string`

Those are why a full organization-store run is left as
**clang-cl / MSVC on Windows**. This audit did not have clang-cl or a
`windows-2022` runner, so that path is unverified.

## Portable equivalent for `library_organization` fixtures

Recommendation only; not applied here.

1. Replace `TemporaryDirectory`'s `mkdtemp("/tmp/playden-organization-XXXXXX")`
   with a unique `std::filesystem::temp_directory_path()` subdirectory
   and scoped `remove_all`, the same pattern already used in PRs #4 and
   #6.
2. Replace the write-failure blocker `mkdir(temporary_path, 0700)` /
   `rmdir` with `std::filesystem::create_directory` on the `*.tmp`
   path (the production code is already blocked by a directory where
   the temp file should go).
3. Replace `Touch` / `utimes` with `std::filesystem::last_write_time`.
4. For `(st_mode & 0777) == 0600`, skip-and-report on Windows, or
   assert the Windows storage ACL via the existing NTFS helpers. The
   POSIX mode bit is not meaningful on NTFS the same way.
5. Drop the unused-on-Windows POSIX headers. `Exists()` can use
   `std::filesystem::exists`.

After that, register and run the test on Windows through the offline
CMake tree (so it links `playden_library` + `playden_storage` with
`storage_windows.cpp`), not through the SLS clang-cl `$cases` list.
The SLS job does not compile the storage stack.

## Coverage that needs a host or PS5

These are out of reach of the existing Windows fixture jobs, even
after the recommended additions:

- Full `ctest --preset homebrew-host` (pinned host deps; the macOS
  workflow is the place this already runs, and only on
  `sls-manifest-integration`).
- PS5 native builds, packaging, and on-console execution.
- Homebrew UI / simulation: `browse.cpp` scopes, filters, sorts,
  simulation-mode folding, and Home shelves. PR #5 already documents
  that its new fixtures are not that UI.
- Worker/UI catalogue “load more” (`start` / `count` /
  `next_start` / `has_more`). PR #2 documents the worker contract and
  leaves the worker/UI untouched.
- The offline workflow’s application, navigation, and bundle steps
  (`playden-windows-offline`, `playden-windows-online`, host CLI).
- The Hubcap live smoke test (secret + `windows-preview-test` only).
- Symlink-safety coverage in `sls_config_fix` when the runner cannot
  create symlinks (skipped unless `SLS_REQUIRE_SYMLINKS=1`).
- Owner-only NTFS ACL behaviour for organization files, until a
  Windows-specific assertion exists.

## Recommended additions (documentation only)

Low-cost path: extend the **existing** SLS integration job. Do not
turn `BUILD_TESTING` on in the offline workflow; that would try to
build a large POSIX-heavy test set. Do not add `library_organization`
until its fixture is portable.

### 1. `windows-sls-integration.yml` — run the missing portable tests

Safe on the current base: add `sls_steam_catalog_search` and
`sls_source_catalog` (sources already compiled). After PR #6 lands,
add `sls_provider_preferences`. After (or with) that, add a separate
`library_query` compile that is not part of `$cases`, because it needs
extra includes and sources and is not an `sls_*` test. Expand the
path filter so library changes start the job.

```diff
--- a/.github/workflows/windows-sls-integration.yml
+++ b/.github/workflows/windows-sls-integration.yml
@@ -6,8 +6,10 @@ on:
     paths:
       - 'src/sls/**'
       - 'tests/sls_*'
+      - 'src/library/**'
+      - 'tests/library_*'
       - '.github/workflows/windows-sls-integration.yml'
       - 'src/steam/backend/steam_install_runner.cpp'
   workflow_dispatch:
@@ -26,7 +28,8 @@ jobs:
           $dir = 'build/windows-sls'
           New-Item -ItemType Directory -Force $dir | Out-Null
           $sources = @('src/sls/manifest_metadata.cpp', 'src/sls/source_catalog.cpp', 'src/sls/source_resolver.cpp', 'src/sls/source_list.cpp', 'src/steam/backend/json.cpp', 'src/sls/config_fix.cpp', 'src/sls/steam_catalog_search.cpp')
-          $cases = @('sls_config_fix', 'sls_windows_integration', 'sls_install_metadata', 'sls_source_resolver', 'sls_luatools_auth', 'sls_authorized_depot_plan', 'sls_source_list', 'sls_manifest_metadata', 'sls_install_job_queue', 'sls_added_game_registry', 'sls_zip_inflate')
+          $cases = @('sls_config_fix', 'sls_windows_integration', 'sls_install_metadata', 'sls_source_resolver', 'sls_luatools_auth', 'sls_authorized_depot_plan', 'sls_source_list', 'sls_manifest_metadata', 'sls_install_job_queue', 'sls_added_game_registry', 'sls_zip_inflate', 'sls_steam_catalog_search', 'sls_source_catalog', 'sls_provider_preferences')
           $objects = @()
           $sharedFailed = $false
```

Add `sls_provider_preferences` to `$cases` only after PR #6 is on the
trigger branch; before that the new case will `BUILD_FAILED` and fail
the job.

Suggested follow-on step in the same job, after the `$cases` loop
(so a library failure is reported the same way). Not applied here:

```powershell
$libInputs = @(
  'tests/library_query_test.cpp',
  'src/library/query.cpp',
  'src/library/store.cpp',
  'third_party/utf8proc/utf8proc.c'
)
& clang-cl /nologo /std:c++20 /EHsc /I src /I tests /I third_party/utf8proc /DUTF8PROC_STATIC `
  @libInputs /Fe:"$dir/library_query.exe"
# then Start-Process / 90s timeout / summary row, same as the existing loop
```

### 2. Optional CMake follow-ups (still not in this PR)

Useful if host `ctest` or the offline job should see the same tests.
Not required for the SLS job, which compiles tests directly.

```diff
--- a/cmake/SlsManifest.cmake
+++ b/cmake/SlsManifest.cmake
@@ -38,6 +38,14 @@ if(BUILD_TESTING AND NOT PLAYDEN_PLATFORM_PS5)
   add_executable(sls_authorized_depot_plan_test "${CMAKE_SOURCE_DIR}/tests/sls_authorized_depot_plan_test.cpp")
   target_link_libraries(sls_authorized_depot_plan_test PRIVATE sls_manifest)
   add_test(NAME sls_authorized_depot_plan COMMAND sls_authorized_depot_plan_test)
+  add_executable(sls_added_game_registry_test "${CMAKE_SOURCE_DIR}/tests/sls_added_game_registry_test.cpp")
+  target_link_libraries(sls_added_game_registry_test PRIVATE sls_manifest)
+  add_test(NAME sls_added_game_registry COMMAND sls_added_game_registry_test)
+  add_executable(sls_windows_integration_test "${CMAKE_SOURCE_DIR}/tests/sls_windows_integration_test.cpp")
+  target_link_libraries(sls_windows_integration_test PRIVATE sls_manifest)
+  add_test(NAME sls_windows_integration COMMAND sls_windows_integration_test)
+  # sls_provider_preferences_test is added by PR #6 in this same block.
 endif()
```

To also run the portable SLS tests inside the offline job without
turning `BUILD_TESTING` on, extend the existing
`if(WIN32 AND NOT PLAYDEN_PLATFORM_PS5)` block the same way
`sls_install_job_queue_test` is declared today, then add matching
“Build and test …” steps. That is a larger offline-workflow change
and is not needed if the SLS job list is extended.

### 3. Pull-request triggers (deferred)

Adding `pull_request` for `windows-preview-test` would run this
coverage before merge. That is a policy change, not required to cover
the tests once they are on the trigger branch, and it is left out of
the recommended patch.

## Limitations

- No MSVC or clang-cl build was run. No `windows-2022` job was
  dispatched (this PR does not change workflows, and task branches do
  not trigger the existing ones).
- Wine 10 is not real Windows. Filesystem, ACL, symlink, and
  `temp_directory_path` behaviour can differ.
- Full `ctest --preset homebrew-host` and PS5 builds were not run
  (pinned `ps5-homebrew-ui` / curl deps are not available here).
- `library_organization_test` was not executed on Windows.
- `library_cache` and `library_store` were not in the agent-test
  scope and were not compiled here; they use the same storage stack as
  organization and likely need a Windows CMake build.
- Flipping `BUILD_TESTING=ON` in the offline workflow was not
  recommended and was not tried; many existing tests still include
  POSIX-only fixtures.

## Questions

1. Is extending the existing SLS `$cases` list (section 1) the
   preferred first workflow change, or should these tests go into the
   offline CMake job instead?
2. Should `library_query` be added in the same SLS job (proven here
   with a direct clang-cl-style compile) or only after a CMake
   `WIN32` special-case?
3. Do you want a follow-up that ports `library_organization_test`
   fixtures as sketched above, before any Windows job runs it?
4. Should `sls_added_game_registry` and `sls_windows_integration`
   get CMake targets so host `ctest` matches the Windows SLS job?
5. Was omitting `sls_source_catalog` from `$cases` deliberate? This
   plan treats it as an oversight and recommends adding it.
