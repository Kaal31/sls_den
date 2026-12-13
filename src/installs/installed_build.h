#pragma once
// The optional installed-build observation in a game's install record (.playden-install.json).
//
//   {"version":1,"app_id":400,"install_bytes":N,"files":N,"depots":[...],
//    "build":{"app_id":400,"branch":"public","build_id":"12345"}}
//
// `build` is additive: records without it stay valid and mean "installed build unknown", and
// readers that look for other keys by name (the install service's `install_bytes` reader) ignore
// it. It is written only for a Steam install whose depots all came from Steam's own plan; it is
// never inferred or backfilled. `build_id` is opaque. See docs/game-version-observation.md.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace playden::installs {

struct InstalledBuild {
  std::uint32_t app_id = 0;
  std::string branch;    // exact, case sensitive ("public")
  std::string build_id;  // opaque; compared byte for byte
};

inline constexpr std::size_t kMaxInstalledBranchLength = 64;
inline constexpr std::size_t kMaxInstalledBuildIdLength = 64;
// The most of an install record that is read for the build (a record is a few hundred bytes plus
// about 40 per depot); a larger file has no readable build.
inline constexpr std::size_t kMaxInstallRecordBytes = 64 * 1024;

namespace detail {
inline bool IsTokenChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}
inline bool IsToken(std::string_view value, std::size_t max_length) {
  if (value.empty() || value.size() > max_length) return false;
  for (const char c : value)
    if (!IsTokenChar(c)) return false;
  return true;
}
}  // namespace detail

// app_id non-zero; branch and build_id 1..64 characters of [A-Za-z0-9._-] (so they never need
// JSON escaping). Steam build ids are decimal and always fit. A build id made only of zeros is
// Steam's "no build id" (AppInfo::branches stores 0 for an absent buildid) and is never a build.
inline bool ValidInstalledBuild(const InstalledBuild& build) {
  if (build.app_id == 0 || !detail::IsToken(build.branch, kMaxInstalledBranchLength) ||
      !detail::IsToken(build.build_id, kMaxInstalledBuildIdLength))
    return false;
  for (const char c : build.build_id)
    if (c != '0') return true;
  return false;
}

// The record's `"build":{...}` member (no leading comma), or an empty string for an invalid build.
inline std::string SerializeInstalledBuild(const InstalledBuild& build) {
  if (!ValidInstalledBuild(build)) return {};
  return "\"build\":{\"app_id\":" + std::to_string(build.app_id) + ",\"branch\":\"" + build.branch +
         "\",\"build_id\":\"" + build.build_id + "\"}";
}

// Reads the optional build from a whole install record. `steam_app` is the Steam app the record
// belongs to. Returns nullopt ("unknown") unless the record is a well-formed JSON object for a
// Steam game (no "store" member naming another store) whose top-level "app_id" equals
// `steam_app` and which has exactly one "build" member that is an object holding exactly the
// members app_id (same number), branch and build_id (valid strings, no escapes). Missing,
// duplicated, malformed, mismatched or oversized data are all just absent. No I/O.
std::optional<InstalledBuild> ParseInstalledBuild(std::string_view record, std::uint32_t steam_app);

// Reads and parses `path` (at most kMaxInstallRecordBytes). Absent on any read problem.
std::optional<InstalledBuild> ReadInstalledBuild(const std::string& path, std::uint32_t steam_app);

}  // namespace playden::installs
