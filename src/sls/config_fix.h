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

// Test-only persistence faults. Production callers must leave this unset.
// Each armed fault is consumed by the next Apply or Restore that reaches it.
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
void SetPersistenceFault(ConfigFixFault fault);
}
}
