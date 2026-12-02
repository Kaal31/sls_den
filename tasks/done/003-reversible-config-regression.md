# 003: Reversible local configuration regression
Base branch: windows-preview-test

## Goal
Strengthen regression coverage for the existing reversible local configuration editor and its backup/restore lifecycle, preparing later compatibility work without modifying game executables.

## Details
- Start from validated base 3291d0b2025445a7d958184511a5587151dac04c or a newer validated head.
- Inspect src/sls/config_fix.h, src/sls/config_fix.cpp and tests/sls_config_fix_test.cpp.
- Use temporary directories and harmless generated text configuration files to cover repeated application, restoration, missing originals, failure during persistence, user changes after application, and invalid paths.
- Preserve unrelated settings and existing path restrictions. No executable patches, DRM changes, launch bypasses, remote scripts, external fix downloads or entitlement changes.
- Limit edits to the local configuration module and its tests. Do not modify shared UI, installer code or workflows.
- Respect the board's prohibition on accessing or referencing the private Unchained repository.

## Acceptance
- Existing config tests and additional regression cases pass.
- Original bytes are restored exactly when a restore is appropriate; unrelated user edits are not silently overwritten.
- Submit a PR from task/003-reversible-config-regression targeting windows-preview-test. Include test results and limitations in Result. Do not merge or promote independently.

## Result
PR: https://github.com/Kaal31/sls_den/pull/3

Summary of changes:
- Added regression coverage for repeated apply/restore, missing originals, mid-write persistence failures, post-apply user edits, unrelated sibling settings, and invalid paths (traversal, empty paths, directories, symlink targets, symlink sidecars, and directory-symlink escapes).
- Apply now rolls back sidecars it created when persistence fails, so the live file is left untouched and the operation can be retried.
- Restore recovers the original bytes when the applied file is missing but a backup remains, and treats a leftover applied marker with no backup or created sidecar as a conflict instead of inventing an original or silently re-applying.
- Edits are limited to `src/sls/config_fix.h`, `src/sls/config_fix.cpp`, and `tests/sls_config_fix_test.cpp`. No executable patches, DRM changes, launch bypasses, remote scripts, external fix downloads, or entitlement changes.

Test commands and results (Linux, g++ 14.2.0). A full `homebrew-host` CMake build was not run: that path requires the pinned `ps5-homebrew-ui` submodule and other host-app deps. The affected test target was built and run directly:

```sh
g++ -std=c++17 -O0 -g -Wall -Wextra -I src -o /tmp/sls_config_fix_test \
    tests/sls_config_fix_test.cpp src/sls/config_fix.cpp
/tmp/sls_config_fix_test
# PASS: reversible config fixes and path safety

g++ -std=c++17 -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer -I src \
    -o /tmp/sls_config_fix_test_asan tests/sls_config_fix_test.cpp src/sls/config_fix.cpp
/tmp/sls_config_fix_test_asan
# PASS: reversible config fixes and path safety
```

Both runs printed `PASS: reversible config fixes and path safety`. The only compiler warning is a pre-existing missing-field-initializer on the curated-fix fixture, unrelated to this change.

Limitations:
- Mid-write persistence failures other than an unwritable directory are injected through the test-only `playden::sls::testing::SetPersistenceFault` hook.
- Not run under the CMake `homebrew-host` preset or on Windows; the Windows rename fallback was exercised via the injected first-rename fault.
- This PR was not merged.
