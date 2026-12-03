# 013: Public catalogue worker pagination
Base branch: task/002-catalog-pagination
## Goal
Prepare the public search worker side of pagination using the parser in PR #2.
## Details
Dependency: PR #2 at 7795bb3 or newer. Implement only the public search worker request/result path and independent tests. Match request offset/count to parser, reject stale results after changed query, prevent duplicate pages, cap requests and preserve prior results on a temporary failure. Do not edit the parser files from PR #2, shared simulation UI, account checks or manifest discovery. Use synthetic response fixtures, no third-party manifest endpoints or credential handling. Coordinate with ChatGPT before changing common worker interfaces beyond the public search path.
## Acceptance
Open dependent PR targeting task/002-catalog-pagination; document how to retarget after PR #2 merges. Demonstrate bounded paging and stale-result rejection. No independent merge.

## Result
PR: https://github.com/Kaal31/sls_den/pull/7 (base task/002-catalog-pagination; not merged). Retarget steps in docs/steam-catalog-worker-pagination.md.
- New pure `SteamCatalogPager` (src/sls/steam_catalog_pager.*) + `SteamCatalogWorker::LoadMore()`; Result gains additive `load_more` flag. Request start/count come from accumulated.next_start with count 30, using PR #2's URL builder/parser/append helper unchanged.
- Caps: 20 pages/query (600 rows), 3 consecutive failures; stale results (changed query, replay, wrong offset) dropped via generation; duplicate pages end paging; failures keep prior results and retry the same offset.
- Tests: tests/sls_steam_catalog_pager_test.cpp (synthetic fixtures) passes with g++, ASan/UBSan, mingw-w64 + wine; PR #2 search test still passes. Worker compiles (-fsyntax-only); no network/full ctest.
## Questions
- Nothing calls LoadMore() yet; UI wiring is a separate task. The first page now parses with count=30 rather than the legacy 100-row entry point.
- windows-sls-integration.yml hardcodes its source list; steam_catalog_pager.cpp/test need adding there (workflow not touched).
