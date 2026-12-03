# 021-cloud-status-directory-fix

On task/009-existing-cloud-save-audit, narrowly fix missing Windows CloudService status-directory creation identified in task 009, using existing storage semantics. Synthetic temporary paths, missing versus invalid directory and persistence failure tests. No sync protocol, real save, credential or workflow changes. Update PR #13.

Read DECISIONS-2026-12-03.md. Record tests, limitations and questions in Result. No independent merges or private Unchained access.

## Result
PR: https://github.com/Kaal31/sls_den/pull/13 (comment: https://github.com/Kaal31/sls_den/pull/13#issuecomment-7371340912)
Branch: `task/009-existing-cloud-save-audit` (`ea654ec` on top of the earlier audit commit `381471a`), targeting `windows-preview-test`. Production change is limited to Windows `SaveStatus` in `src/steam/cloud_service.cpp`, plus `tests/cloud_service_test.cpp` and a verification note in `docs/existing-cloud-save-audit.md`. No sync protocol, credential, real-save, or workflow changes. Nothing merged. No Unchained access.

### Fix
Windows `SaveStatus` no longer treats `is_directory`'s error for a missing path as a hard failure (the Wine `Jobs()` gap). It now calls `create_directory` with the same semantics as `mkdir` on the other platforms: create a missing folder, accept an existing directory, fail closed if the path is a file or cannot be created. Creation is still one level, not recursive.

New `StatusDirectoryPersistence` fixtures use synthetic temporary paths only:

- Missing state folder (parent exists): the folder is created and `cloud-status.txt` is published, then comes back after `Shutdown` + `Restore`.
- Invalid path: a regular file where the state directory is expected is left unchanged.
- Persistence failure: `cloud-status.txt.playden-partial` is already a directory, so the write is not published. After restart, only the successfully published status is restored.

`Finish` still applies the in-memory report when the disk write fails; that was already its behavior and was not changed.

### Tests
Linux g++ 14.2, C++20, against the real sources (no CMake). `cloud_service_test` printed `cloud service tests passed` unsanitized and with ASan+UBSan (`ASAN_OPTIONS=detect_leaks=1:halt_on_error=1`, `UBSAN_OPTIONS=halt_on_error=1`).

```sh
g++ -std=c++20 -O0 -g -I src -I tests \
    tests/cloud_service_test.cpp src/steam/cloud_service.cpp src/library/store.cpp \
    -pthread -o cloud_service_test
./cloud_service_test

g++ -std=c++20 -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I src -I tests tests/cloud_service_test.cpp src/steam/cloud_service.cpp \
    src/library/store.cpp -pthread -o cloud_service_test_asan
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 ./cloud_service_test_asan
```

Before this change, a MinGW `cloud_service_test.exe` built with `x86_64-w64-mingw32-g++ -static-libgcc -static-libstdc++ -static` failed under Wine 10 (`/usr/lib/wine/wine64`) at `tests/cloud_service_test.cpp:161` (`Jobs()`: `cloud-status.txt` missing after Sync). After the fix, that existing check and the new cases pass under Wine. `steam_cloud_test` was not re-run (unchanged; still no MinGW curl, Mbed TLS, or zlib).

### Limitations
- No MSVC, clang-cl, real Windows runner, full CMake/`ctest`, or PS5 build. Windows Actions still do not run on this branch or PR.
- Wine also printed the pre-existing `wine32`/`rundll32.exe` loader note when the prefix was first used; the passing run used the existing prefix.

### Questions
1. `Finish` still updates the in-memory snapshot when `SaveStatus` fails. Should a failed publish be visible to the UI, or is memory-ahead-of-disk acceptable until the next successful write?
2. Directory creation is still one level, like `mkdir`. Should a missing parent also be created, or stay fail-closed?
