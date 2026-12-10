# Steam catalogue worker pagination (task 013)

Public store search only. `SteamCatalogPager` (`src/sls/steam_catalog_pager.*`) is a pure state machine; `SteamCatalogWorker` owns one and adds `LoadMore()`.

- `Search(query)` starts a new generation at start=0 count=30. Anything still in flight for the old query is stale.
- `LoadMore()` requests `start = accumulated.next_start`, count 30, same URL builder/parser (`SteamStoreSearchUrl`, `ParseSteamStoreSearchPage`) and `AppendSteamCatalogPage` as PR #2. No-op while a request is queued/in flight, when `has_more` is false, after 20 pages (600 rows) or after 3 consecutive failures.
- `Result.page` is always the accumulated page. A failed load-more yields `ok=false, load_more=true` with prior results intact; a retry re-requests the same offset.
- Stale responses (query changed, replay, wrong offset) are dropped and never published.
- Nothing calls `LoadMore()` yet; UI wiring is separate (existing behaviour is unchanged).

Retarget after PR #2 merges: `gh pr edit <this PR> --base windows-preview-test`, then `git fetch && git rebase --onto origin/windows-preview-test origin/task/002-catalog-pagination task/013-catalog-worker-pagination` if #2 was squash-merged (plain `git rebase origin/windows-preview-test` otherwise) and push with `--force-with-lease`.

## Task 023: reconciliation with PR #2 (f8df0de)

PR #2 head f8df0de ("Drop blank-looking catalog titles and keep C1 control references literal") was merged into
this branch with a merge commit (no rebase, no force-push). It changes only `steam_catalog_search.cpp` and its test; the
header, pager and worker are unchanged.

### Request contract
- `SteamCatalogWorker::Search(query)` -> new generation, request start=0, count=30. An invalid query is not queued.
- `SteamCatalogWorker::LoadMore()` -> request start=`accumulated.next_start`, count=30, same generation. URL is
  `SteamStoreSearchUrl(query,start,count)`. No request is made while one is queued or in flight, when `has_more` is
  false, after 20 loaded pages, or after 3 consecutive failures.

### Result contract
- `Result{query, ok, page, load_more}`; `page` is always the accumulated `SteamCatalogPage`.
- `load_more` is true when the request had start!=0. `ok` is false on transport/HTTP/parse/append failure; in that case
  `page` still holds the prior results.
- Stale completions (older generation, different query, request no longer in flight, or offset != next_start) are
  not published.

### Stale result rejection
`Begin` increments the generation. `Complete` compares generation, query, in-flight flag and start offset; any
mismatch returns `Stale` and changes nothing.

### Page bounds
- Parser: count 1..100, start <= 10000 (`kSteamCatalogMaxStart`); worker uses count=30.
- Pager: 20 pages per query (600 rows at count 30), 3 consecutive failures.

### Skipped-only pages (accepted for the initial bounded implementation)
- Offsets (`next_start`) count rows encountered in `results_html`, not accepted titles. Skipped rows (duplicates,
  malformed rows, blank or invisible-only titles, now including NBSP and zero-width characters) still advance the offset.
- If a page yields no accepted title, `has_more` becomes false (`AppendSteamCatalogPage` requires `added>0`). Paging
  stops even though the server's `total_count` and later rows could contain more valid titles. Such later results are
  hidden. This is a bounded stop, not a failure: prior results are kept and the failure counter is not increased.
- A later change must tell an advancing page of unsupported rows apart from repeated or malformed server output and
  stay strictly bounded (decision 2026-12-10).
