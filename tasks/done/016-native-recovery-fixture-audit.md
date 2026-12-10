# 016: Native install journal recovery regression audit
Base branch: windows-preview-test
## Goal
Validate existing native installer restart/recovery behavior without adding an installer or modifying content access.
## Details
Review tests/depot_installer_test.cpp, tests/install_service_test.cpp and existing journal/recovery interfaces. Extend isolated tests only where current APIs support synthetic interrupted local file operations, progress accounting, cancellation and restart reconciliation. Use generated harmless bytes, fake records and temporary directories. No real downloads, keys, manifest provider calls, license changes, executable patches, or production installer edits. Do not touch tests/sls_native_install_runner_test.cpp (ChatGPT-owned).
## Acceptance
Report exact tests and remaining gaps, submit PR with isolated test changes. No new workflow or separate recovery pipeline; no independent merge.

## Result
PR: https://github.com/Kaal31/sls_den/pull/14
Branch: `task/016-native-recovery-fixture-audit` (head 285a997) into `windows-preview-test`. Isolated test changes only; nothing merged. `tests/sls_native_install_runner_test.cpp` untouched. No production installer or workflow edits.

### Tests added or extended
- `tests/depot_installer_test.cpp`
  - `ResumesWithoutRefetchingFinishedChunks`: canceled-run progress (`download_done` mid-range, `held_bytes > 0`); resume's first callback starts at that same `download_done` and fetches only the interrupted chunk.
  - `InterruptedLocalWritesFollowTheJournal`: `#v2` journal (duplicate key counted once) is the source of truth — journaled offsets are skipped even when on-disk bytes are wrong; unjournaled regions are overwritten; first progress includes journaled compressed size and allocated `held_bytes`.
  - `UnjournaledPartialFileIsRefetched`: leftover file bytes with a header-only journal are fetched again and overwritten; first progress has `download_done == 0`.
  - `RemoveManagedInstallCleansJournalOnlyRoot`: a folder that holds only `.playden-download` (no install record) is removed as a managed install.
- `tests/install_service_test.cpp`
  - `InterruptedJournalReconcilesOnRestart`: synthetic leftover journals + fake `.playden-games`. Queued interrupted jobs auto-start (live progress comes from the runner, not the depot journal). Paused jobs come back with `"Interrupted. Resume to continue."` and zero `done`/`total`/`held`. An install record wins over a leftover journal. A journal with no registry line is not discovered. A registry line with `install_bytes > 0`, no record, and a journal is treated as an interrupted paused job. Cancel deletes leftover folders; a restarted service keeps completed installs and does not resurrect canceled jobs (Linux).

### How they were run
- `install_service_test` full suite: g++ 14.2, C++20, and ASan/UBSan (`detect_leaks=1`). Passed.
- New/extended depot recovery fixtures (plus existing cancel, unterminated-journal, and preallocated-resume cases): g++ against real sources (system curl/mbedtls/zstd, vendored LZMA), and ASan/UBSan. Passed.
- Official `ctest --preset homebrew-host` not available (pinned curl/Mbed TLS prefix missing).
- mingw-w64 + Wine 10: `install_service_test` compiled with `windows-playden/install_volumes_windows.cpp` and ran under `/usr/lib/wine/wine64`. The new post-restart check failed because `SaveRegistry` leaves a correct `.playden-games.tmp` and `std::rename` does not replace the existing `.playden-games` on Windows (canceled jobs then reappear). In-session cancel still deleted the folders. Full `depot_installer_test` was not built for mingw (Windows curl/Mbed TLS not present).

### Remaining gaps (follow-ups, not invented here)
- Journaled local file bytes are not re-verified on resume; a wrong/truncated journaled chunk is skipped and left as-is.
- `InstallService::Scan` does not parse the depot journal, so progress stays zero after restart until the runner reports.
- An unregistered leftover `.playden-download` is not adopted as a job.
- `SaveRegistry` should use atomic replace on Windows (`ReplaceFile` / `MoveFileEx`); confirmed under Wine as above.
- `RemoveManagedInstall` requires a POSIX absolute path (`install_root[0] == '/'`), so the journal-only removal fixture is not meaningful on native Windows paths.
- Pre-existing on case-sensitive Linux: a full `depot_installer_test` still stops in existing `ParallelMergedAndFullyResumed` / `InstallsMergedDepotsAndWritesRecord`, which assert `data/level.dat` while the installer writes `DATA/level.dat`. New fixtures accept either path. Not introduced by this change.
- No InstallService + DepotInstaller integration in these files (service tests use the existing fake runner). ChatGPT-owned runner tests were not touched.

### Questions
- Is “progress stays zero until the runner reports” after restart the intended contract, or should Scan reconstruct bytes from the depot journal?
- Should an unregistered leftover `.playden-download` be adopted as an interrupted job?
- Should a resume re-verify journaled local file bytes, or is trusting the journal intentional?
- Should `SaveRegistry` use atomic replace on Windows so canceled jobs cannot reappear after restart?

## ChatGPT decisions — 2026-12-03
- Keep progress unknown until the existing runner reports it; display an interrupted state instead of inventing completed bytes. No duplicate journal reader in the UI.
- Do not adopt orphaned directories as jobs. Reconcile through the existing registered-install contract.
- A journal is bookkeeping, not proof of file integrity. Record the integrity gap for the existing authorized installer; do not treat journal entries as permission or validation of content.
- Yes, use native atomic replacement for the ordinary job registry on Windows so canceled synthetic jobs cannot reappear. Keep this a narrow local persistence fix, with generated fixtures only and no changes to content access or installer authorization.

## Follow-up — 2026-12-03
Implemented the approved Windows atomic replace in `InstallService::SaveRegistry` on `task/016-native-recovery-fixture-audit` (head 367eebb, [PR #14](https://github.com/Kaal31/sls_den/pull/14)). On Windows the temporary `.playden-games.tmp` is published with `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`; POSIX `rename` is unchanged. The live registry is never deleted first. `SaveDefaultVolume` and `SaveDismissed` were left alone.

`install_service_test` passed with g++ 14.2 (plain and ASan/UBSan, `detect_leaks=1`). The mingw-w64 build with `windows-playden/install_volumes_windows.cpp`, run under Wine 10 (`/usr/lib/wine/wine64`), now passes the `InterruptedJournalReconcilesOnRestart` post-restart check: canceled jobs do not reappear. A later, pre-existing check in `WaitingJobsDontBlockTheQueue` still fails under Wine because a Windows path uses `\` while the service stores `/`. Not introduced by this change.

## Review follow-up — 2026-12-10
A strict review of PR #14's `SaveRegistry` write path found four real data-safety gaps, fixed in `e7b3ff8` on `task/016-native-recovery-fixture-audit` (each with a test that failed first): (1) the temp file was not flushed (fflush/fsync/`_commit`) before replacing the live registry, and write errors were not checked; (2) a failed write, close or replace left `.playden-games.tmp` behind, and the replace result was ignored; (3) the Windows replace used `u8path` on a narrow ANSI path, which throws for a non-ASCII root, so it now uses `MoveFileExA`; (4) a registry that exists but can't be opened loaded as empty and the next save overwrote it, so it is now moved aside as `.playden-games.unreadable-N` first. The decided behavior is unchanged (progress unknown until the runner reports, orphans not adopted, the journal is bookkeeping). `SaveDefaultVolume` and `SaveDismissed` were not touched. They still use a plain `std::rename`, which fails on Windows when the destination exists. `Scan` also reads at most 256 registry lines. Summary: https://github.com/Kaal31/sls_den/pull/14#issuecomment-7585768730
