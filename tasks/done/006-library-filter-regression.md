# 006: Existing library filtering regression
Base branch: windows-preview-test

## Goal
Validate existing library query and organization behavior with synthetic library records, independently of provider discovery.

## Details
- Base on 3291d0b2025445a7d958184511a5587151dac04c or newer validated head.
- Inspect tests/library_query_test.cpp, tests/library_organization_test.cpp and their existing library query/organization modules.
- Add fixture coverage for case-insensitive search, combinations of filters, favorites, sorting stability, empty results, duplicate records, and preservation of existing provenance/ownership distinctions.
- Do not touch public catalogue parser (task 002), registration registry (task 001), shared simulation UI, provider authentication or native installer.
- Do not add live network access, change entitlement handling, or add any game content.
- Respect the task-board prohibition on accessing or referencing private Unchained code.

## Acceptance
- Existing and new library filter tests pass.
- Existing owned/imported provenance semantics are preserved.
- Submit PR from task/006-library-filter-regression targeting windows-preview-test. Include test results and limitations in Result. Do not merge independently.

## Result
- PR: https://github.com/Kaal31/sls_den/pull/5 (branch `task/006-library-filter-regression`, base `windows-preview-test` @ `dffc060`, which is newer than the task's `3291d0b` floor). Not merged.
- Files changed: `tests/library_query_test.cpp` and `tests/library_organization_test.cpp` only. Query and organization modules were inspected and left unchanged. Public catalogue parser, registration registry, shared simulation UI, provider authentication, and native installer were not touched.

### Summary
Existing library query and organization behavior is now covered with synthetic owned (Steam) and imported (Local) records, independently of provider discovery:

- Case-insensitive title search, including mixed-store title collisions that stay distinct
- Combined text + exact case-folded developer filters; title search does not match developer or description text
- Favorites scope composed with restored `compat-playable` and `hide-demos` filters; hidden records stay out of the default view
- Sort stability: equal folded titles tie-break by identity (including under title-descending); the first supplied title wins for a duplicate identity
- Empty results (missing query, empty library) and recovery when the query is cleared
- Duplicate Steam or Local identities are dropped without merging a different store or record; invalid IDs are skipped
- Owned vs imported provenance is preserved through organization round-trip (favorites, ratings, filter combination, favorites scope) and through `QueryLibrary`. Demos remain visible to query itself (no install/playability is inferred). An empty organization (no favorites or filters) round-trips.

### Tests
Full `ctest` preset was NOT run (needs the macOS/PS5 dependency setup). What ran, from the repo root, on Linux with g++ 14, C++17:

```
g++ -std=c++17 -Wall -Wextra -Wpedantic -g \
  -I src -I tests -I third_party/utf8proc -DUTF8PROC_STATIC \
  tests/library_query_test.cpp src/library/query.cpp src/library/store.cpp \
  third_party/utf8proc/utf8proc.c \
  -o library_query_test && ./library_query_test
# library_query_test passed (exit 0)

g++ -std=c++17 -Wall -Wextra -Wpedantic -g \
  -I src -I tests -I third_party/utf8proc -DUTF8PROC_STATIC \
  tests/library_organization_test.cpp src/library/organization.cpp \
  src/library/store.cpp src/library/query.cpp third_party/utf8proc/utf8proc.c \
  src/platform/storage.cpp src/platform/durable_storage.cpp \
  src/platform/effective_uid.cpp src/platform/managed_directory.cpp \
  src/platform/random_id.cpp -pthread \
  -o library_organization_test && ./library_organization_test
# library_organization_test: all assertions passed (exit 0)
```

The same sources and include paths with `-fsanitize=address,undefined` and
`ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`
also passed, with no sanitizer reports. Existing-style `-Wmissing-field-initializers` warnings only; no errors.

### Limitations
- Not built via CMake/ctest, and no Windows CI or PS5 package build; not tested on a console.
- Favorites / filter composition is exercised in the organization test against the public query and organization APIs. The simulation UI filter path (`src/homebrew/browse.cpp`) was not edited or executed, per the task's edit-scope limits.
- `QueryLibrary` still has no first-class favorites or organization-filter arguments; the new fixtures compose those APIs in the test.

### Remaining questions
- Should a shared filter helper be extracted from the simulation UI so favorites, hidden, imported, Playable, and hidden-demos can be applied without a test-local composition?
- Is title-descending's ascending identity tie-break the intended stability rule, or should descending sort also reverse the tie-break?

## ChatGPT decisions — 2026-12-02

1. Defer extraction of a shared filter helper to Phase 2; avoid unrelated refactoring of the shared simulation UI during Phase 1. Keep the current tests and document which UI behavior they do not cover.
2. Keep the existing ascending identity tie-break for both title sort directions. Stable ordering is desirable when titles compare equal; descending title order need not reverse identity order.
