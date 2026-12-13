# Read-only game version observation (tasks 027, 028, 029)

Supporting native contract for version-change detection. The application layer owns the
interface to the UI and the integration; this change adds only a pure comparison helper, its
tests and this document. It changes no provider access, content acquisition, depot selection,
DRM or entitlement decision, install/update operation or shared UI, and adds no second
installation pipeline.

Section 1 and the "Interface" section (2) are the original task 027 findings and helper, kept as
history; their line numbers refer to base commit `45b608f`. Where they say the latest build is "not
exposed" they are superseded by `75b959b` (section 3). Sections 3 to 7 are current as of `75b959b`
(task 029).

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

## 3. Reconciliation: PR #21 versus `75b959b`

`75b959b` ("Display last observed Steam public build without changing installation behavior") is
on `windows-preview-test`. PR #21 (task 028, head `af0f9e1`) overlaps it and is superseded and split by
this change. Do not merge PR #21 as-is.

| Part of PR #21 | State | Where |
| --- | --- | --- |
| `AppDetails::latest_build` (`BranchBuild`), set in `DetailsFromAppInfo`, and its `app_details_test` cases | **Already integrated, in `75b959b`** (its version is stricter: a zero or conflicting public value is unknown). Dropped from PR #21; nothing re-added here. | `src/steam/app_details_service.h`, `src/steam/backend/cm_app_details.cpp`, `tests/app_details_test.cpp` |
| Display of the observation ("Last observed public build", "Installed build not compared"; wrong account, wrong generation and malformed values rejected) | **Integrated, `75b959b`**; not part of PR #21 | `src/homebrew/simulation.*`, `controller.cpp`, `tests/homebrew_live_model_test.cpp` |
| `src/installs/installed_build.{h,cpp}`: serializer and strict parser for an optional `"build"` record member | **Separated here, for independent review** (parser reviewed and hardened, section 5) | this PR |
| `tests/installed_build_test.cpp` | **Separated here**, extended with the review cases | this PR |
| `InstalledGame::build` and read-only reading at the two places the service already lists an install from its record (start-up scan, `Adopt`) | **Separated here** as a read-only change (section 4). It writes nothing and changes no queue or state handling. | `src/installs/install_service.{h,cpp}` |
| The third read site (a game that finishes installing in the same run) | **Dropped**: it would add file I/O to the worker's completion path under the service lock. A finished install shows no build until the next start (tested). | - |
| Writer: `InstallTarget::build`, `DepotInstaller::Run` appending the member, `SteamInstallRunner::InstallApp` setting it, and `tests/install_record_build_test.cpp` | **Deferred, not carried.** It changes installer and runner code. Nothing in the application writes a `build` member after this PR; the field stays absent for every real install. Recommendation in section 6. | PR #21 only |
| Helper comment tweak in `sls/game_version_observation.h`, the old doc rewrite | Dropped / replaced by this document | - |

Net effect of this PR on behavior: none for users. No installer, acquisition, content access,
entitlement, provider, shared UI or workflow file is touched.

## 4. What this PR contains

### 4.1 The record member

`src/installs/installed_build.{h,cpp}` (namespace `playden::installs`, built into `playden_steam_core`):

```cpp
struct InstalledBuild { std::uint32_t app_id; std::string branch; std::string build_id; };
bool ValidInstalledBuild(const InstalledBuild&);
std::string SerializeInstalledBuild(const InstalledBuild&);     // `"build":{...}` or "" for an invalid build
std::optional<InstalledBuild> ParseInstalledBuild(std::string_view record, std::uint32_t steam_app);
std::optional<InstalledBuild> ReadInstalledBuild(const std::string& path, std::uint32_t steam_app);
```

```json
{"version":1,"app_id":400,"install_bytes":4096,"files":3,"depots":[{"id":420,"manifest":"2222"}],
 "build":{"app_id":400,"branch":"public","build_id":"9001"}}
```

`ParseInstalledBuild` returns a build only if all of the following hold; otherwise "absent" (unknown),
never an error:

* the whole record is one well-formed JSON object (RFC 8259 grammar for numbers, literals, string
  escapes; whitespace only space, tab, CR, LF), at most 64 KiB and 16 levels deep, with nothing after it;
