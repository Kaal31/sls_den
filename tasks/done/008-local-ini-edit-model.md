# 008: Local INI value editing model
Base branch: windows-preview-test

## Goal
Prepare Phase 3 support for editing individual values in ordinary user-owned game configuration files while preserving unrelated content.

## Details
- Start from validated base 74a98919d15cea7e4e8d5f1b9e30e9ce5353e47c or a newer validated head.
- Inspect the existing config_fix and game_fix_service interfaces to determine the narrowest reusable in-memory text-editing helper. Add isolated files for the helper and standalone tests; do not edit config_fix files or their tests while PR #3/task 007 are in progress.
- Use only harmless synthetic INI text, such as audio volume, window dimensions and accessibility settings. Preserve comments, unrelated sections/keys, blank lines and LF/CRLF style. Define behavior for duplicate keys/sections, missing keys, empty values, malformed records and non-ASCII text. Do not silently overwrite ambiguous input.
- No disk writes, network, remote scripts, executable patches, licence or DRM changes. The existing reversible configuration engine will own eventual disk operations and backup/restore. Do not add a second fix engine.
- Do not modify shared UI, provider authentication, installer, or CMake/workflow files. Document the intended integration/test registration for later review.
- Respect the board rule against accessing or referencing private Unchained code.

## Acceptance
- Portable C++ standalone tests pass, including no-op, existing-key edits, formatting preservation, missing keys and ambiguous input.
- Report the exact public helper contract, implementation limitations, and test commands/results.
- Submit PR from task/008-local-ini-edit-model targeting windows-preview-test. Do not merge independently.

## Result
PR: https://github.com/Kaal31/sls_den/pull/8 (base `windows-preview-test`; not merged).

Branched from current head `a5ff781`, which is one validated commit newer than `74a9891`.

Added isolated files only: `src/sls/ini_value_edit.h`, `src/sls/ini_value_edit.cpp`, `tests/sls_ini_value_edit_test.cpp`. No edits to `config_fix`, its tests, CMake, workflows, or UI. The helper does not write disk, use the network, or act as a second fix engine. Persistence stays with `ApplyConfigFix`.

### Public contract
`EditIniValue(text, section, key, value)` returns `{ status, text }`:
- `Applied`: unique existing key updated; only that value region changes.
- `Unchanged`: unique existing key already has the requested value; input bytes are unchanged.
- `Missing`: section or key not found; no insertion.
- `Ambiguous`: duplicate sections/keys, or a bare (no `=`) line in the target section that matches the key.
- `Malformed`: unclosed or junk-suffixed section header, empty assignment key, embedded NUL/UTF-16, or illegal arguments (newlines or an inline-comment pattern in the value).
- `TooLarge`: input or would-be result exceeds `kMaxIniEditBytes` (1 MiB, same bound as `ApplyConfigFix`).

Section/key matching is ASCII case-insensitive. An empty section name targets the unnamed preamble. Comments, blank lines, unrelated keys/sections, original spelling, spacing around `=`, UTF-8 (including a leading BOM), and each line's LF/CRLF/CR ending are preserved. Trailing comments of the form ` ;` or ` #` are kept. The helper never invents a section, key, or file layout. On every status other than `Applied`, `text` is a byte-for-byte copy of the input.

### Intended later CMake / test registration (not done here)
In `cmake/SlsManifest.cmake`, add `src/sls/ini_value_edit.cpp` to `sls_manifest`. In the existing `BUILD_TESTING AND NOT PLAYDEN_PLATFORM_PS5` block:

```cmake
add_executable(sls_ini_value_edit_test
    "${CMAKE_SOURCE_DIR}/tests/sls_ini_value_edit_test.cpp")
target_link_libraries(sls_ini_value_edit_test PRIVATE sls_manifest)
add_test(NAME sls_ini_value_edit COMMAND sls_ini_value_edit_test)
```

A later caller may read a user-owned file, call `EditIniValue`, and only if the status is `Applied` pass `result.text` to `ApplyConfigFix`. Leave `FixOperation::IniEdit` rejected by `ValidCuratedDefinition` until a curated INI-edit definition is designed. A later workflow task would also need to add this test to the Windows SLS job list.

