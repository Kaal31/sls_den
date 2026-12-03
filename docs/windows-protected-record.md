# Windows protected record helper (task 018)

Isolated implementation of the contract in
`docs/protected-storage-capacity-design.md` (task 017, PR #10) and
`DECISIONS-2026-12-03.md` §017. Not wired into any target, workflow,
`credential_adapter`, or account flow.

Files: `windows-playden/protected_record.hpp`, `protected_record_windows.cpp`,
`protected_record_stub.cpp` (non-Windows), `tests/windows_protected_record_test.cpp`.

## Contract
- `ProtectedRecordStore(root, hooks={})`; `Put` / `Get` / `Clear` by key.
- Key `[A-Za-z0-9._-]{1,64}`, not starting with `.`; file `<root>/<key>.v1`.
- Plaintext 1 byte .. 64 KiB (`kProtectedRecordLimit`); empty and >64 KiB rejected.
- `CryptProtectData`/`CryptUnprotectData`, current-user scope (no
  `CRYPTPROTECT_LOCAL_MACHINE`), `CRYPTPROTECT_UI_FORBIDDEN`, key-bound entropy
  (`playden.protected-record.v1:<key>`), so ciphertext copied to another key fails.
- Root: caller-supplied absolute path; `DefaultRoot(app_dir)` gives
  `%LOCALAPPDATA%\<app_dir>\protected-records` (non-roaming; never `%APPDATA%`).
  Directories/files use the existing `ntfs_security` owner-only protected DACL helpers.
- Reads: published file only (never `.tmp`), ACL checked, ciphertext cap 80 KiB,
  plaintext re-checked <= 64 KiB; failures are errors with no fallback.
- `Put`: refuses if the published file or a stale temp is untrusted; creates a private
  temp before writing, `FlushFileBuffers`, `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)`,
  re-verifies the published ACL; on any failure deletes the unpublished temp and leaves
  the previous generation.
- `Clear`: private temp, then published file; missing = OK; reparse/directory refused.
- Non-Windows: every call returns `kUnsupported`; nothing is written.
- Plaintext/DPAPI output buffers are zeroized best-effort.

## Dependencies / intended registration (not applied)
- Windows: `crypt32` (DPAPI), `advapi32`, and `playden_ntfs_security` (already defined in
  `cmake/PlaydenCore.cmake`). Example intended target (NOT added to CMake here):
  `add_library(playden_protected_record STATIC windows-playden/protected_record_windows.cpp)`
  linking `playden_ntfs_security crypt32`; non-Windows uses `protected_record_stub.cpp`.
- Intended CI registration (not applied; workflow changes need approval): a case in the
  Windows test job compiling `tests/windows_protected_record_test.cpp` +
  `protected_record_windows.cpp` + `ntfs_security.cpp` with `-lcrypt32 -ladvapi32`.

## Tests / limits
Linux g++ (ASan/UBSan) stub path, and mingw-w64 under Wine. Wine's DPAPI and ACL APIs are
not real Windows: the real-NTFS-ACL suite is skipped there, the logic suite runs with
permissive hooks (clearly labelled), and ciphertext tamper detection is only asserted on
real Windows. Not verified on real Windows, MSVC, or PS5. Durability across power loss is
not claimed (same as the Windows preview Storage).
