# 020-library-organization-portability

Prepare portable existing library_organization_test fixtures on task/006-library-filter-regression. Preserve POSIX permission assertions where applicable. No production storage changes. Report tests and blockers; update PR #5 or dependent PR.

Read DECISIONS-2026-12-03.md. Record tests, limitations and questions in Result. No independent merges or private Unchained access.

## Result
Updated existing PR #5 (https://github.com/Kaal31/sls_den/pull/5) on `task/006-library-filter-regression` with commit `5f85446`. Test-only change to `tests/library_organization_test.cpp`. No production storage changes, no new PR, not merged. Comment: https://github.com/Kaal31/sls_den/pull/5#issuecomment-7371411579

Fixtures now use `std::filesystem::temp_directory_path()` with RAII `remove_all`, `create_directory` for the `*.tmp` write-failure blocker, and `last_write_time` instead of `utimes`. POSIX `(st_mode & 0777) == 0600` checks remain under `#ifndef _WIN32`. The storage root is a not-yet-created child of the unique temp directory so Windows `EnsureRootDirectory` can apply a private ACL when it creates the root.

### Tests
- Linux, g++ 14.2, C++17, real POSIX sources (`storage.cpp`, `durable_storage.cpp`, `managed_directory.cpp`, …): passed.
- Same sources with `-fsanitize=address,undefined` (`ASAN_OPTIONS=detect_leaks=1:halt_on_error=1`, `UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`): passed, no sanitizer errors.
- Existing-style `-Wmissing-field-initializers` warnings only.
- MinGW-w64 GCC 14-posix, `-std=c++17`, linking `windows-playden/storage_windows.cpp` and `ntfs_security.cpp`: compiles.
- Same binary under Wine 10 (`/usr/lib/wine/wine64`): does not run. `EnsureRootDirectory` fails with `Windows private root requires owner-only NTFS ACL`. Wine reports the volume as NTFS and `CreateDirectoryW` with the private SDDL succeeds, but `GetSecurityDescriptorControl` returns `0x8004` (`SE_SELF_RELATIVE | SE_DACL_PRESENT`) and does not set `SE_DACL_PROTECTED` (`0x1000`), which `ntfs_security.cpp` requires. Production ACL code was not changed. Not a real Windows run.
- Full `ctest --preset homebrew-host`, official `windows-2022` / clang-cl, and PS5 builds were not run.

### Blockers (production, left unchanged)
1. A CMake-style MinGW build that also compiles `managed_directory_windows.cpp` still fails: `managed_directory.h:9` `using mode_t = unsigned int` conflicts with MinGW `sys/types.h` (`typedef _mode_t mode_t`). This matches the task 012 clang-cl/MSVC-only note.
2. `-std=c++20` (not the project `cxx_std_17`) still fails in `storage_windows.cpp:48` and `:142` assigning `std::u8string` to `std::string`. C++17 is fine.
3. `Storage::ListFiles()` in `storage_windows.cpp` never sets `StoredFile::modified_ns` (it stays 0). Even after ACLs work on real Windows, merge tests that rely on `Touch` would tie-break by filename (`organization-…0001.v1` would sort “newer” than `…0002.v1`), the opposite of the fixtures. That needs a production `ListFiles` change before those cases can pass on Windows.

### Questions
1. Should Windows validation of this test wait for a real `windows-2022` / clang-cl runner, given Wine does not preserve `SE_DACL_PROTECTED`?
2. Do you want a follow-up that records `modified_ns` in `storage_windows.cpp` `ListFiles()` so merge-by-mtime fixtures can pass once ACLs work? Not done here.
3. Should the MinGW `mode_t` conflict in `managed_directory.h` be fixed so a full CMake MinGW build can link this test, or is clang-cl/MSVC the only intended Windows toolchain?