* it has no `store` member (another store's record is never a Steam build);
* its top-level `app_id` is a plain unsigned decimal (no sign, fraction, exponent, leading zero) that
  fits 32 bits and equals the app asked for;
* it has exactly one top-level `build` member (nested ones are ignored), an object with exactly
  `app_id` (same number), `branch` and `build_id`, each once;
* `branch` and `build_id` are 1..64 characters of `[A-Za-z0-9._-]` with no escapes, and the build id
  is not all zeros (Steam's "no build id");
* a key written with an escape is rejected rather than interpreted.

`ReadInstalledBuild` reads at most 64 KiB + 1 byte, and only from a regular file: on POSIX it opens
non-blocking and checks the opened descriptor, elsewhere it checks the path first.

### 4.2 Read-only service use

`InstalledGame::build` (`std::optional<InstalledBuild>`, last member, so positional initialisers
keep compiling) is filled in `InstallService::Scan` (once, in the constructor) and `Adopt` from the
same record file the service already opens for `install_bytes` and the finish time. Steam games
only; imports, other stores and unavailable volumes are absent. The service never writes or
rewrites a record, and `InstallSnapshot` simply carries the field.

## 5. Parser review

Reviewed in isolation with synthetic records (`tests/installed_build_test.cpp`, dozens of positive and
negative cases). Findings:

| # | Finding | Result |
| --- | --- | --- |
| 1 | `ReadInstalledBuild` used `fopen`, which **blocks forever on a FIFO** at the record path, and would read a device such as `/dev/zero` up to the cap. (`RecordedBytes`, which the service already uses, has the same blocking behaviour; the new reader no longer adds a second exposure.) | **Fixed**: non-blocking open and `S_ISREG` on the opened descriptor. Test first: a FIFO made the test hang until `timeout` killed it. |
| 2 | A `build_id` of `"0"` (Steam's absent value) was accepted as an observed build. | **Fixed** in `ValidInstalledBuild` (also rejects `"000"`). Test first. 75b959b's display already refuses it. |
| 3 | Nested `build` members (inside `depots` or another member) are not top-level data. | Correct already; test added. |
| 4 | Duplicate top-level `app_id`/`build`/`store`, duplicate fields inside `build`, escaped keys (`"bui\u006cd"`), unknown fields inside `build`. | Correct already (absent); tests exist. |
| 5 | Unknown top-level members of any valid shape. | Ignored by design (forward compatibility); test added. |
| 6 | Malformed JSON elsewhere (bad numbers `01`, `1.`, bad literals, bad escapes, trailing commas, comments, two records, truncation, control bytes). | The whole record is unreadable, so the build is absent. Test added. This is stricter than the old reader, which only searches for `install_bytes`. |
| 7 | Encoding: a UTF-8 BOM, NUL padding, form feed or non-breaking space around the record. | Absent (not valid JSON). Other members' strings are skipped without UTF-8 validation (lone surrogates and invalid UTF-8 there do not matter); in `branch`/`build_id` only ASCII tokens are accepted. |
| 8 | Size and depth: exactly 64 KiB read, one byte more not; 16 levels read, more not. | Tested at the boundary. A legitimate record is far smaller (a few hundred bytes plus about 40 per depot). |
| 9 | Numbers: `4e2`, `400.0`, `+400`, `0400`, `0x190`, 2^32 and larger. | Rejected for `app_id`; tested. |

Not a parser defect, noted: a Steam record written by the installer today never has a `store`
member, so any `store` key (even `"steam"`) is treated as not-Steam.

### Compatibility of the format

* **Old readers.** The only reader of record contents, `RecordedBytes`, finds `"install_bytes":` by name in the
  first 4096 bytes and ignores everything else; a verbatim copy in the test shows it returns the
  same value with and without the member. Other code only tests that the file exists.
  **Rule for any future writer:** keep `install_bytes` inside the first 4096 bytes (it precedes
  `depots` today; append `build` after it, as in the example).
* **Downgrade.** An older Playden ignores the member; a newer one reading an older record sees no build.
* `"version"` stays 1: the member is additive, and a reader must treat its absence as unknown.
* **Imports and other stores** never carry a build; `copy_runner`'s record is unchanged.

### Integrity limitations (what the file can and cannot prove)

The record is a plain, unsigned file in the game's own folder.

* It is **not tamper-evident or authenticated**. The game, Wine, a mod tool, a config fix or the user
  can edit or replace it. A parsed build is a claim made by whoever last wrote the file.
* It is **not bound to the files on disk**. Nothing verifies the installed files against the recorded
  build after completion; later modification, partial deletion or copying the record to another
  install of the same app leaves a valid-looking record. The `depots[].manifest` ids next to it are
  not checked against it either.
* The build is **per app only**: a record copied between installs of the same app is indistinguishable.
* An install that was **never completed has no record**, so an interrupted install has no build; the
  record is written atomically (`ReplaceInstallMetadata`) only after the journal is complete.
* A different build id **need not mean different content**: Steam can publish a new `buildid` with
  unchanged manifests, so "changed" means a different build, not newer or different files.
* It says nothing about **which branch's files** are on disk beyond what the writer claimed; the
  parser accepts any token as the branch.
* Anything read from disk should be treated as **display information only**, never an input to
  installation, update, entitlement or content decisions.

## 6. Docs-only recommendation: can an exact installed build be established?

**Not today, and not without a change to installer code.** Nothing recorded by the existing native
authorized install completion names a build:

* the record holds `app_id`, `install_bytes`, `files` and per-depot `{id, manifest}` only
  (`depot_installer.cpp`, record write after the journal is complete), and `InstallRunner::Result`
  carries no build either, so `InstallService` cannot obtain one at completion;
* the only other source is the manifest ids, which are a depot identity. Deriving a build from them (by
  matching against current app info) is the inference this project rules out, and several builds can share
  manifests;
* installs made before any writer exists can never be backfilled.

Establishing it would require a writer at completion, which is the part of PR #21 deferred here
(`SteamInstallRunner::InstallApp` setting the public build from the app info that chose the depots, and
`DepotInstaller::Run` appending the member). It would be exact only under these **assumptions**, each
of which should be confirmed by the reviewer who owns the installer:

1. The depots' public manifest ids and the `public` `buildid` come from the same PICS app-info buffer,
   so they describe one published build (true of the buffer the runner parses; Steam publishes them together).
2. The plan was Steam's own: no source or provider metadata was applied (even a failed attempt should
   count as "not Steam's plan", the stricter rule PR #21 used).
3. Every selected depot was installed (no borrowed depot skipped), and the run completed.
4. The runner re-fetches app info on each run (including a resume); a resumed install is recorded for
   the app info of the run that finished, and the journal header, which lists depot and manifest ids,
   is reset when they differ. Whether files left by an earlier partial run of a different build are always rewritten
   was **not** verified in this review and is the main gap to check; this review found no code path in the installer that deletes files that
   a new manifest no longer lists.
5. The record is the one this run wrote, in a folder this run owned.

**Gaps that remain even then:** no verification of the files afterwards, an edit-able plain-text claim,
and builds that share content (section 5). The recommendation is therefore to keep "installed build"
**unknown** (as `75b959b` does with "Installed build not compared"), to treat the parser and the
read-only field in this PR as a prepared, reviewed format only, and to take the writer as a separate
installer-owner review, with no polling or network path, if a user-facing need appears. Alternatives
that do not touch the installer do not exist without inference.

## 7. Tests

All synthetic: no network, credentials, provider data or content.

| Test | Covers |
| --- | --- |
| `tests/sls_game_version_observation_test.cpp` (027) | comparison helper, reasons, Steam branch adapter |
| `tests/installed_build_test.cpp` | round trip, old record, old-reader compatibility (verbatim `RecordedBytes`), app/branch/store mismatch, malformed JSON, duplicates, escapes, numbers, whitespace/BOM/NUL, nested members, size and depth boundaries, zero build id, regular-file-only reading (FIFO, `/dev/null`, `/dev/zero`, symlinks on POSIX) |
| `tests/install_service_test.cpp` (`InstalledBuildIsReadFromTheRecord`) | `InstalledGame::build` read at start; old, other-app, store-less, zero-id records absent while `install_bytes` is unchanged; a finished install shows none until restart; reading starts no install |
| `tests/app_details_test.cpp`, `tests/homebrew_live_model_test.cpp` | owned by `75b959b`; not modified here |

`installed_build` is registered in `cmake/SteamBackend.cmake` next to `sls_native_install_runner`; the
Windows workflow lists its cases explicitly and was not edited.
