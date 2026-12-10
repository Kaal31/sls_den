// Offline test for the read-only build comparison helper. Synthetic opaque ids only.
#include "sls/game_version_observation.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#define CHECK(condition)                                                                      \
  do {                                                                                        \
    if (!(condition)) {                                                                       \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition);      \
      std::exit(1);                                                                           \
    }                                                                                         \
  } while (0)

using namespace playden::sls;

namespace {

constexpr std::uint32_t kApp = 4242;  // synthetic

BuildObservation Obs(std::uint32_t app, const char* branch, const char* id, ObservationState state) {
  return {app, branch, id, state};
}
BuildObservation Cur(const char* id, const char* branch = "public", std::uint32_t app = kApp) {
  return Obs(app, branch, id, ObservationState::kCurrent);
}

void Expect(const VersionComparison& got, VersionStatus status, VersionReason reason) {
  if (got.status != status || got.reason != reason) {
    std::fprintf(stderr, "got %s/%s, wanted %s/%s\n", VersionStatusName(got.status), VersionReasonName(got.reason),
                 VersionStatusName(status), VersionReasonName(reason));
    std::exit(1);
  }
}

void KnownResults() {
  Expect(CompareBuilds(Cur("1000"), Cur("1000")), VersionStatus::kUnchanged, VersionReason::kBuildsEqual);
  Expect(CompareBuilds(Cur("1000"), Cur("1001")), VersionStatus::kChanged, VersionReason::kBuildsDiffer);
  // A lower "latest" is still a change: ids are opaque and never ordered (a rollback is a change).
  Expect(CompareBuilds(Cur("1001"), Cur("1000")), VersionStatus::kChanged, VersionReason::kBuildsDiffer);
  // Opaque: byte-for-byte, so "007" and "7" differ and case matters.
  Expect(CompareBuilds(Cur("007"), Cur("7")), VersionStatus::kChanged, VersionReason::kBuildsDiffer);
  Expect(CompareBuilds(Cur("abcDEF"), Cur("abcdef")), VersionStatus::kChanged, VersionReason::kBuildsDiffer);
  Expect(CompareBuilds(Cur("opaque-id_1.2"), Cur("opaque-id_1.2")), VersionStatus::kUnchanged, VersionReason::kBuildsEqual);
  // Non-public branches are fine when both sides name the same one.
  Expect(CompareBuilds(Cur("5", "beta-1"), Cur("6", "beta-1")), VersionStatus::kChanged, VersionReason::kBuildsDiffer);
  // A 64-character id is accepted, 65 is not.
  const std::string longest(kMaxBuildIdLength, '9');
  Expect(CompareBuilds(Cur(longest.c_str()), Cur(longest.c_str())), VersionStatus::kUnchanged, VersionReason::kBuildsEqual);
  const std::string too_long(kMaxBuildIdLength + 1, '9');
  Expect(CompareBuilds(Cur(too_long.c_str()), Cur(too_long.c_str())), VersionStatus::kUnknown, VersionReason::kMalformedBuildId);
}

void MismatchedIdentitiesAreNotChanges() {
  Expect(CompareBuilds(Cur("1", "public", 1), Cur("2", "public", 2)), VersionStatus::kUnknown, VersionReason::kAppMismatch);
  Expect(CompareBuilds(Cur("1", "public"), Cur("2", "beta")), VersionStatus::kUnknown, VersionReason::kBranchMismatch);
  // Same id, different branch is still a mismatch, not "unchanged".
  Expect(CompareBuilds(Cur("1", "public"), Cur("1", "beta")), VersionStatus::kUnknown, VersionReason::kBranchMismatch);
  // Branch names are exact, case sensitive.
  Expect(CompareBuilds(Cur("1", "public"), Cur("2", "Public")), VersionStatus::kUnknown, VersionReason::kBranchMismatch);
  // Identity problems win over everything else, including unavailable data.
  Expect(CompareBuilds(Obs(0, "public", "1", ObservationState::kCurrent), Cur("1")), VersionStatus::kUnknown,
         VersionReason::kInvalidIdentity);
  Expect(CompareBuilds(Cur("1"), Obs(kApp, "", "1", ObservationState::kCurrent)), VersionStatus::kUnknown,
         VersionReason::kInvalidIdentity);
  Expect(CompareBuilds(Cur("1", "pub lic"), Cur("1", "pub lic")), VersionStatus::kUnknown, VersionReason::kInvalidIdentity);
  Expect(CompareBuilds(Cur("1", std::string(65, 'a').c_str()), Cur("1", std::string(65, 'a').c_str())),
         VersionStatus::kUnknown, VersionReason::kInvalidIdentity);
  Expect(CompareBuilds(Obs(1, "public", "", ObservationState::kUnavailable), Obs(2, "public", "", ObservationState::kUnavailable)),
         VersionStatus::kUnknown, VersionReason::kAppMismatch);
}

void UnavailableAndStaleAreNotChanges() {
  const auto none = Obs(kApp, "public", "", ObservationState::kUnavailable);
  Expect(CompareBuilds(none, Cur("1")), VersionStatus::kUnknown, VersionReason::kInstalledUnavailable);
  Expect(CompareBuilds(Cur("1"), none), VersionStatus::kUnknown, VersionReason::kLatestUnavailable);
  Expect(CompareBuilds(none, none), VersionStatus::kUnknown, VersionReason::kInstalledUnavailable);
  // Unavailable wins even if an id string is present: state is the caller's verdict.
  Expect(CompareBuilds(Obs(kApp, "public", "1", ObservationState::kUnavailable), Cur("2")), VersionStatus::kUnknown,
         VersionReason::kInstalledUnavailable);
  const auto stale = [](const char* id) { return Obs(kApp, "public", id, ObservationState::kStale); };
  // Stale never produces unchanged or changed, whether the ids match or not.
  Expect(CompareBuilds(Cur("1"), stale("2")), VersionStatus::kUnknown, VersionReason::kLatestStale);
  Expect(CompareBuilds(Cur("1"), stale("1")), VersionStatus::kUnknown, VersionReason::kLatestStale);
  Expect(CompareBuilds(stale("1"), Cur("2")), VersionStatus::kUnknown, VersionReason::kInstalledStale);
  Expect(CompareBuilds(stale("1"), stale("1")), VersionStatus::kUnknown, VersionReason::kInstalledStale);
  Expect(CompareBuilds(stale("1"), none), VersionStatus::kUnknown, VersionReason::kInstalledStale);
  Expect(CompareBuilds(Cur("1"), none), VersionStatus::kUnknown, VersionReason::kLatestUnavailable);
}

void MalformedIdsAreNotChanges() {
  Expect(CompareBuilds(Cur(""), Cur("1")), VersionStatus::kUnknown, VersionReason::kMalformedBuildId);
  Expect(CompareBuilds(Cur("1"), Cur("")), VersionStatus::kUnknown, VersionReason::kMalformedBuildId);
  Expect(CompareBuilds(Cur(""), Cur("")), VersionStatus::kUnknown, VersionReason::kMalformedBuildId);
  Expect(CompareBuilds(Cur("1 2"), Cur("1 2")), VersionStatus::kUnknown, VersionReason::kMalformedBuildId);
  Expect(CompareBuilds(Cur("1\n"), Cur("1\n")), VersionStatus::kUnknown, VersionReason::kMalformedBuildId);
  Expect(CompareBuilds(Cur("\xc3\xa9"), Cur("\xc3\xa9")), VersionStatus::kUnknown, VersionReason::kMalformedBuildId);
  BuildObservation embedded_nul = Cur("1");
  embedded_nul.build_id = std::string("1\0" "2", 3);
  Expect(CompareBuilds(embedded_nul, embedded_nul), VersionStatus::kUnknown, VersionReason::kMalformedBuildId);
}

void SteamBranchAdapter() {
  const std::vector<std::pair<std::string, std::uint64_t>> branches = {{"public", 9001}, {"beta", 9002}, {"unset", 0}};
  auto latest = LatestFromSteamBranches(kApp, "public", branches, ObservationState::kCurrent);
  CHECK(latest.app_id == kApp && latest.branch == "public" && latest.build_id == "9001" &&
        latest.state == ObservationState::kCurrent);
  latest = LatestFromSteamBranches(kApp, "beta", branches, ObservationState::kStale);
  CHECK(latest.build_id == "9002" && latest.state == ObservationState::kStale);
  // buildid 0 is Steam appinfo's "absent": unavailable, never a comparable id.
  latest = LatestFromSteamBranches(kApp, "unset", branches, ObservationState::kCurrent);
  CHECK(latest.state == ObservationState::kUnavailable && latest.build_id.empty());
  // A branch that is not listed, and an empty list.
  latest = LatestFromSteamBranches(kApp, "missing", branches, ObservationState::kCurrent);
  CHECK(latest.state == ObservationState::kUnavailable && latest.build_id.empty() && latest.branch == "missing");
  latest = LatestFromSteamBranches(kApp, "public", {}, ObservationState::kCurrent);
  CHECK(latest.state == ObservationState::kUnavailable);
  // Branch lookup is exact.
  latest = LatestFromSteamBranches(kApp, "Public", branches, ObservationState::kCurrent);
  CHECK(latest.state == ObservationState::kUnavailable);
  // Conflicting duplicates are unavailable; identical duplicates are fine.
  latest = LatestFromSteamBranches(kApp, "public", {{"public", 1}, {"public", 2}}, ObservationState::kCurrent);
  CHECK(latest.state == ObservationState::kUnavailable);
  latest = LatestFromSteamBranches(kApp, "public", {{"public", 7}, {"public", 7}}, ObservationState::kCurrent);
  CHECK(latest.state == ObservationState::kCurrent && latest.build_id == "7");
  CHECK(!BuildIdFromSteamBuildId(0));
  CHECK(BuildIdFromSteamBuildId(18446744073709551615ull) == std::string("18446744073709551615"));

  // End to end with today's native data: nothing is recorded for the installed side, so the
  // answer is unknown with installedUnavailable even when the latest build is known.
  const auto installed = Obs(kApp, "public", "", ObservationState::kUnavailable);
  Expect(CompareBuilds(installed, LatestFromSteamBranches(kApp, "public", branches, ObservationState::kCurrent)),
         VersionStatus::kUnknown, VersionReason::kInstalledUnavailable);
  // Once the native contract records an installed id, it compares.
  const BuildObservation recorded = Obs(kApp, "public", "9000", ObservationState::kCurrent);
  Expect(CompareBuilds(recorded, LatestFromSteamBranches(kApp, "public", branches, ObservationState::kCurrent)),
         VersionStatus::kChanged, VersionReason::kBuildsDiffer);
  Expect(CompareBuilds(Obs(kApp, "public", "9001", ObservationState::kCurrent),
                       LatestFromSteamBranches(kApp, "public", branches, ObservationState::kCurrent)),
         VersionStatus::kUnchanged, VersionReason::kBuildsEqual);
  // Installed from another branch than the one watched: mismatch, not a change.
  Expect(CompareBuilds(Obs(kApp, "beta", "9002", ObservationState::kCurrent),
                       LatestFromSteamBranches(kApp, "public", branches, ObservationState::kCurrent)),
         VersionStatus::kUnknown, VersionReason::kBranchMismatch);
}

void Names() {
  CHECK(std::string(VersionStatusName(VersionStatus::kUnknown)) == "unknown");
  CHECK(std::string(VersionStatusName(VersionStatus::kUnchanged)) == "unchanged");
  CHECK(std::string(VersionStatusName(VersionStatus::kChanged)) == "changed");
  const VersionReason all[] = {VersionReason::kBuildsEqual, VersionReason::kBuildsDiffer, VersionReason::kInvalidIdentity,
                               VersionReason::kAppMismatch, VersionReason::kBranchMismatch,
                               VersionReason::kInstalledUnavailable, VersionReason::kLatestUnavailable,
                               VersionReason::kInstalledStale, VersionReason::kLatestStale, VersionReason::kMalformedBuildId};
  for (std::size_t i = 0; i < sizeof(all) / sizeof(all[0]); ++i)
    for (std::size_t j = i + 1; j < sizeof(all) / sizeof(all[0]); ++j)
      CHECK(std::string(VersionReasonName(all[i])) != VersionReasonName(all[j]));
  CHECK(std::string(VersionReasonName(static_cast<VersionReason>(99))) == "invalidReason");
  // The status and reason pairing is closed: only the two known reasons go with known statuses.
  const BuildObservation a = Cur("1"), b = Cur("2");
  const auto result = CompareBuilds(a, b);
  CHECK(result.status == VersionStatus::kChanged && result.reason == VersionReason::kBuildsDiffer);
}

}  // namespace

int main() {
  KnownResults();
  MismatchedIdentitiesAreNotChanges();
  UnavailableAndStaleAreNotChanges();
  MalformedIdsAreNotChanges();
  SteamBranchAdapter();
  Names();
  std::puts("sls_game_version_observation_test: ok");
  return 0;
}