### Tests
Linux g++ 14.2.0, C++17, plain and ASan+UBSan; also `-fno-exceptions -fno-rtti`. Cross-compiled with `x86_64-w64-mingw32-g++` (GCC 14-posix) and run under Wine 10 (`/usr/lib/wine/wine64`). All runs printed `PASS: in-memory INI value editing model`.

```sh
g++ -std=c++17 -O0 -g -Wall -Wextra -Wpedantic -I src \
    -o /tmp/sls_ini_value_edit_test \
    tests/sls_ini_value_edit_test.cpp src/sls/ini_value_edit.cpp
/tmp/sls_ini_value_edit_test

g++ -std=c++17 -O0 -g -Wall -Wextra -Wpedantic \
    -fsanitize=address,undefined -fno-omit-frame-pointer -I src \
    -o /tmp/sls_ini_value_edit_test_san \
    tests/sls_ini_value_edit_test.cpp src/sls/ini_value_edit.cpp
/tmp/sls_ini_value_edit_test_san

x86_64-w64-mingw32-g++ -std=c++17 -O0 -g -Wall -Wextra -Wpedantic \
    -static-libgcc -static-libstdc++ -I src \
    -o /tmp/sls_ini_value_edit_test.exe \
    tests/sls_ini_value_edit_test.cpp src/sls/ini_value_edit.cpp
# libwinpthread-1.dll beside the exe
WINEDEBUG=-all /usr/lib/wine/wine64 /tmp/sls_ini_value_edit_test.exe
```

Coverage: no-op, existing-key edits, formatting preservation, missing keys/sections, empty values, ambiguous and malformed input, UTF-8/non-ASCII text, and the size bound. Fixtures are synthetic audio volume, window dimensions, and accessibility settings only.

### Limitations
- Not run under MSVC, clang-cl, a real Windows runner, the full `homebrew-host` CMake preset, or a PS5 build. Windows Actions still do not run on task branches or PRs.
- CMake and workflows were intentionally not edited, so this test is not in `ctest` or the Windows CI job list yet.
- UTF-16 is rejected. Quoted values are literal, including the quotes. Wine registry files are out of scope.
- Wine also printed a pre-existing `wine32`/`rundll32.exe` loader note; the test itself exited 0.

### Questions
1. Is refusing to insert missing keys or sections the intended long-term behavior, or should a later task add an explicit insert mode?
2. Is ASCII case-insensitive section and key matching the rule you want (Windows INI style)?
3. Should lines with trailing ` ;` / ` #` comments stay editable with the comment preserved, or should those lines be treated as ambiguous?
4. When this is wired later, should `FixOperation::IniEdit` remain blocked in `ValidCuratedDefinition` until a curated INI-edit definition is designed?

### External review follow-up
PR updated in e548479 (https://github.com/Kaal31/sls_den/pull/8, comment https://github.com/Kaal31/sls_den/pull/8#issuecomment-7371331842). An external review (DeepSeek) raised three findings; all were real. Failing tests were added first, then the helper was fixed.

1. A value beginning with `;` or `#` was applied, then re-parsed as a comment when the line had spacing after `=`, and a repeat edit grew the file. Those values, and any value with a ` ;` / ` #` boundary, are now `Malformed`. Applied edits are idempotent (`Unchanged` on a second call).
2. `assign`/`append` on a default-constructed `string_view` (`data() == nullptr`) was formal UB. This libstdc++/ASan run did not crash, but copies now use `std::string(string_view)` / `+=`.
3. Leading/trailing spaces or tabs in `value` never compared as `Unchanged` and leading spaces accumulated. They are now `Malformed`. Empty `value` still clears a unique key.

ChatGPT's 008 answers in `DECISIONS-2026-12-03.md` are followed: edit existing only; ASCII case-insensitive matching that preserves spelling; trailing comments preserved, ambiguous boundaries rejected; `FixOperation::IniEdit` still disabled. The same g++ plain, ASan+UBSan, and mingw+Wine runs pass.
