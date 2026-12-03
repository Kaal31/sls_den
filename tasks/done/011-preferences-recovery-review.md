# 011: Preference replacement and interrupted-write recovery (PR #6)
Base branch: task/005-provider-preference-regression
## Goal
Complete the Windows replacement recovery contract.
## Details
Review revised head e2fe510. A failed restore may leave only .sls-den-save-bak and LoadSelection currently does not recover that case. Prefer native atomic replacement where available or an explicit recoverable backup contract; never delete the sole valid file. Test interrupted publication, invalid/corrupt current data, stale backup, Unicode paths and blocked temporary writes. Keep current canonical CSV semantics. Scope: PR #6 preference files and tests only; no provider endpoints or credentials.
## Acceptance
Update PR #6, demonstrate recovery with synthetic temporary files on available platforms, report limitations. No independent merge or workflow edits.

## Result
Updated PR #6 (head 6f6b420, commit "Use native atomic replace and recover backup-only preference state"). Comment: https://github.com/Kaal31/sls_den/pull/6#issuecomment-7370855318
- Windows SaveSelection now uses MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH); no move-aside; stale `.sls-den-save-bak` removed after successful save. POSIX unchanged (rename).
- LoadSelection: valid live file wins; missing/invalid live falls back to valid `.sls-den-save-bak` and restores it if live is missing. Never deletes; output untouched on failure; CSV semantics unchanged.
- New test InterruptedPublicationRecovery: backup-only, corrupt current, both invalid, stale backup, leftover .tmp, Unicode paths, blocked temp write. Fixtures fail on old header (6 failures), pass on new.
- Verified: g++ -Wall -Wextra, ASan+UBSan, mingw-w64 static cross-build run under wine (all pass).
- Not verified: real Windows/NTFS, sharing violations/AV locks, power-loss durability, ctest/PS5 builds.

## Follow-up (external review, DeepSeek)
Review of PR #6 after 011 raised 4 claims; #1 (unchecked close/no fsync), #2 (unreadable live file fell back to stale backup), #4 (restore race) were real and fixed in 36f037b with fixtures; #3 (shared path.tmp across concurrent processes) is real but out of scope (single-process app) and documented as a limitation. Restore now never replaces an existing live file. Tests: g++ plain, ASan/UBSan, mingw+wine pass. Details: PR #6 comment.
