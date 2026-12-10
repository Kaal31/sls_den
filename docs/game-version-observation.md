# Read-only game version observation (task 027, phase 1.3)

Supporting native contract for version-change detection. The application layer owns the
interface to the UI and the integration; this change adds only a pure comparison helper, its
tests and this document. It changes no provider access, content acquisition, depot selection,
DRM or entitlement decision, install/update operation or shared UI, and adds no second
installation pipeline.

Section 1 describes the native data **before** task 028 and its line numbers refer to base
commit `45b608f`. Sections 3 to 6 describe what task 028 added on top of the merged helper
(`32f6d57`) and are the current contract.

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

## 3. Native contract added by task 028

Everything here is read-only and additive. Nothing about content acquisition, depot/manifest
selection, entitlement, DRM, install/update scheduling, verification, provider transport or the
shared UI changed.

### 3.1 Latest build: `AppDetails::latest_build`

`steam::AppDetails` (`src/steam/app_details_service.h`) has a new optional member:

```cpp
struct BranchBuild { std::string branch; std::string build_id; };   // build_id: opaque decimal text
std::optional<BranchBuild> latest_build;                            // Steam's "public" branch
```

* Filled in `DetailsFromAppInfo` (`src/steam/backend/cm_app_details.cpp`) from the same
  `AppInfo::branches` entry the parser already produced: branch exactly `"public"`, `build_id` =
  the non-zero `buildid` in decimal.
* Absent (unknown) when the app info is unreadable (`available == false`), has no `public`
  branch, no `buildid`, `buildid` 0 or a non-number, or spells the branch differently (`Public`).
  Only the public branch is exposed because only its manifests are ever installed.
* It does not influence `windows_installable`, sizes, launches or depot selection, and is set
  even when the app has no Windows content (it is a fact about the app info, not about
  installability).
* **Freshness is the service's existing cache lifetime.** `AppDetailsService` keeps one result per
  game for an account generation (`Request` de-duplicates, `Invalidate` / a new generation drops
  everything, a failed fetch yields `available == false` and is retried on the next `Request`).
  It has no time-to-live. `AppDetails::account_generation` says which generation produced a
  result, so a consumer holding details from an older generation than the current one has stale
  data, and a result with `available == false` or no `latest_build` is unavailable.

### 3.2 Installed build: the install record's optional `build` member

`src/installs/installed_build.h/.cpp` (namespace `playden::installs`, built into `playden_steam_core`):

```cpp
struct InstalledBuild { std::uint32_t app_id; std::string branch; std::string build_id; };
bool ValidInstalledBuild(const InstalledBuild&);
std::string SerializeInstalledBuild(const InstalledBuild&);                  // "build":{...} or "" if invalid
std::optional<InstalledBuild> ParseInstalledBuild(std::string_view record, std::uint32_t steam_app);
std::optional<InstalledBuild> ReadInstalledBuild(const std::string& path, std::uint32_t steam_app);
```

Record format (`.playden-install.json`, still `"version":1`; the new member is appended after
`depots`):

```json
{"version":1,"app_id":400,"install_bytes":4096,"files":3,"depots":[{"id":420,"manifest":"2222"}],
 "build":{"app_id":400,"branch":"public","build_id":"9001"}}
```

Rules (`ParseInstalledBuild`), each of which yields **absent / unknown** rather than an error:

