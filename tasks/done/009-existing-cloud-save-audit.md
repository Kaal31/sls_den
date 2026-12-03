# 009: Existing Steam cloud save mapping and offline conflict regression
Base branch: windows-preview-test

## Goal
Prepare Phase 5 using PlayDen's existing cloud save pipeline rather than introducing a redundant synchronization system.

## Details
- Start from validated base 74a98919d15cea7e4e8d5f1b9e30e9ce5353e47c or a newer validated head.
- Inspect src/steam/backend/cloud_mapping.*, cloud_sync.*, steam_cloud_runner.*, src/steam/cloud_service.* and tests/cloud_service_test.cpp / tests/steam_cloud_test.cpp.
- Inventory already implemented local path mapping, upload/download planning, conflicts, retries, interrupted operations, offline behavior, and account separation. Identify concrete missing functionality.
- Extend existing independent cloud tests with generated local save files or synthetic records, prioritizing local/remote conflicts, absent/deleted files and disconnect/restart behavior where supported by current APIs. Do not add new cloud services, endpoints or credentials. No real network or real saves.
- Limit edits to existing cloud test files and a small audit document under docs/. Do not edit production sync, runtime, shared UI, installer, authentication or workflows. Report production gaps as follow-ups rather than inventing behavior.
- Respect the task-board prohibition on accessing or referencing private Unchained code.

## Acceptance
- Existing and added standalone tests pass where local dependencies allow.
- Audit distinguishes implemented, fixture-tested and missing functionality and names relevant existing interfaces for each gap.
- Submit PR from task/009-existing-cloud-save-audit targeting windows-preview-test. Record exact tests, limitations and questions. Do not merge independently.

## Result
PR: https://github.com/Kaal31/sls_den/pull/13
Branch: `task/009-existing-cloud-save-audit` (`381471a`) on top of `windows-preview-test` (`a5ff781`, newer than the validated base `74a9891`; the cloud sources and their tests are unchanged between those commits). Docs + existing test files only: `docs/existing-cloud-save-audit.md`, `tests/steam_cloud_test.cpp`, `tests/cloud_service_test.cpp`. No production, workflow, or authentication changes. Nothing merged. No real network, credentials, or real saves.

### Audit summary
PlayDen already has a usable Cloud pipeline: Windows path mapping into the Wine/prospero prefix, Check/Apply planning, player conflicts (timestamps never pick a winner), first-overwrite and account confirmation, backups, baseline/index restart state, QuickCheck drift, and `CloudService` jobs. The main Phase 5 gaps are:

- No automatic retry and no resume of an interrupted Apply (downloads already written are not rolled back).
- No offline queue: unreachable Steam fails Check; QuickCheck stays `Drift::kUnknown` even when local files drifted.
- Previously synced deletes are always a player conflict; automatic delete of the other side does not exist.
- One baseline/index file per game, not per account, so a later sync for account B overwrites account A's agreement.
- Quota / max file counts, changelist deltas, and encrypted transfers are not handled (deltas and encryption are refused).

New fixtures cover local and remote deletes, `RemoteState::kDeleted` / `kForgotten`, absent new files, disconnect, HTTP cancel, a later download failure leaving the first file, and a new `CloudSync` over the same state folder (restart). Service tests cover NeedsAccount, a retried failed Sync, and status restore including `first_overwrite` after Shutdown into a new `CloudService`.

### Tests
Linux g++ 14, C++20, against the real sources (no CMake; pinned `scripts/network-deps` archives are not present). Both binaries printed their "tests passed" line, plain and with ASan+UBSan (`ASAN_OPTIONS=detect_leaks=1:halt_on_error=1`, `UBSAN_OPTIONS=halt_on_error=1`).

```sh
g++ -std=c++20 -O0 -g -I src -I tests \
    tests/cloud_service_test.cpp src/steam/cloud_service.cpp src/library/store.cpp \
    -pthread -o cloud_service_test
./cloud_service_test

g++ -std=c++20 -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I src -I tests tests/cloud_service_test.cpp src/steam/cloud_service.cpp \
    src/library/store.cpp -pthread -o cloud_service_test_asan
./cloud_service_test_asan

g++ -std=c++20 -O0 -g -ffunction-sections -fdata-sections \
    -I src -I tests -I third_party/stb \
    tests/steam_cloud_test.cpp \
    src/steam/backend/cloud_sync.cpp src/steam/backend/cloud_mapping.cpp \
    src/steam/backend/cloud_messages.cpp src/steam/backend/steam_cloud_runner.cpp \
    src/steam/backend/app_info.cpp src/steam/backend/proto_wire.cpp \
    src/steam/backend/gzip.cpp src/steam/backend/depot_manifest.cpp \
    src/steam/backend/vdf.cpp src/steam/backend/http_client.cpp \
    src/steam/backend/native_network.cpp src/library/store.cpp \
    -pthread -lmbedtls -lmbedcrypto -lmbedx509 -lz -lcurl \
    -Wl,--gc-sections -o steam_cloud_test
./steam_cloud_test
```

The steam cloud sanitizer build used the same sources with `-fsanitize=address,undefined -fno-sanitize=vptr` (`-fno-sanitize=vptr` only because this standalone link does not include `CmClient`; tests use `CloudHooks`). `--gc-sections` drops the unused `CloudSync(CmClient&, HttpClient&)` constructor.

MinGW: `x86_64-w64-mingw32-g++` built `cloud_service_test.exe`. Under Wine 10 (`/usr/lib/wine/wine64`) the existing `Jobs()` check that `cloud-status.txt` exists after Sync failed: Windows `SaveStatus` treats a missing state folder as an error when `is_directory` sets `directory_error`, so it never creates the file. Production was not edited. `steam_cloud_test` was not cross-compiled (no MinGW curl, Mbed TLS, or zlib).

### Limitations
- No MSVC, clang-cl, real Windows runner, full CMake/`ctest`, or PS5 build. Windows Actions still do not run on task branches or PRs.
- Live `CmClient` / `HttpClient` transport and cancel paths were not exercised.
- Backup pruning, encrypted tickets, quota, and ambiguous mapping errors remain untested.
- Wine also printed a pre-existing `wine32`/`rundll32.exe` loader note.

### Questions
1. Should a later failure in `CloudSync::Apply` roll back already-written local downloads, and should a transfer journal resume an interrupted batch?
2. Should `QuickCheck` report `Drift::kLocal` when Steam is unreachable but the on-disk index shows local changes? Today it stays `kUnknown`.
3. Should baselines and indexes be stored per account so switching accounts cannot overwrite the other account's last agreement?
4. Is it intended that a previously synced delete is always a player choice, never an automatic delete of the other side?
5. Should one unmappable save location keep failing the whole game (`SaveMapping::usable()`), or be skipped like a missing game folder (`Action::kUnavailable`)?
6. Should Phase 5 add automatic retry inside `CloudSync`, or keep "try again" as the only recovery?
7. Should a follow-up fix Windows `SaveStatus` so a missing state folder is created instead of treated as a hard error?
