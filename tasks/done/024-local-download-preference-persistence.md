# 024: Local download preferences persistence
Base branch: windows-preview-test

Resolve the narrow local preference replacement defects noted in task 016: repeated saves of default volume and dismissed download-list preferences on Windows. Reuse established atomic local storage semantics; keep previous preference data if replacement fails. Synthetic temporary directory and dummy preference tests only. Do not touch acquisition, content, manifest or entitlement code, installer journal interpretation, or the shared application UI. Coordinate with PR #14 before changing any overlapping files; use a dependent PR if needed. Report tests, limitations and questions. No independent merge or workflow edits.

## Result
Implemented in `998d257` on `task/024-local-download-preference-persistence`, branched from `task/016-native-recovery-fixture-audit` (PR #14 head `e7b3ff8`). Dependent PR: https://github.com/Kaal31/sls_den/pull/17, base `task/016-native-recovery-fixture-audit`. It is meant to target `windows-preview-test` after #14 merges.

- `SaveDefaultVolume` and `SaveDismissed` now share a `SaveFileAtomically` helper with `SaveRegistry`. It writes `<file>.tmp`, checks the writes, flushes (`fflush` + `fsync`/`_commit`) and closes, then publishes with `MoveFileExA(REPLACE_EXISTING | WRITE_THROUGH)` on Windows or `rename` on POSIX. On any failure the saved file stays as it was and the temporary file is removed. `SaveRegistry` behavior is unchanged.
- Before: Windows CRT `rename` failed when the destination existed, so repeated default-volume and dismissal saves were dropped. `SaveDismissed` left its `.tmp` behind after a failed replace.
- Tests added (synthetic temp dirs, dummy preferences): repeated saves plus restart; blocked replace; POSIX injected `fsync` failure. Each failed on the old code (repeated saves under Wine; leftover dismissed temp; no flush and a replaced file on a failing fsync).
- Results: g++ 14 plain and ASan/UBSan pass. mingw-w64 under Wine 10: the new tests pass; the full `install_service_test` still stops at the pre-existing path-separator failures.
- Only `src/installs/install_service.cpp` and `tests/install_service_test.cpp` changed. No acquisition, content, manifest, entitlement, journal or UI code touched. Not tested on real Windows.
- Open question: a preference file that exists but can't be read still loads as empty and is overwritten by the next save. Should it be set aside like the registry?
