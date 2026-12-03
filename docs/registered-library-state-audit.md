# Registered, installed and downloading library state

Docs-only map of how **registered**, **installed** and **downloading**
projections, **removal during active operations**, **version changes** and
**restart** sit on the native library and job interfaces. It lists what is
already covered, the remaining gaps, and a prioritized set of synthetic tests.
It does not change production code, entitlements, shared UI, workflows, or
installer authorization.

Audited against `origin/windows-preview-test` at `9875411` (2026-12-03 09:31
Asia/Jerusalem). Related open, unmerged work was read on its own branches and
is not included in this PR:

| PR | Branch | Head | Role here |
| --- | --- | --- | --- |
| [#1](https://github.com/Kaal31/sls_den/pull/1) | `task/001-registration-metadata-freshness` | `68cf2c8` | Added-game registry freshness, revision-4 recovery |
| [#5](https://github.com/Kaal31/sls_den/pull/5) | `task/006-library-filter-regression` | `66656ed` | `QueryLibrary` / organization fixtures; explicitly not install state |
| [#14](https://github.com/Kaal31/sls_den/pull/14) | `task/016-native-recovery-fixture-audit` | `285a997` | Install-journal restart and progress fixtures |

Those heads were branched earlier than `9875411`. This document describes the
current base, then notes what those PRs add once they land. Decisions used:
`DECISIONS-2026-12-03.md` and the 016 answers appended to
`tasks/done/016-native-recovery-fixture-audit.md`.

## Scope and out of scope

In scope:

- Native library membership: `GameSummary` / `LibrarySnapshot` /
  `LibraryService` / `LibrarySource` / `QueryLibrary` / organization scopes.
- Public Steam catalog registrations: `sls::AddedGameRegistry`.
- Native job and managed-install state: `installs::InstallService` and
  `InstallSnapshot`.
- In-place imports versus managed installs: `installs::InstalledLocation`,
  `ProjectInstalledLocations`, `LocalLibrarySource::Locations` and
  `LocalLibrarySource::Reconcile`.
- Synthetic, isolated tests against those APIs (temporary directories, fake
  runners, generated records). No live downloads, keys, or manifests.

Out of scope — recorded only, not designed or changed here:

- Shared simulation UI (`src/homebrew/browse.cpp`, `simulation.cpp`, view
  layout). Existing UI tests are cited only as coverage of a projection, not
  as something to extend in this plan.
- Entitlement, license, or account-authentication policy. Steam
  `GameSummary` rows are treated as already-resolved ownership records.
- Production installer, depot runner, or `tests/sls_native_install_runner_test.cpp`
  (ChatGPT-owned).
- `sls::HandoffJobQueue`, which is a handoff model, not the production
  scheduler (task 004 decisions).
- Runtime / PS5 title registration (`RuntimeInstallService`,
  `awaiting_registration`). That is a different “registration”.
- CI workflow edits (task 012 / 2026-12-03 CI decisions). Portable
  `library_organization_test` fixtures are task 020.

## 1. Native interfaces

Identity across every layer is `playden::GameId`: Steam app IDs as canonical
decimals, Local values as lower-case UUIDs. File keys use `ToKey` (`"440"`,
`"local-<uuid>"`). Installs, jobs, organization favorites and library rows
all key on that identity. A title, depot pin, or install size can change
without changing the id.

### 1.1 Library membership (registered games)

`QueryLibrary` is explicit: “Only supplied ownership records are queried. No
install/playability state is inferred.” A `GameSummary` is a registered
library row (owned Steam or imported Local). It is not an install and not a
job.

| Interface | What it holds |
| --- | --- |
| `GameSummary` / `LibrarySnapshot` | Per-account (Steam) or per-device (Local) catalog rows: id, title, artwork, playtime, last played, added-at, demo flag. Cache schema 1–6. |
| `LibraryService` / `stores::LibrarySource` | Async load, refresh, cache and clear. One store’s refresh, failure or sign-out must leave other stores’ games alone. |
| `LibraryController` | Presentation bridge: merges each store’s `LibraryEvent` into the model. Not a second store of install state. |
| `OrganizationSnapshot` | Device-scoped favorites, hidden, collections, query, sort, filters, and the selected **rail** (`all`, `favorites`, `hidden`, `installed`, `imported`, or a collection id). The `installed` rail is a saved scope string only; membership is decided later from live install facts. |

Steam sign-out or `LibraryService::Clear` drops Steam `GameSummary` rows and
the Steam cache. Imported Local rows belong to the console (`LocalLibrarySource::Clear`
does not delete files). Neither path is an `InstallService::Uninstall`.

### 1.2 Added-game registry (catalog registrations)

`sls::AddedGameRegistry` is a separate store of public Steam catalog
registrations (`added-games-v3.txt`, with v2 and legacy `added-games.txt`
migration). The header states: no record is evidence of Steam ownership, an
install, or a license.

On the current base, a record is `app_id`, `title`, `source_id` and depot
metadata (`manifest_gid`, declared bytes). `Upsert` registers a title;
`ApplyDiscovery` overwrites source and depot pins for an already registered
app; `Erase` unregisters. `Commit` publishes a snapshot all-or-nothing.
Restart is `Load` of the versioned file.

PR #1 (unmerged) adds freshness (`refreshed_at`, failed attempts,
`EvaluateFreshness` / `RefreshAndCommit`) and harder recovery. That still
does not create or cancel an install job.

These records are not `GameSummary` rows. The current UI lists them beside
the library as “Registered only · Not installed” and says unregister does
not delete installed files. There is no native composer today that folds
them into `QueryLibrary` or `InstallSnapshot`.

### 1.3 Job and managed-install state

`installs::InstallService` is the production job interface. One install runs
at a time. The primary volume holds `.playden-games` (every managed game and
job, with its volume), `.playden-default-volume`, and
`.playden-downloads-dismissed`. A finished install also has
`.playden-install.json` under its folder; an in-progress download may have
`.playden-download`.

`InstallSnapshot` is the projection the rest of the app should read:

| Field | Meaning |
| --- | --- |
| `jobs` | Queued, running, paused or failed downloads/copies. A running job is the “downloading” fact. |
| `installed` | Complete managed installs, including ones whose volume or folder is temporarily missing (`available == false`). |
| `uninstalling` | Managed games whose files are still being deleted. Not in `installed`. |
| `completed` | Finished installs still listed in Downloads (7 days, at most 20, minus dismissals). Also present in `installed`. |
| `volumes` / `default_volume_id` | Destinations for new installs. |

`Install(id)` is a no-op if the game is already in `installed` or
`uninstalling`, or already has a job. There is no native update or
reinstall path on this service: a size or catalogue “version” change does
not queue a new job for an installed game.

`Uninstall(id)` only applies to a row in `installed`. A downloading game is
not installed, so the removal path for it is `Cancel`, which deletes the
partial Playden-managed folder. An uninstall of a *different* game does not
wait for the running download: the download steps back into the queue and
continues afterwards (`QueueRemoval`).

Restart is `Scan` of `.playden-games`: complete records are listed;
queued/running jobs come back queued and auto-start; paused or failed jobs
come back paused with “Interrupted. Resume to continue.”; `removing` lines
resume deletion when the volume is present. Task 016 decisions that apply
here:

- Keep progress unknown until the existing runner reports it. Do not invent
  completed bytes from the depot journal in the UI.
- Do not adopt orphaned `.playden-download` directories as jobs. Reconcile
  through the registered-install contract (a registry line).
- A journal is bookkeeping, not proof of file integrity.
- Use native atomic replacement for `.playden-games` on Windows so canceled
  synthetic jobs cannot reappear. That fix is not in this document and is
  not implemented here.

### 1.4 In-place imports versus managed installs

`installs::ProjectInstalledLocations(managed, external)` is the existing
native composition helper for *where files are*:

- Managed `InstalledGame` rows from `InstallService` are listed first.
- External locations from `LocalLibrarySource::Locations()` are added only
  for games the service does not already manage.
- A managed install of the same `GameId` wins.

External (in-place) imports count as “installed” for play and for the
Library’s Installed rail in the current UI, but they are **not** in
`InstallSnapshot.installed`, are **never** on the Installed games / managed
uninstall list, and must not be deleted by `InstallService::Uninstall`.
Copy/move into Playden goes through the same job queue; after a restart,
`LocalLibrarySource::Reconcile(snapshot, cancel_job)` settles copy/move
entries against that snapshot.

## 2. The three projections

These are logical views over the native stores, not extra persisted files.
`GameId` is the join key.

```
registered  = GameSummary in the merged library
              ∪ AddedGameRegistry entries (catalog-only, not ownership)
installed   = InstallSnapshot.installed            (managed)
              ∪ external InstalledLocation         (in-place import)
downloading = InstallSnapshot.jobs whose state is
              kQueued, kRunning, kPaused or kFailed
              (terminal completed rows are InstallSnapshot.completed,
               and also sit in installed)
```

Current composition in the UI (`filtered_games`, Home shelves) is in
`browse.cpp` and is not changed here:

- The Library “all” rail shows `GameSummary` rows (plus added-game actions).
- The “installed” rail and the “installed” filter keep a row only when
  `installations` or `external_games` say it is installed. Live managed
  installs count even when `install_bytes` is 0.
- The Home “Downloading” shelf lists jobs that are not cancelled or
  complete, but only if the game is still in `state.games` (`append_known`).
- The Home “Recently installed” shelf lists managed installs with
  `installed_bytes > 0`, then in-place imports.

That last “still in `state.games`” rule is a UI join, not an
`InstallService` rule. A refresh or sign-out can drop a `GameSummary` while
the job or install record remains. Native tests should assert both sides,
not hide the leftover install.

A catalog registration alone must not appear in `installed` or
`downloading`. A public catalog search result must not appear in any of the
three projections as owned, installed, or queued.

### 2.1 Invariants worth testing

For a single `GameId`, `InstallSnapshot` itself is already exclusive in the
implementation:

1. A game is in at most one of `jobs`, `installed`, `uninstalling`.
2. `completed` is a subset of `installed` (recent, not dismissed).
3. `Install` of an installed or uninstalling game is ignored.
4. `Uninstall` of a game that only has a job is ignored (use `Cancel`).
5. `Adopt` refuses a game that has a job or is uninstalling, or that has no
   `.playden-install.json`.

Library membership is *not* exclusive with those:

6. A `GameSummary` may exist with no job and no install (registered only).
7. An install or job may exist after the `GameSummary` has been dropped
   (refresh, sign-out). The native snapshot must still list it.
8. An `AddedGameRegistry` entry may share a Steam app id with an entitled
   `GameSummary` and/or a managed install. Registration, ownership and
   install are three facts. `Erase` must not uninstall.
9. An in-place import is a Local `GameSummary` plus an external location,
   with no managed install and no download job, until a copy/move is queued.

## 3. Removal during active operations

| Action | Native contract (current code) | Already covered? |
| --- | --- | --- |
| Uninstall game A while game B is downloading | A leaves `installed` and enters `uninstalling`. The running job for B is pushed back to queued, then continues. A’s folder is deleted without waiting for B to finish. | Yes: `UninstallDeletesFilesWhileDownloading` in `tests/install_service_test.cpp`. |
| Cancel a running download | The job is removed; its managed folder is deleted. If the run finished first, the install is kept (`LateCancelKeepsTheInstall`). | Yes. |
| Uninstall the game that is currently downloading | Not possible through `Uninstall` (it is not in `installed_`). `Cancel` is the path. | Implicit; a targeted assertion would make the contract obvious. |
| Install again while uninstalling | Ignored until the folder is gone. A failed deletion lists the game as installed again (`TakeRemovalFailures`). | Yes, in the same uninstall fixture. |
| Uninstall a game whose volume is absent | No-op; the game stays listed, unavailable. | Yes. |
| Uninstall a game whose folder is missing on a present volume | Forgotten via `InstallRunner::Forget`; nothing is deleted at that path. | Yes. |
| Unregister an added game (`Erase`) | Registry only. Files and jobs are untouched. | Persistence of Erase is tested in `sls_added_game_registry_test.cpp`. Cross-store “does not call Uninstall / does not drop a job” is not. |
| Remove an in-place import | `LocalLibrarySource::Remove`: leaves files. | Local import tests; not joined to Steam library or added-registry. |
| Steam library refresh or sign-out while a job or install exists | Steam `GameSummary` rows are replaced or cleared. `InstallService` is independent. Other stores’ games stay (`OtherSourceSurvivesSteam`). | Library membership is tested. The leftover install/job is not asserted. |
| Cancel or uninstall across a restart | `removing` lines resume; canceled jobs must not reappear. | Resume of `removing` is tested. Windows `std::rename` of `.playden-games` can leave canceled jobs listed (PR #14 / 016); the decided fix is a narrow atomic replace, not done here. |

## 4. Version and metadata changes

“Version” here is not a single field on `InstalledGame`. The relevant
changes are schema and metadata that can move while a `GameId` stays put.

| Change | Effect on projections | Coverage |
| --- | --- | --- |
| Library cache schema 1–6 (history, added-at, store, demo) | Membership rows gain or preserve fields. No job or install is created. Unsupported or lossy schemas are rejected. | `tests/library_cache_test.cpp`. |
| Organization schema / saved `scope = "installed"` | The rail is restored as a string. Who appears on it still depends on a live install snapshot. | PR #5 accepts and restores the scope; it does not compose membership. |
| Library refresh changes title, playtime, demo flag, or drops a row | `QueryLibrary` / `GameSummary` only. Jobs and installs keep the same `GameId`. | Title/query fixtures in PR #5. No join to `InstallSnapshot`. |
| `ApplyDiscovery` replaces depot pins / `manifest_gid` | Added-game metadata only. `InstallService` does not read the registry. | Base registry tests reject cross-app and duplicate pins without mutation. No install-service join. PR #1 timestamps a refresh; still not an install. |
| App details `install_bytes` change for an already installed game | `Install(id)` stays a no-op. The recorded `.playden-install.json` size is unchanged. | `Install` of an already-installed id is ignored in `install_service_test.cpp`. A later size in the estimate is not separately asserted. |
| Added-registry file version (legacy → v2 → v3, and PR #1 freshness sidecar / rev 4) | Registration restart only. | Base + PR #1 registry tests. |

There is no native “update this installed game to a newer depot or size”
API on `InstallService`. If one is wanted later, it needs its own design;
it should not be inferred from a catalog or app-details refresh.

`sls::HandoffJobQueue` *does* compare authorized `manifest_gid` values, but
task 004 decided that queue is not a second production scheduler. These
projections should not be tested against it.

## 5. Restart

Each store reloads itself. There is no single “library state” file.

| Store | After restart |
| --- | --- |
| Steam library cache | `LibraryService::LoadCached` / `LibraryCache::Load` for that account. |
| Local imports | `LocalLibrarySource` reloads `imports.json` and drive locations. |
| Added-game registry | `AddedGameRegistry::Load`. |
| Organization | `OrganizationStore::Load` (including scope `installed`). |
| Managed installs and jobs | `InstallService::Scan` of `.playden-games` and per-folder records/journals, as in §1.3 and task 016. |
| Copy/move imports | `LocalLibrarySource::Reconcile` against a fresh `InstallSnapshot`. |

`local_copy_test.cpp` already covers a large Reconcile matrix: paused copy
resume, cancel, crash between commit steps, missing job, orphan copy
folders, missing destination drive, uninstall without the source drive,
and a move that finished its rename before the restart. PR #14 adds
`InterruptedJournalReconcilesOnRestart` (queued leftover journals auto-start;
paused journals wait; a registry line with `install_bytes > 0`, no record,
and a journal is a paused interrupted job; an unregistered leftover journal
is not adopted; canceled jobs stay gone on Linux).

The missing restart tests are mostly **joins**: library cache + added
registry + `.playden-games` in one fixture, and the case where a Steam
library cache no longer lists a game that `Scan` still reports as installed
or downloading.

## 6. Existing coverage

Already on `windows-preview-test`, or on the cited open PRs:

- **Library query and organization (PR #5).** Case-insensitive title search,
  developer filter, mixed Steam/Local identities, duplicates, empty results,
  favorites / hidden / hide-demos / compat-playable composition, sort
  stability, provenance preserved. The PR text itself says this is *not*
  `browse.cpp`, and does not cover installed, imported, collection or hidden
  *membership*, or Home shelves.
- **Library cache and controller.** Schema and corruption fixtures;
  multi-store merge; Steam refresh or sign-out leaves Local games;
  stale Steam completions cannot repopulate after sign-out.
- **Added-game registry (base, plus PR #1).** Migration, discovery
  provenance, Commit fail-closed, Erase, CRLF, malformed load; PR #1 adds
  freshness and recovery.
- **InstallService (base).** Queue, pause, resume, DownloadNow, space
  admission, waiting for sign-in, uninstall versus running download, late
  cancel, restart of installed / queued / paused jobs, absent volumes,
  missing folders, completed-download dismissals.
- **PR #14.** Journal-backed restart, progress-from-runner, no adoption of
  unregistered leftovers. Documents the Windows registry-publish gap.
- **Local copy/move.** `ProjectInstalledLocations` used in
  `CopiesIntoPlayden`; Reconcile cases listed in §5.
- **UI-only (not the recommended place to extend).**
  `homebrew_library_model_test.cpp` (`live_install_requests_and_projection`,
  volumes) feeds `UpdateInstalls` with already-projected live structs.
  `homebrew_installed_locations_test.cpp` exercises in-place import play and
  restart at the host/UI layer, including “no managed installation, no job”.

## 7. Gaps

1. No isolated test composes `GameSummary` + `AddedGameRegistry` +
   `InstallSnapshot` + optional external locations into the three
   projections without going through the shared UI.
2. `QueryLibrary` correctly ignores install state, so the Installed rail
   cannot be tested there. PR #5 deferred a shared filter helper to Phase 2.
   A **test-local** composer (same approach as PR #5’s favorites composition)
   is enough; do not extract or edit `browse.cpp`.
3. Leftover managed installs or jobs after a library refresh or sign-out
   are not asserted.
4. `AddedGameRegistry::Erase` is not tested against a live `InstallService`
   for the same app id (must not uninstall or cancel).
5. “`Uninstall` is a no-op on a downloading game; `Cancel` is the removal
   path” is only implicit.
6. A metadata or app-details “version” change (title, demo flag, depot pin,
   new `install_bytes` estimate) is not shown to leave jobs and recorded
   install sizes alone.
7. Organization scope `installed` is persisted, but membership after
   restart is not checked against a synthetic `InstallSnapshot` (managed +
   in-place + unavailable volume).
8. Windows `.playden-games` publish is still `std::rename` on the base
   (016 follow-up). New tests should stay valid on POSIX and, if run under
   Wine or Windows, treat canceled-job resurrection as the known gap until
   the atomic-replace fix lands.

## 8. Prioritized synthetic tests

Implement later, in isolated test files, against public headers only.
Suggested home: a new `tests/library_install_state_test.cpp` (and small
extensions to `tests/install_service_test.cpp` where the fixture is already
an `InstallService`). Use generated harmless bytes, fake `InstallRunner`s
and temporary directories. No production edits, no entitlement changes, no
shared UI, no workflow changes, and do not touch
`tests/sls_native_install_runner_test.cpp`.

Do not add install filters to `QueryLibrary`. Keep progress after restart
unknown until the runner reports it. Do not adopt unregistered leftover
folders as jobs.

### P0 — contracts that define the three projections

1. **Registered only.** A synthetic Steam `GameSummary` and a Local
   `GameSummary` with no `.playden-games` rows and an empty added-game
   registry classify as registered, not installed, not downloading.
   `QueryLibrary` returns both identities; `InstallSnapshot` is empty.
2. **Downloading.** `InstallService::Install` of a Steam id that also has a
   `GameSummary` produces a job and not an `installed` row. Classification:
   registered + downloading, not installed. After the fake runner finishes:
   registered + installed, not downloading; the id may also appear in
   `completed`.
3. **Installed exclusivity.** While that job is running, the same id is
   absent from `installed` and `uninstalling`. `Install` of an already
   installed id is still ignored after completion.
4. **Catalog registration is not an install.** `AddedGameRegistry::Upsert` +
   `ApplyDiscovery` for an app id with no library row and no registry line
   in `.playden-games` does not create a job or an `InstalledGame`.
   Classification: registered-catalog-only.
5. **Managed versus in-place.** Feed `ProjectInstalledLocations` with one
   managed Steam install and one external Local location, then with both
   kinds for the same Local id. Managed wins; the external-only id is
   installed in the composed location list but absent from
   `InstallSnapshot.installed`.
6. **Cite, do not duplicate, the existing uninstall-during-download and
   restart fixtures** in `install_service_test.cpp` and (once merged) PR #14
   `InterruptedJournalReconcilesOnRestart`. New work should only add the
   joins those files do not make.

### P1 — removal, refresh and restart joins

7. **`Uninstall` of a downloading id is a no-op**; `Cancel` removes the job
   and the partial folder. Assert both in one fixture.
8. **Erase does not uninstall.** Entitled `GameSummary` + managed install +
   added-registry entry for the same Steam app; `Erase` + `Commit` leaves
   `InstallSnapshot.installed` (or the job) unchanged and does not call
   `InstallRunner::Remove`.
9. **Library refresh drops a row, install remains.** Start with a Steam
   `GameSummary` and a finished install (or a paused job). Replace the
   library snapshot with a list that omits that id (or `Clear` the Steam
   source). `QueryLibrary` no longer returns it; `InstallSnapshot` still
   does. Local `GameSummary` rows in the same fixture stay.
10. **Title / demo / depot change keeps identity.** Refresh the
    `GameSummary` title and demo flag; `ApplyDiscovery` with a new
    `manifest_gid`. Favorites (`OrganizationSnapshot`) and the install or
    job still key on the same `GameId`. Recorded `install_bytes` do not
    follow a new app-details estimate.
11. **Restart of three stores.** Write a library cache, an added-games
    file, and a `.playden-games` with one installed game, one paused job
    (registered line, `0\tpaused`), and one `removing` line on an absent
    volume. New `LibraryCache`, `AddedGameRegistry` and `InstallService`
    instances see the same ids and states. Progress on the paused job stays
    zero until a runner reports. The `removing` line stays listed, not
    installed, until the volume is back.
12. **Saved Installed rail.** After PR #5, restore `scope == "installed"`
    and apply a test-local membership function to a synthetic snapshot that
    includes a managed install, an unavailable-volume install, an in-place
    import, a downloading job, and a registered-only row. Expected:
    managed + unavailable + in-place are in; downloading-only and
    registered-only are out. Do not edit organization storage.

### P2 — edges, once P0/P1 hold

13. `Adopt` during `uninstalling` or while a job exists returns false and
    does not add a second install (partially implied today).
14. A public catalog search result (not in `GameSummary`, not in the added
    registry) never classifies as registered, installed or downloading,
    even if a stray folder exists (016: do not adopt orphans).
15. Changing only `InstallSnapshot.completed` dismissals does not drop the
    game from `installed`.
16. If Windows / Wine runs are added, treat canceled-job resurrection after
    restart as the known `SaveRegistry` gap until the decided atomic
    replace exists; do not weaken the POSIX assertion.

## 9. Limitations of this audit

- No physical Windows host was used. The `.playden-games` replace failure
  is taken from the PR #14 Wine result and the 016 decision, not re-run
  here.
- Official `ctest --preset homebrew-host` was not run (pinned curl / Mbed
  TLS prefix missing in this clone). This PR adds no test binary.
- Related PRs #1, #5 and #14 are still open and may need rebase onto
  `9875411`. Their described tests were read from those branches, not
  merged.
- Shared UI wording and shelf order were read only to name the projections.
  They are not a specification to re-implement.

## 10. Questions

1. Should a game that leaves the entitlement library while it is still
   installed or downloading remain visible in those projections (native
   snapshot wins), or should absence from `GameSummary` hide it (current
   `browse.cpp` `append_known` / `filtered_games` join)? This plan tests
   both facts and does not change the UI.
2. Should composition stay a test-local helper, as PR #5 did for favorites,
   or is a later shared helper (Phase 2) wanted — still not
   `QueryLibrary` itself?
3. Is “`Install` of an already installed game is a no-op” the intended
   contract when catalog metadata, depot pins, or app-details sizes change,
   or should a separate update/reinstall flow be designed later?
4. If an added-game registration and a managed install share a Steam app
   id, is unregister-only still correct even when the install was created
   through the entitled library path?
5. For the saved Installed rail, should unavailable-volume managed installs
   and in-place imports count as installed (as the current live UI does)?
6. Should leftover jobs or installs whose `GameSummary` is gone surface as
   a follow-up UX, or is keeping them only in `InstallSnapshot` enough?