* the record is one well-formed JSON object of at most 64 KiB (nesting at most 16);
* it is for a Steam game: no `store` member, and its top-level `app_id` equals the app asked for;
* it has exactly one `build` member, an object with exactly `app_id` (equal to the record's),
  `branch` and `build_id`, each once; strings without escapes, 1..64 characters of
  `[A-Za-z0-9._-]`; escaped keys are rejected;
* older records, other stores' records, imported files, truncated or oversized files, wrong
  types and mismatched ids are all simply absent. Nothing is backfilled or inferred.

`installs::InstalledGame::build` (`std::optional<InstalledBuild>`, last member, so existing
positional initialisers still compile) is filled where the service reads a record: at start
(`Scan`), when it lists a finished install, and in `Adopt` (always absent there: imported games
are not Steam installs). A game whose volume is missing keeps `build` absent. `InstallSnapshot`
carries it through `installed`. `CompletedDownload` is unchanged.

**Old readers.** The existing reader (`RecordedBytes`) finds `"install_bytes":` by name in the
first 4096 bytes, which still precedes everything else; the test `installed_build_test` carries a
verbatim copy of it and shows it reads the same value with and without the new member, and
`install_record_build_test` shows a record without a build is byte for byte the old format.
`RemoveManagedInstall` and the other users only test that the file exists.

### 3.3 Writer: wired, only from Steam's own plan

Yes, the existing install completion already knows the exact build without any change to
acquisition, so the writer is wired, narrowly:

* `SteamInstallRunner::InstallApp` has the parsed `AppInfo` that selected the depots. After the
  optional source/provider metadata step, **only if `metadata.status == "disabled"`** (neither a
  source nor a provider touched the plan, not even a failed or unreachable one), it sets
  `InstallTarget::build` to `{app_id, "public", decimal(buildid)}` when the same app info lists a
  non-zero `public` build. Otherwise it stays unset.
* `DepotInstaller::Run` appends the member to the record it already writes when the install
  completes, only if the build is valid, names the target's `app_id`, the game is a Steam game
  (not another store's), and **no depot was skipped** (a refused borrowed depot means the
  install is not the whole build). It adds no step and no read; a failed or canceled run writes no
  record, as before.
* Pairing assumption (documented, not changed): the depots' public manifests and the `public`
  `buildid` come from one PICS app-info buffer, so they describe the same published build; the
  installer's journal header compares manifest ids and restarts the download when they change, so
  a resumed install is written for the build of the run that completed it.

It is absent for: installs made before this change, installs where a source/provider was
active, installs with a skipped depot, imported/copied games, apps with no usable public build,
and records that fail the rules above.

### 3.4 Not done / out of scope

* No backfill of existing installs, no inference from depot or manifest ids, timestamps, file
  names or provider data.
* Non-public branches are not exposed (`latest_build` is public only) and not installed.
* No UI, no update action, no scheduling.

## 4. Integration contract (for the application layer)

```cpp
#include "sls/game_version_observation.h"
#include "steam/app_details_service.h"
using namespace playden::sls;

// installed: only when the service recorded it for this exact Steam app.
BuildObservation installed{app_id, "", "", ObservationState::kUnavailable};
if (installed_game.build && installed_game.build->app_id == app_id)
  installed = {app_id, installed_game.build->branch, installed_game.build->build_id, ObservationState::kCurrent};

// latest: the AppDetails the service delivered for this game.
BuildObservation latest{app_id, "public", "", ObservationState::kUnavailable};
if (details.available && details.latest_build)
  latest = {app_id, details.latest_build->branch, details.latest_build->build_id,
            details.account_generation == current_generation ? ObservationState::kCurrent : ObservationState::kStale};

// An absent installed build has no branch to compare with: leave it unknown without calling.
const VersionComparison result = installed.state == ObservationState::kUnavailable
    ? VersionComparison{VersionStatus::kUnknown, VersionReason::kInstalledUnavailable}
    : CompareBuilds(installed, latest);
```

Notes:

* `Request(id, generation)` on `AppDetailsService` is what makes `latest_build` appear; nothing
  else fetches it. No new network call exists.
* `installed.branch` is whatever the record says; a record for a non-public branch yields
  `kBranchMismatch` against `latest_build` (public), which is unknown, not a change.
* "Changed" means a different build, not necessarily a newer version (ids are opaque).
* Stale: the service has no time-to-live. If a time-based policy is wanted, keep the time the
  details arrived in the application layer and pass `kStale` yourself; the helper never reads a clock.
* Reasons (`VersionReasonName`) are for diagnostics and hints; only `kChanged` means changed.
* Do not feed the status into any acquisition, entitlement or update decision.

## 5. Tests

Every test uses synthetic ids, records and transports; no network, credentials, provider data
or content.

| Test | Covers |
| --- | --- |
| `tests/sls_game_version_observation_test.cpp` (027) | comparison helper, reasons, Steam branch adapter |
| `tests/installed_build_test.cpp` | serialize/parse round trip, old record, old-reader compatibility (verbatim copy of `RecordedBytes`), app/branch/store mismatch, ~25 malformed records, escapes, duplicates, depth and size caps, file reading |
| `tests/install_service_test.cpp` (`InstalledBuildComesFromTheRecord`) | the service lists `InstalledGame::build` at start, for a finished install and after a restart; old, mismatched, store-less and empty-id records stay absent while `install_bytes` is unchanged |
| `tests/app_details_test.cpp` (`LatestBuildIsExposedFromTheSameAppInfo`, `ServiceKeepsBuildWithItsGeneration`) | `latest_build` from app info (order, 0, missing, non-numeric, case, unreadable, non-Windows app) and through the service per generation, including a failed fetch |
| `tests/install_record_build_test.cpp` | `DepotInstaller` writes the member only for a valid, same-app, Steam, no-skipped-depot build and leaves the rest of the record byte for byte; `SteamInstallRunner` wires it only from Steam's own plan (not with sources/provider active, no/0/non-public build) with unchanged depot requests |

CMake registers `installed_build` and `install_record_build` next to `sls_native_install_runner`
(`cmake/SteamBackend.cmake`). As with task 027 the Windows workflow lists its cases explicitly and was not edited.

## 6. Limitations

* Installs made before this change, with a provider/source active, or with a skipped depot have no
  installed build and stay unknown; there is no backfill by design.
* `install_record_build_test` needs the Steam backend libraries (curl, Mbed TLS); on the box used for
  task 028 it was built by hand with link-only stubs for the network and codec symbols it never calls.
* Real Windows (MSVC) was not available.
