# 025: Preserve unreadable local download preferences
Base branch: task/024-local-download-preference-persistence

Follow up on task 024 in its dependent PR #17. Narrowly preserve an existing unreadable default-volume or dismissed-download preference before any replacement, or fail closed without overwriting it. Use existing native local persistence helpers. Synthetic preference fixtures only; no content operations, acquisition, authorization, manifest, installer journal or shared UI changes. Report exact tests and limitations. Do not independently merge or edit workflows.

## Result
Implemented in `cf76a82` on `task/025-preference-unreadable-recovery`. Dependent PR: https://github.com/Kaal31/sls_den/pull/19, base `task/024-local-download-preference-persistence` (PR #17 head `998d257`).

- `SaveDefaultVolume` and `SaveDismissed` now move an existing file that cannot be opened aside as `<file>.unreadable-N` (first free N up to 99; never removed or overwritten) before the first write, the same way `SaveRegistry` does. If the move fails nothing is written: the file is untouched, no `.tmp` is left, `Snapshot().default_volume_saved` is false, and the next save tries again. The registry uses the same helper (`KeepUnreadableFile`) with unchanged behavior.
- A file that could not be opened at load time is also kept aside by the next save even if it opens by then (its content was never seen).
- "Unreadable" = `fopen(path, "r")` fails with anything but ENOENT. A readable file with content the loader does not understand is not unreadable and is replaced by the next save as before (same as the registry). A directory at the path opens on POSIX, so it is not set aside; the blocked-replace behavior from task 024 is unchanged.
- Files changed: `src/installs/install_service.cpp`, `src/installs/install_service.h` (two private flags), `tests/install_service_test.cpp`. Nothing else is touched.
- Tests (synthetic files only; all failed before the fix): POSIX mode-0 files kept aside byte for byte, second aside does not overwrite the first, unreadable-at-start but readable-later, unmovable (read-only folder) refuses the save and then succeeds once writable; Windows files held open without sharing refuse the save and are kept on the next one; malformed but readable content is replaced with no aside.
- Results: g++ 14 plain and ASan/UBSan pass. mingw-w64 static under Wine 10: the new and the task-024 preference tests pass. The full `install_service_test` still stops at the known pre-existing Wine failures (`WaitingJobsDontBlockTheQueue`, the `runner.removed` path checks, a read-only-folder check Wine does not enforce, `RootFor` path separators); a non-fatal comparison run shows the base branch fails identically and nothing new fails. Not run on real Windows; no CMake or CI run.
- Limitations: an I/O error midway through reading an opened file is not detected; a default-volume file naming an unmounted volume is readable, so it is not set aside; at most 99 asides per file; no user-facing reset or restore of asides; the POSIX tests are skipped for a user whose rights ignore file modes (root).
- Open questions: (1) should a user-visible message or reset action for set-aside preferences follow (shared UI is out of scope here)? (2) should the registry also remember "unreadable at load" as these two preferences now do?

## Review follow-up (DECISIONS 025)
Commit `0fe6257` on `task/025-preference-unreadable-recovery` (PR #19).

- **Partial read errors:** if a preference file opens but a read fails partway (`ferror`, not end of file), it is now treated as unreadable at load. The partly read value is not trusted: the default-volume choice falls back to the default (the rest of that file is read too, so an error after its first line is noticed) and the dismissals read so far are dropped. The next save keeps the file aside as `<file>.unreadable-N`, or refuses if it cannot. Test (Linux only): `PreferenceReadErrorPartwayIsUnreadableAtLoad`, using seccomp user-notification fault injection in a forked child; it failed before the change. Not tested on Windows/Wine (no injection there).
- **Write fails after the move-aside:** confirmed by `FailedWriteAfterSetAsideLeavesTheOriginalPathEmpty` (POSIX, injected `fsync` failure). The old file is in `<file>.unreadable-1` byte for byte, and the **original path is left with no file**. No `.tmp` is left, the in-memory value is kept, `default_volume_saved` is false, and the next save writes the original path again. Only when the move-aside itself fails is the original file left as it was.
- **Registry limitation:** the job registry does not yet remember "unreadable at load" (a registry that could not be opened at start but opens again before the next save is replaced by that save). This is a separate change and is not implemented here.
- Side effect: on POSIX a directory at a preference path reads with an error, so it now counts as unreadable at load and the next save tries to move it aside.
- Tests: g++ 14 plain and ASan/UBSan pass. mingw-w64 under Wine: preference tests pass; the full `install_service_test` stops at the same pre-existing failures as the 024 base, nothing new.

## Review follow-up 2 (DECISIONS 2026-12-13)
Commit `884fecb` on `task/025-preference-unreadable-recovery` (PR #19).

- A directory at `.playden-default-volume` or `.playden-downloads-dismissed` is now an invalid target, not an unreadable file. It is not flagged as unreadable at load and is never moved aside. The save is refused, the directory is left as it is, no `<file>.unreadable-N` or `.tmp` is created, and the in-memory value is kept (`default_volume_saved` is false). This holds when the directory is there at load and when it appears before a save, on POSIX and Windows.
- Detection uses `stat`, which follows symbolic links, so a link to a directory is refused the same way; neither the link nor its target is moved or changed. A dangling link is not a directory and follows the existing unreadable-file rules. The registry does not pass the flag, so it is unchanged.
- Tests (failed before the change): `DirectoryAtPreferencePathsAtLoadIsRefused`, `DirectoryAtPreferencePathsBeforeSaveIsRefused`, and POSIX `SymlinkToDirectoryAtPreferencePathsIsRefused`.
- Results: g++ 14 plain and ASan/UBSan pass. mingw-w64 under Wine: the preference tests pass; the full test stops at the same pre-existing failure, and a non-fatal comparison against the 024 base shows the same failures on both, nothing new.
