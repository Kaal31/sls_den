# Steam catalogue worker pagination (task 013)

Public store search only. `SteamCatalogPager` (`src/sls/steam_catalog_pager.*`) is a pure state machine; `SteamCatalogWorker` owns one and adds `LoadMore()`.

- `Search(query)` starts a new generation at start=0 count=30. Anything still in flight for the old query is stale.
- `LoadMore()` requests `start = accumulated.next_start`, count 30, same URL builder/parser (`SteamStoreSearchUrl`, `ParseSteamStoreSearchPage`) and `AppendSteamCatalogPage` as PR #2. No-op while a request is queued/in flight, when `has_more` is false, after 20 pages (600 rows) or after 3 consecutive failures.
- `Result.page` is always the accumulated page. A failed load-more yields `ok=false, load_more=true` with prior results intact; a retry re-requests the same offset.
- Stale responses (query changed, replay, wrong offset) are dropped and never published.
- Nothing calls `LoadMore()` yet; UI wiring is separate (existing behaviour is unchanged).

Retarget after PR #2 merges: `gh pr edit <this PR> --base windows-preview-test`, then `git fetch && git rebase --onto origin/windows-preview-test origin/task/002-catalog-pagination task/013-catalog-worker-pagination` if #2 was squash-merged (plain `git rebase origin/windows-preview-test` otherwise) and push with `--force-with-lease`.
