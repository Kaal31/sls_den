# 002: Public Steam catalogue pagination and robustness
Base branch: windows-preview-test

## Goal
Complete the standalone public catalogue search parser's pagination and resilience for ordinary public game discovery.

## Details
- Start from validated base 3291d0b2025445a7d958184511a5587151dac04c or a newer validated head.
- Inspect src/sls/steam_catalog_search.h, src/sls/steam_catalog_search.cpp and their existing catalogue parser tests.
- Verify bounded page size, offset handling, total count, duplicate entries across pages, empty and malformed responses, and escaped title text.
- Keep public discovery separate from registration, licence, installation and launch decisions.
- Use offline synthetic HTML/JSON fixtures. Do not request third-party manifests, credentials or content. Do not edit steam_catalog_worker.cpp, simulation.cpp, installer code, or workflows.
- Respect the board's prohibition on accessing or referencing the private Unchained repository.

## Acceptance
- Existing parser tests and added pagination/error fixtures pass.
- Malformed or empty responses do not produce invented games or indefinite pagination.
- Public search remains read-only.
- Submit a PR from task/002-catalog-pagination targeting windows-preview-test. Record test results and any remaining worker/UI integration separately. Do not merge or promote independently.

## Result
- PR: https://github.com/Kaal31/sls_den/pull/2 (branch `task/002-catalog-pagination`, base `windows-preview-test` @ `3291d0b`, head unchanged). Not merged.
- Files changed: `src/sls/steam_catalog_search.h`, `src/sls/steam_catalog_search.cpp`, `tests/sls_steam_catalog_search_test.cpp` only. No edits to `steam_catalog_worker.cpp`, `simulation.cpp`, installer code, workflows or CMake.

### Summary of changes
- `SteamCatalogPage` now has `start`, `next_start`, `has_more`.
- `ParseSteamStoreSearchPage(body,start,count,page)`: bounds match `SteamStoreSearchUrl` (count 1..100, start <= 10000); rows beyond `count` ignored; `next_start` advances by rows returned (including skipped rows); `has_more` is false for empty, malformed-only or exhausted pages, bogus/absent totals, or when the next offset would exceed 10000. Failure leaves the output untouched. `ParseSteamStoreSearchResponse` is page 0 / count 100 of the same code.
- `AppendSteamCatalogPage(acc,next)`: accepts only the page that starts at `acc->next_start`, dedupes across pages, and ends pagination if a page adds no new title (no endless loops).
- Title text: single-pass entity decoding (fixes `&amp;lt;` being decoded twice), numeric entities, unknown/control/surrogate entities left literal, trimming, raw control characters rejected.
- Public search stays read-only: id+name records only, no network code, no ownership/licence/install state.

### Tests (Linux, offline synthetic fixtures only)
Full `ctest --preset homebrew-host` was NOT run (needs submodules, fetched PS5/UI deps, macOS-oriented setup). What ran, from the repo root:
```
g++ -std=c++17 -Wall -Wextra -Isrc tests/sls_steam_catalog_search_test.cpp src/sls/steam_catalog_search.cpp src/steam/backend/json.cpp -o t && ./t   -> exit 0 (all existing + new asserts pass)
same sources with -fsanitize=address,undefined                                                                                          -> exit 0, no reports
g++ -std=c++17 -Wall -Wextra -fno-exceptions -fno-rtti -Isrc -c src/sls/steam_catalog_search.cpp                                         -> compiles clean (PS5 flags)
g++ -std=c++20 -fsyntax-only -Isrc tests/sls_install_job_queue_test.cpp                                                                 -> ok (other header consumer)
```
New fixtures cover: offsets and next_start, total/has_more, count/start bounds, rows past count, empty and malformed responses (bad ids, missing title, truncated JSON, wrong types, oversize body), bogus totals, 10000 offset ceiling, escaped titles, in-page and cross-page duplicates, out-of-order/replayed pages, a repeating server, and an endless-new-results server (stops at the offset ceiling).

### Limitations
- Not built via CMake/ctest and no PS5 package build; not tested on a console.
- Entity table is a fixed list of common names plus numeric entities; other named entities stay literal.
- A page whose rows are all duplicates ends pagination even if the server's total claims more.

### Remaining worker/UI integration (separate follow-up, deliberately not done)
- `steam_catalog_worker.cpp` still fetches only the first page via `SteamStoreSearchUrl(query)`; it needs to carry `start`, call `ParseSteamStoreSearchPage`, and merge with `AppendSteamCatalogPage`.
- Simulation/UI has no "load more" control or page state yet.

### Senior review follow-up (2026-12-10)
- Review commit `f8df0de` pushed to `task/002-catalog-pagination` (not merged, no force-push). Public API unchanged; PR #7 pager/search tests pass on top of it (local merge only).
- Fixed: numeric references for invisible characters (`&#160;`, `&#x200B;`, `&#xFEFF;`, ...) produced blank-looking titles while `&nbsp;` was dropped; leading/trailing Unicode whitespace/format characters are now trimmed and titles with no visible character are rejected. Numeric C1 control references (U+0080..U+009F) now stay literal, as the header contract says.
- Flagged, not changed: the page loop now stops after `count` `data-ds-appid` markers (including skipped bundle/malformed/duplicate rows) instead of 100 accepted titles as before this PR; a page of only skipped rows ends paging (documented design). Needs a decision.
- Tests: g++ plain, ASan/UBSan/LSan, TSan, truncation/mutation fuzz loop, mingw-w64 static under Wine all pass. Comment: https://github.com/Kaal31/sls_den/pull/2#issuecomment-7586280089
