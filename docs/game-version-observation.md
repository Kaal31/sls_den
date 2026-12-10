# Read-only game version observation (task 027, phase 1.3)

Supporting native contract for version-change detection. The application layer owns the
interface to the UI and the integration; this change adds only a pure comparison helper, its
tests and this document. It changes no provider access, content acquisition, depot selection,
DRM or entitlement decision, install/update operation or shared UI, and adds no second
installation pipeline.

All line numbers refer to the base commit `45b608f` (`windows-preview-test`).

## 1. Native data availability

| Question | Answer | Where |
| --- | --- | --- |
| Is the **latest** build id per branch parsed? | Yes. `AppInfo::branches` holds `(branch name, buildid)` from Steam's PICS app info (`depots/branches/<name>/buildid`). A missing or non-numeric `buildid` becomes `0`. | `src/steam/backend/app_info.h:77`, `src/steam/backend/app_info.cpp:355-366`; covered by `tests/steam_app_info_test.cpp:219` |
| Is it **exposed** beyond the parser? | No. `AppDetails` (what the UI side receives) has no build field, and `DetailsFromAppInfo` never reads `branches`. The install runner parses the same app info but only uses depots, launches and DLC. | `src/steam/app_details_service.h:30-45`, `src/steam/backend/cm_app_details.cpp:7-46`, `src/steam/backend/steam_install_runner.cpp:87-99` |
| Is an **installed** build id recorded? | **No.** The install record `.playden-install.json` is `{"version":1,"app_id":N[,"store","game"],"install_bytes":N,"files":N,"depots":[{"id":D,"manifest":"G"},...]}`. It has no build id and no branch. | writer `src/steam/backend/depot_installer.cpp:1022-1035`; the local-import twin `src/stores/local/copy_runner.cpp:223-228` writes `"depots":[]` |
| Does the download journal hold one? | No. Its header is depot-id:manifest-gid pairs only. | `src/steam/backend/depot_installer.cpp:606-610` |
| What does the install service read back? | Only `install_bytes` from the record (`RecordedBytes`) and the record file's mtime as `finished_at`. `InstalledGame` and `InstallSnapshot` carry no build or branch. | `src/installs/install_service.cpp:149-172`, `:338-339`, `:855`; `src/installs/install_service.h:76-83`, `:108-118` |
| Steamworks facts file | Depots and owned DLC only. | `src/steam/backend/steam_install_runner.cpp:214-223` |
| Steam Cloud `app_build_id` | The field exists on the begin-batch request but the caller always sends `0`. It is not a source. | `src/steam/backend/cloud_sync.cpp:1036-1037`, `src/steam/backend/cloud_messages.cpp:163-174` |
| Registered games (SLS registry) | Holds metadata refresh times and depot pins. Neither is an installed build. | `src/sls/added_game_registry.h:28-36`, `src/sls/manifest_metadata.h:14-17` |

**Conclusion.** The native service records a comparable build identifier for the *latest* side
in memory (parsed, then dropped) and **does not record one for the installed side at all**. Until
that is recorded, every game's status is `unknown` / `installedUnavailable`. That is the
intended, honest answer; nothing is inferred.

### What is deliberately not used

* `finished_at` / the record mtime, `WallNow()`, registration or refresh times: they say when,
  not which build.
* Depot ids and manifest gids in the install record or journal. They are per-depot content
  identities, not a build id, a build can change them for only some depots, and the provider
  metadata path may replace them (`src/steam/backend/steam_install_runner.cpp:195-198`:
  `target.depots = metadata.depots`), so they are not trustworthy for this purpose.
* File names, install folders, source ids and any optional provider data.

## 2. Interface

`src/sls/game_version_observation.h` / `.cpp`, namespace `playden::sls`, part of the existing
`sls_manifest` library (`cmake/SlsManifest.cmake`). Pure functions: no I/O, no clock, no
globals, no exceptions, no threads.

```cpp
enum class VersionStatus { kUnknown, kUnchanged, kChanged };   // the three statuses, unchanged in meaning

enum class VersionReason {                                      // alongside the status, never instead of it
  kBuildsEqual, kBuildsDiffer,                                  // the only reasons for kUnchanged / kChanged
  kInvalidIdentity, kAppMismatch, kBranchMismatch,              // identity problems      -> kUnknown
  kInstalledUnavailable, kLatestUnavailable,                    // no data                -> kUnknown
  kInstalledStale, kLatestStale,                                // data too old           -> kUnknown
  kMalformedBuildId                                             // unusable id            -> kUnknown
};

enum class ObservationState { kUnavailable, kStale, kCurrent }; // the caller's verdict on one observation

struct BuildObservation {
  std::uint32_t app_id = 0;
  std::string branch;     // exact, case sensitive ("public")
  std::string build_id;   // opaque, compared byte for byte, never parsed or ordered
  ObservationState state = ObservationState::kUnavailable;
};
struct VersionComparison { VersionStatus status; VersionReason reason; };

VersionComparison CompareBuilds(const BuildObservation& installed, const BuildObservation& latest);

std::optional<std::string> BuildIdFromSteamBuildId(std::uint64_t buildid);        // 0 -> nullopt
BuildObservation LatestFromSteamBranches(std::uint32_t app_id, std::string_view branch,
    const std::vector<std::pair<std::string, std::uint64_t>>& branches,           // AppInfo::branches
    ObservationState freshness);

const char* VersionStatusName(VersionStatus);   // "unknown" "unchanged" "changed"
const char* VersionReasonName(VersionReason);   // "buildsEqual" "buildsDiffer" "invalidIdentity" ...
```

