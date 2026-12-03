#pragma once
// Bounded, reversible configuration-file fixes. Host must supply a verified
// per-game root and vetted replacement payload; no network or manifest execution.
#include <filesystem>
#include <string>
#include <functional>
#include <string_view>
#include <vector>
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
  RestoreBackupRename,
  SnapshotWriteFailure,  // partial .lua-den-applied write, then failure (disk full)
  TempWriteFailure,      // partial .lua-den-temp write, then failure (disk full)
  ReplaceRetryRename,    // second rename(temp,target) after the staging fallback fails
  RecoveryRename         // rename that moves a staged original/applied file back fails
};
// Several faults may be armed for one call; each is consumed when reached.
struct ConfigFixTestHooks {
  std::vector<ConfigFixFault> faults;
  // Restore only: runs right after the parent-directory step, to model a concurrent
  // change of the directory layout between the safety check and the rename.
  std::function<void()> after_directory_step;
};
FixResult ApplyConfigFixWithHooks(const std::filesystem::path& game_root,
                                  const std::filesystem::path& relative,
                                  std::string_view replacement,const ConfigFixTestHooks& hooks);
FixResult RestoreConfigFixWithHooks(const std::filesystem::path& game_root,
                                    const std::filesystem::path& relative,
                                    const ConfigFixTestHooks& hooks);
FixResult ApplyConfigFixWithFault(const std::filesystem::path& game_root,
                                  const std::filesystem::path& relative,
                                  std::string_view replacement,ConfigFixFault fault);
FixResult RestoreConfigFixWithFault(const std::filesystem::path& game_root,
                                    const std::filesystem::path& relative,
                                    ConfigFixFault fault);
}
}
