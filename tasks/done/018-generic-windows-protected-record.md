# 018-generic-windows-protected-record

Implement isolated generic Windows current-user DPAPI record helper following task 017, 64 KiB plaintext bound, private non-roaming root, bounded reads and atomic replace. Dummy bytes only. No real credential migration, account/provider authentication, credential_adapter edits, content access, installer or workflow changes. Tests and dependency notes. PR to windows-preview-test.

Read DECISIONS-2026-12-03.md. Record tests, limitations and questions in Result. No independent merges or private Unchained access.

## Result
PR: https://github.com/Kaal31/sls_den/pull/15 (base windows-preview-test, branch task/018-generic-windows-protected-record; not merged). Docs: `docs/windows-protected-record.md`.

Contract: `playden::windows::ProtectedRecordStore(root, hooks)` with Put/Get/Clear; status enum (ok, not_found, unsupported, invalid_key/root/plaintext, too_large, untrusted_file, corrupt, protect_failed, io_error). Key `[A-Za-z0-9._-]{1,64}`, no leading dot; file `<root>/<key>.v1`. Plaintext 1..64 KiB; ciphertext read cap 80 KiB. CryptProtectData/CryptUnprotectData, user scope, CRYPTPROTECT_UI_FORBIDDEN, entropy bound to key (copying a file to another key fails). Root caller-supplied or `DefaultRoot(app_dir)` = `%LOCALAPPDATA%\<app_dir>\protected-records` (non-roaming), dirs/files via existing ntfs_security private helpers. Put: rejects untrusted published/stale temp, private temp first, flush, MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH), re-verify ACL, unpublished temp deleted on failure, previous generation kept. Get never reads temp, no fallback. Clear: temp then published, missing = ok. Non-Windows: stub (`protected_record_stub.cpp`) returns kUnsupported, writes nothing. Isolated: no credential_adapter, CMake, workflow, migration, auth changes; intended registration documented only.

Tests (`tests/windows_protected_record_test.cpp`, dummy bytes): g++ stub path with ASan/UBSan passes. mingw-w64 (-lcrypt32) under Wine 10 passes: round-trip, sizes 1/2559/2560/2561/64KiB/64KiB+1, key validation, overwrite, stale temp, truncated/empty/oversized files, key binding, Clear, fault injection (failed rename/temp create keep previous byte-identical, untrusted published/temp, post-publish ACL loss, directory at record path, relative root).

Limitations: Wine's DPAPI/ACL are not real Windows. The real NTFS ACL suite is skipped under Wine (EnsurePrivateDirectory unsupported) and the logic suite uses permissive hooks (labelled, not a security check); Wine does not detect a flipped ciphertext byte (asserted only on real Windows). Not run on real Windows, MSVC or PS5. No power-loss directory durability claim. Single cooperating writer. Zeroization is best-effort. Not in any CMake target or workflow.

Questions:
1. Should empty plaintext stay rejected (currently kInvalidPlaintext)?
2. Is key-bound entropy acceptable, or should callers supply record-specific entropy?
3. Which app directory name should `DefaultRoot` use, and should the helper own root creation or the caller?
4. OK to register in the Windows CI list and CMake (`playden_protected_record`) as a separate approved step?
5. Should a `.tmp` surviving Clear/Put with untrusted ACL ever be force-removed, or always require manual clear?

## Security review follow-up (2026-12-10)
Strict review of PR #15 pushed as `1c54fe7` (Balzamus). Fixed, each with a test that failed first: Win32 reserved device names as keys (CON/NUL/COM1/...), NTFS case-insensitive key collisions (entropy now folds ASCII case), `Clear` leaving the published record when a stale temp is untrusted (now removes the record first), a leftover temp after `create_private_file` failure, `DefaultRoot` app_dir validation, and docs that overstated "previous generation kept" (post-publish ACL failure leaves the new generation published). Also hardened without a failing test: checked `CloseHandle` before replace, RAII zeroize+LocalFree of DPAPI blobs. Verified: mingw-w64 static under Wine, and stub with g++ 14 ASan/UBSan. Not verified on real Windows (Wine skips protected-DACL and tamper-detection suites). Details: https://github.com/Kaal31/sls_den/pull/15#issuecomment-7585595815
