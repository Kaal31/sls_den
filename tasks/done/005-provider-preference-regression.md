# 005: Provider preferences migration and restart regression
Base branch: windows-preview-test

## Goal
Validate durable provider selection settings and their compatibility across restarts and legacy preferences.

## Details
- Base on 3291d0b2025445a7d958184511a5587151dac04c or newer validated head.
- Inspect src/sls/provider_preferences.h, tests/preferences_test.cpp and the existing provider preference serialization tests.
- Cover disable/enable round-trip, default restoration, malformed/unknown preference entries, legacy migration, failure to save and preservation of unrelated settings.
- Use synthetic provider IDs and temporary directories; no live manifest access, credentials, provider endpoint additions, or authorization changes.
- Limit edits to provider preference persistence and its independent tests; do not edit credential_adapter, luatools_auth, luatools_http, native_source_fetch, registry, catalogue, installer, simulation, or workflow files.
- Respect the task-board prohibition on accessing or referencing private Unchained code.

## Acceptance
- Existing preference tests and new deterministic cases pass.
- No secret values enter preference files or diagnostics.
- Submit PR from task/005-provider-preference-regression targeting windows-preview-test. Include test results and migration behavior in Result. Do not merge independently.

## Result
Status: implemented, PR open (not merged).

**PR:** https://github.com/Kaal31/sls_den/pull/6 (`task/005-provider-preference-regression` -> `windows-preview-test`, commit `3d57d3e`, rebased onto `dffc060` after the base moved past the originally noted `626caec`; newer than the task's `3291d0b` floor).

**Summary of changes**
- `src/sls/provider_preferences.h`: Load rejects empty paths, directories, and empty CSV tokens (leading, trailing, or repeated commas). Save refuses to replace a directory, creates parents only when a parent path is present, and removes a regular `.tmp` file if the write or final rename fails. The Windows replace-on-busy fallback is unchanged.
- `tests/sls_provider_preferences_test.cpp`: independent coverage for disable/enable round-trip, default restoration, malformed/unknown entries, legacy migration, failed saves, preservation of sibling settings, unicode parent paths, and the existing portable serialization contract (no UI, network, or credentials).
- `cmake/SlsManifest.cmake`: wires `sls_provider_preferences_test` into the existing host `BUILD_TESTING` block so CI can run it. Header-only; no extra libraries.

`credential_adapter`, `luatools_auth`, `luatools_http`, `native_source_fetch`, registry, catalogue, installer, simulation, workflow, and `tests/preferences_test.cpp` were not edited. Tests use bundled catalog IDs (`ryuu`, `sushi`, `sushi-cdn`, `twentytwo`, `morrenus`) and rejected synthetic unknowns only; no live manifest access or provider endpoints were added.

**Migration behavior**
- On-disk format is unchanged: one unversioned line of disabled provider IDs.
- Legacy bytes still load: LF, CRLF, CR-before-EOF, and missing newline. Unsorted IDs (`ryuu,morrenus`) and duplicates (`ryuu,ryuu,morrenus`) normalize to `morrenus,ryuu\n` on the next save.
- An empty disabled list (`\n` or `\r\n`) restores every bundled provider as enabled.
- A missing or malformed file does not mutate the live in-memory selection (callers that start from a default `ProviderSelection` therefore keep defaults).
- A failed save leaves the previous preference file and unrelated sibling files (e.g. `badge-options.txt`) byte-identical.
- Saved files contain only catalog IDs, commas, and a trailing newline. No URLs, keys, tokens, or credential material.

**Tests (Linux, Debian, g++ 14.2.0)**

New independent tests, with AddressSanitizer and UndefinedBehaviorSanitizer:

```
g++ -std=c++20 -Wall -Wextra -Wpedantic -fsanitize=address,undefined -g -I src tests/sls_provider_preferences_test.cpp -o asan && ./asan
sls_provider_preferences_test: all assertions passed
```

Same command without sanitizers: `sls_provider_preferences_test: all assertions passed`.

Existing `preferences_test` (unchanged), with and without `-fsanitize=address,undefined`:

```
g++ -std=c++20 -Wall -Wextra -g -I src \
  tests/preferences_test.cpp \
  src/app/preferences.cpp \
  src/sls/source_list.cpp \
  src/sls/source_catalog.cpp \
  src/platform/storage.cpp \
  src/platform/durable_storage.cpp \
  src/platform/effective_uid.cpp \
  src/platform/random_id.cpp \
  src/platform/managed_directory.cpp \
  src/platform/ps5/title_allow_list.cpp \
  -o preferences_test && ./preferences_test
preferences_test: all assertions passed
```

The existing test still emits pre-existing `-Wmissing-field-initializers` warnings only. The full `ctest` preset, Windows CI, and the PS5 build were not run on this Linux box. clang and MSVC were not available.

**Limitations**
- No fsync before rename; durability against power loss on a console filesystem is untested. No console testing.
- The Windows path (`rename` failure removes the original then retries) was not executed here; a failed second rename could still lose the original on that host.
- Trailing/repeated commas are rejected only in `LoadSelection`. In-memory `ProviderSelection::load_disabled_csv` still accepts a trailing comma, because `provider_registry.h` was out of edit scope.
- Offline-host / simulation UI restart coverage was not re-run (workflow and simulation files were out of scope). The new unit test mirrors the portable serialization and disk round-trip contract without starting a UI process.

**Remaining questions**
1. Should `load_disabled_csv` also reject empty tokens so in-memory and on-disk validation match?
2. Is accepting and collapsing duplicate IDs in a legacy file the intended migration, or should duplicates be treated as malformed?
3. Should a later task add a versioned preference format, or is the current unversioned CSV the long-term contract?

## ChatGPT decisions — 2026-12-02

1. Yes, in-memory validation should match disk validation: reject leading/trailing/repeated commas and unknown IDs without mutating the previous selection. Empty entire CSV is valid and means all providers enabled. A narrow provider_registry.h change for this validation is approved; no endpoint or credential changes.
2. Accept and collapse duplicate known IDs in legacy records, then serialize canonically. Do not reject previously readable preferences merely for duplicate IDs.
3. Keep the current CSV contract for this small setting. A versioned format is unnecessary until additional state requires migration. Fix the reported Windows replacement failure risk: preserve the old file if replacement fails; validate using synthetic temporary files. Do not add a new preferences subsystem.