### Design choice: reasons alongside the statuses

The three statuses keep their contract meaning. Unavailable, stale and mismatched cases are all
`kUnknown`, because none of them is evidence of a change, and are told apart by `reason`.
`kChanged` therefore only ever means "same app, same branch, two trusted ids that differ".
A consumer that only cares about the three statuses can ignore `reason`. Staleness is a
caller verdict (`ObservationState`) because the helper has no clock and does not own the
freshness policy.

### Decision order (first match wins)

1. Identity valid: `app_id != 0` and branch is 1..64 characters of `[A-Za-z0-9._-]` on both sides. Else `kInvalidIdentity`.
2. Same `app_id`. Else `kAppMismatch`.
3. Same branch (exact, case sensitive). Else `kBranchMismatch`.
4. Installed side: `kUnavailable` -> `kInstalledUnavailable`; `kStale` -> `kInstalledStale`.
5. Latest side: `kUnavailable` -> `kLatestUnavailable`; `kStale` -> `kLatestStale`.
6. Both ids are 1..64 printable ASCII characters without spaces. Else `kMalformedBuildId`.
7. Equal -> `kUnchanged`/`kBuildsEqual`; different -> `kChanged`/`kBuildsDiffer`.

Notes: ids are opaque and unordered, so a lower "latest" id (a rollback) is `kChanged`, and
`"007"` differs from `"7"`. A stale side is never reported as unchanged or changed even if the
ids would match or differ: newer data may disagree. When both sides are unavailable the
installed side is reported first.

`LatestFromSteamBranches` returns an unavailable observation when the branch is absent, has
`buildid` 0, or is listed twice with different values. Build id `0` is Steam appinfo's "absent"
and is never turned into a comparable id.

## 3. Minimal native contract still required (installed side)

The smallest addition, which this change does **not** make because it touches the install
pipeline (outside this task's scope):

1. When `SteamInstallRunner::InstallApp` has parsed app info (`steam_install_runner.cpp:99`) and the install
   completes, write one extra object to the install record next to `depots`, taken from
   the *same* `AppInfo` that selected the depots:
   `"build":{"app_id":N,"branch":"public","build_id":"12345"}`.
   `branch` is the branch whose manifests were installed (today the public branch, as
   `DepotInfo::manifest_gid` is the public-branch manifest, `app_info.h:23`);
   `build_id` is `BuildIdFromSteamBuildId(AppInfo::branches["public"])`.
2. Write it **only** when the installed depots came from Steam's own plan (provider metadata
   status `disabled`, i.e. `target.depots` unchanged by `steam_install_runner.cpp:195-198`).
   Otherwise omit it, so an installed id is never claimed for content chosen by optional
   metadata. Older records, local imports and records without the object stay unavailable.
3. Read it back where the record is read (`install_service.cpp:159-172`) into a new optional
   field on `InstalledGame` (for example `std::optional<InstalledBuild>{branch, build_id}`),
   treating a missing, unparsable, oversized or mismatching-`app_id` object as absent.
4. Expose the *latest* side: add an optional per-branch build to `AppDetails`
   (`DetailsFromAppInfo` already has `AppInfo::branches`), or hand `LatestFromSteamBranches` the
   branches where app info is already parsed.

Nothing here needs new network calls, credentials or downloads: the latest id comes from the
PICS app info the app already fetches for the same app.

## 4. Integration instructions

```cpp
#include "sls/game_version_observation.h"
using namespace playden::sls;

// installed: from the install record once step 3 exists; until then an unavailable observation.
BuildObservation installed{app_id, "public", /*build_id=*/"", ObservationState::kUnavailable};
if (installed_game.build)  // hypothetical field from the contract above
  installed = {app_id, installed_game.build->branch, installed_game.build->build_id, ObservationState::kCurrent};

// latest: from app info fetched or cached under the app's own freshness policy.
const BuildObservation latest = LatestFromSteamBranches(
    app_id, installed.branch, app_info.branches,
    app_info_fresh ? ObservationState::kCurrent : ObservationState::kStale);

const VersionComparison result = CompareBuilds(installed, latest);
// result.status: unknown / unchanged / changed. Show "changed" only for kChanged.
// Use result.reason (or VersionReasonName) for diagnostics or a hint; do not turn
// unknown reasons into a change.
```

* Compare against the branch the game was installed from (`installed.branch`), not an assumed
  `public`; a different branch yields `kBranchMismatch`.
* Keep staleness policy in the caller (it owns the clock).
* The status is read-only information. It must not start an update, change depot selection, or
  feed an entitlement decision.
* The Windows workflow `windows-sls-integration.yml` lists its SLS test cases explicitly;
  `sls_game_version_observation` is registered with CTest in `cmake/SlsManifest.cmake`
  but is not in that list because this task may not edit `.github`.

## 5. Tests

`tests/sls_game_version_observation_test.cpp`: synthetic opaque ids only, no files, network or
secrets. Covers equal/different/rollback/opaque comparison, app and branch mismatch, invalid
identity, unavailable and stale on each side (never `changed`), malformed ids, the Steam branch
adapter (missing branch, `buildid` 0, duplicate branches, exact-case lookup) and the end-to-end
"today's data" case (`unknown`/`installedUnavailable`).
