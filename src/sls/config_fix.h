#pragma once
// Bounded, reversible configuration-file fixes. Host must supply a verified
// per-game root and vetted replacement payload; no network or manifest execution.
#include <filesystem>
#include <string>
#include <string_view>
namespace playden::sls {
enum class FixResult { Applied, Restored, AlreadyApplied, NotApplied, UnsafePath,
                       TooLarge, Conflict, IoError };
FixResult ApplyConfigFix(const std::filesystem::path& game_root,
                         const std::filesystem::path& relative,
                         std::string_view replacement);
// Returns Applied only when the current bytes exactly match the saved fix.
FixResult InspectConfigFix(const std::filesystem::path& game_root,
                           const std::filesystem::path& relative);
FixResult RestoreConfigFix(const std::filesystem::path& game_root,
                           const std::filesystem::path& relative);

// Test-only persistence fault injection. The fault is an argument of a single
// call (no process-wide state), so it cannot leak into production calls or
// race with concurrent callers. ApplyConfigFix/RestoreConfigFix above never
// inject faults. The armed fault is consumed the first time that call reaches it.
namespace testing {
enum class ConfigFixFault {
  None,
  AfterOriginalBackup,
  AfterCreatedMarker,
  AfterAppliedSnapshot,
  AfterTempWrite,
  FirstReplaceRename,
  AllReplaceRenames,
  RestoreBackupRename
};
FixResult ApplyConfigFixWithFault(const std::filesystem::path& game_root,
                                  const std::filesystem::path& relative,
                                  std::string_view replacement,ConfigFixFault fault);
FixResult RestoreConfigFixWithFault(const std::filesystem::path& game_root,
                                    const std::filesystem::path& relative,
                                    ConfigFixFault fault);
}
}
