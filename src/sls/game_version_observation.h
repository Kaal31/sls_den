#pragma once
// Read-only game version observation: a pure comparison of two opaque build identifiers.
//
// No I/O, no clock, no network. It never acquires, selects or installs content and takes no
// part in DRM or entitlement decisions. Callers hand it two observations of the SAME app on the
// SAME branch and it says whether the build is known unchanged, known changed, or unknown (and
// why). It does not infer a version from registration or install timestamps, file names, depot,
// manifest or source identifiers, or optional provider metadata; those cannot be passed in.
// See docs/game-version-observation.md.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace playden::sls {

// Longest accepted build identifier. Steam's are decimal and far shorter.
inline constexpr std::size_t kMaxBuildIdLength = 64;

// The three statuses of the contract. Anything not provably unchanged or changed is kUnknown.
enum class VersionStatus { kUnknown, kUnchanged, kChanged };

// Why the status is what it is. kUnchanged always has kBuildsEqual and kChanged always has
// kBuildsDiffer; every other reason goes with kUnknown. The reasons keep unavailable, stale and
// mismatched data apart from a known change without adding a fourth status.
enum class VersionReason {
  kBuildsEqual,          // same app, same branch, fresh ids, identical        -> kUnchanged
  kBuildsDiffer,         // same app, same branch, fresh ids, different        -> kChanged
  kInvalidIdentity,      // an observation has app_id 0 or an empty/invalid branch name
  kAppMismatch,          // the observations are for different apps
  kBranchMismatch,       // the observations are for different branches
  kInstalledUnavailable, // no installed build identity is recorded for this install
  kLatestUnavailable,    // no current build identity for the branch is available
  kInstalledStale,       // installed observation is older than the caller trusts
  kLatestStale,          // latest observation is older than the caller trusts
  kMalformedBuildId,     // a build id is empty, too long, or not printable ASCII
};

// How much the caller trusts one observation. The helper has no clock: the caller (which owns
// the timestamp and the staleness policy) decides and passes the verdict in.
enum class ObservationState {
  kUnavailable,  // nothing was observed (never recorded, fetch failed, field absent)
  kStale,        // observed, but older than the caller's policy allows
  kCurrent,      // observed and trusted as current
};

// One observation of an app's build on one branch. `build_id` is opaque: it is compared
// byte for byte and never parsed, ordered or interpreted.
struct BuildObservation {
  std::uint32_t app_id = 0;
  std::string branch;    // exact branch name, case sensitive (Steam: "public")
  std::string build_id;  // opaque; empty when state is kUnavailable
  ObservationState state = ObservationState::kUnavailable;
};

struct VersionComparison {
  VersionStatus status = VersionStatus::kUnknown;
  VersionReason reason = VersionReason::kInstalledUnavailable;
};

// Compares what is installed with the latest build the caller knows for the same app and
// branch. Checks run in this fixed order and the first that applies decides:
//   1. identity valid (app_id != 0, branch is 1..64 chars of [A-Za-z0-9._-])   kInvalidIdentity
//   2. same app_id                                                             kAppMismatch
//   3. same branch                                                             kBranchMismatch
//   4. installed state: kUnavailable -> kInstalledUnavailable, kStale -> kInstalledStale
//   5. latest state:    kUnavailable -> kLatestUnavailable,    kStale -> kLatestStale
//   6. both build ids valid (1..kMaxBuildIdLength printable ASCII, no spaces)  kMalformedBuildId
//   7. equal -> kUnchanged/kBuildsEqual, different -> kChanged/kBuildsDiffer
// A stale or unavailable side never yields kChanged or kUnchanged, even when the ids would
// differ or match: the newer data might disagree.
VersionComparison CompareBuilds(const BuildObservation& installed, const BuildObservation& latest);

// A decimal build id from a Steam branch's `buildid` (steam::AppInfo::branches stores 0 when the
// field is absent or not a number). Returns nullopt for 0 so "no build id" is never compared.
std::optional<std::string> BuildIdFromSteamBuildId(std::uint64_t buildid);

// The latest-build observation for `branch` from steam::AppInfo::branches. The result is
// kUnavailable when the branch is absent, listed more than once with different values, or has
// buildid 0. `freshness` is the caller's verdict on the app info itself (kCurrent for app info
// fetched under the caller's freshness policy, kStale for a cached copy past it) and is ignored
// when the branch has no usable id.
BuildObservation LatestFromSteamBranches(std::uint32_t app_id, std::string_view branch,
                                         const std::vector<std::pair<std::string, std::uint64_t>>& branches,
                                         ObservationState freshness);

// Stable lower-case names for logs, diagnostics and tests ("unknown", "buildsDiffer" ...).
const char* VersionStatusName(VersionStatus status);
const char* VersionReasonName(VersionReason reason);

}  // namespace playden::sls
