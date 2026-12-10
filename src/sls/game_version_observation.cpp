#include "sls/game_version_observation.h"

namespace playden::sls {
namespace {

bool ValidBranch(std::string_view branch) {
  if (branch.empty() || branch.size() > 64) return false;
  for (const char c : branch) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                    c == '.' || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

bool ValidBuildId(std::string_view id) {
  if (id.empty() || id.size() > kMaxBuildIdLength) return false;
  for (const char c : id)
    if (c <= 0x20 || c >= 0x7f) return false;  // control, space, DEL and non-ASCII bytes
  return true;
}

VersionComparison Unknown(VersionReason reason) { return {VersionStatus::kUnknown, reason}; }

}  // namespace

VersionComparison CompareBuilds(const BuildObservation& installed, const BuildObservation& latest) {
  if (installed.app_id == 0 || latest.app_id == 0 || !ValidBranch(installed.branch) || !ValidBranch(latest.branch))
    return Unknown(VersionReason::kInvalidIdentity);
  if (installed.app_id != latest.app_id) return Unknown(VersionReason::kAppMismatch);
  if (installed.branch != latest.branch) return Unknown(VersionReason::kBranchMismatch);
  if (installed.state == ObservationState::kUnavailable) return Unknown(VersionReason::kInstalledUnavailable);
  if (installed.state == ObservationState::kStale) return Unknown(VersionReason::kInstalledStale);
  if (latest.state == ObservationState::kUnavailable) return Unknown(VersionReason::kLatestUnavailable);
  if (latest.state == ObservationState::kStale) return Unknown(VersionReason::kLatestStale);
  if (!ValidBuildId(installed.build_id) || !ValidBuildId(latest.build_id))
    return Unknown(VersionReason::kMalformedBuildId);
  if (installed.build_id == latest.build_id) return {VersionStatus::kUnchanged, VersionReason::kBuildsEqual};
  return {VersionStatus::kChanged, VersionReason::kBuildsDiffer};
}

std::optional<std::string> BuildIdFromSteamBuildId(std::uint64_t buildid) {
  if (buildid == 0) return std::nullopt;
  return std::to_string(buildid);
}

BuildObservation LatestFromSteamBranches(std::uint32_t app_id, std::string_view branch,
                                         const std::vector<std::pair<std::string, std::uint64_t>>& branches,
                                         ObservationState freshness) {
  BuildObservation observation;
  observation.app_id = app_id;
  observation.branch = std::string(branch);
  std::optional<std::uint64_t> found;
  for (const auto& entry : branches) {
    if (entry.first != branch) continue;
    if (found && *found != entry.second) return observation;  // conflicting duplicates: unavailable
    found = entry.second;
  }
  if (!found) return observation;
  const auto id = BuildIdFromSteamBuildId(*found);
  if (!id) return observation;
  observation.build_id = *id;
  observation.state = freshness;
  return observation;
}

const char* VersionStatusName(VersionStatus status) {
  switch (status) {
    case VersionStatus::kUnknown: return "unknown";
    case VersionStatus::kUnchanged: return "unchanged";
    case VersionStatus::kChanged: return "changed";
  }
  return "unknown";
}

const char* VersionReasonName(VersionReason reason) {
  switch (reason) {
    case VersionReason::kBuildsEqual: return "buildsEqual";
    case VersionReason::kBuildsDiffer: return "buildsDiffer";
    case VersionReason::kInvalidIdentity: return "invalidIdentity";
    case VersionReason::kAppMismatch: return "appMismatch";
    case VersionReason::kBranchMismatch: return "branchMismatch";
    case VersionReason::kInstalledUnavailable: return "installedUnavailable";
    case VersionReason::kLatestUnavailable: return "latestUnavailable";
    case VersionReason::kInstalledStale: return "installedStale";
    case VersionReason::kLatestStale: return "latestStale";
    case VersionReason::kMalformedBuildId: return "malformedBuildId";
  }
  return "invalidReason";
}

}  // namespace playden::sls
