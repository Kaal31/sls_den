// Generic current-user protected record store (Windows DPAPI).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Isolated helper from board task 018 / design task 017. It stores opaque
// bytes (<= 64 KiB) as one DPAPI-protected file per key under a private,
// non-roaming root. It performs no network I/O, authentication, migration or
// credential_adapter access. On non-Windows builds every operation returns
// ProtectedRecordStatus::kUnsupported (compile-time stub, no fallback store).
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace playden::windows {

enum class ProtectedRecordStatus {
  kOk,
  kNotFound,        // Get/Clear only: no published record (Clear maps to kOk).
  kUnsupported,     // Not a Windows build.
  kInvalidKey,      // bad charset/length, leading '.', or Win32 reserved device name
  kInvalidRoot,
  kInvalidPlaintext,  // empty
  kTooLarge,        // plaintext > kProtectedRecordLimit, or file/plaintext cap on read
  kUntrustedFile,   // ACL/ownership/reparse/type check failed (never auto-repaired)
  kCorrupt,         // DPAPI unprotect failed or size/shape invalid; no fallback
  kProtectFailed,
  kIoError,
};

constexpr std::size_t kProtectedRecordLimit = 64 * 1024;       // plaintext cap
constexpr std::size_t kProtectedCiphertextLimit = 80 * 1024;   // read cap
constexpr std::size_t kProtectedKeyMaxLength = 64;

// True if the part of `name` before its first '.' is a Win32 reserved device
// name (CON PRN AUX NUL COM0-9 LPT0-9, ASCII case-insensitive). Such a name
// refers to a device even with an extension ("NUL.v1"), never to a file.
inline bool IsWin32ReservedDeviceName(std::string_view name) {
  const std::string_view base = name.substr(0, name.find('.'));
  if (base.size() != 3 && base.size() != 4) return false;
  char u[4] = {};
  for (std::size_t i = 0; i < base.size(); ++i)
    u[i] = (base[i] >= 'a' && base[i] <= 'z') ? static_cast<char>(base[i] - 32) : base[i];
  const std::string_view n(u, base.size());
  if (n == "CON" || n == "PRN" || n == "AUX" || n == "NUL") return true;
  return n.size() == 4 && (n.substr(0, 3) == "COM" || n.substr(0, 3) == "LPT") &&
         n[3] >= '0' && n[3] <= '9';
}

// Key: 1..64 chars of [A-Za-z0-9._-], not starting with '.', and not a Win32
// reserved device name ("<key>.v1" would otherwise name a device, not a file).
// Defined inline so the Windows and stub builds cannot drift apart.
inline bool IsValidProtectedRecordKey(std::string_view key) {
  if (key.empty() || key.size() > kProtectedKeyMaxLength || key[0] == '.')
    return false;
  for (char c : key) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    if (!ok) return false;
  }
  return !IsWin32ReservedDeviceName(key);
}

// Seams for tests; every empty member uses the real implementation.
// Overriding these is NOT a security claim and must not be done in production.
struct ProtectedRecordHooks {
  std::function<bool(const std::filesystem::path&)> ensure_private_directory;
  std::function<bool(const std::filesystem::path&)> is_private_file;
  std::function<bool(const std::filesystem::path&)> create_private_file;
  std::function<bool(const std::filesystem::path& from,
                     const std::filesystem::path& to)> replace_file;
};

class ProtectedRecordStore {
 public:
  // root must be absolute. Records live at <root>/<key>.v1.
  explicit ProtectedRecordStore(std::filesystem::path root,
                                ProtectedRecordHooks hooks = {});

  // %LOCALAPPDATA%\<app_dir>\protected-records (non-roaming). Empty path if
  // LOCALAPPDATA is unavailable or relative, or on non-Windows builds.
  static std::filesystem::path DefaultRoot(std::wstring_view app_dir);

  ProtectedRecordStatus Put(std::string_view key,
                            const std::vector<std::uint8_t>& plaintext) const;
  // On kOk, *out holds plaintext. On kNotFound *out is cleared. Caller should
  // zeroize *out after use.
  ProtectedRecordStatus Get(std::string_view key,
                            std::vector<std::uint8_t>* out) const;
  // Missing is kOk. Removes the record first, then any stale temp; an untrusted
  // temp is reported (kUntrustedFile) but never keeps the record from removal.
  ProtectedRecordStatus Clear(std::string_view key) const;

  const std::filesystem::path& root() const { return root_; }

 private:
  std::filesystem::path root_;
  ProtectedRecordHooks hooks_;
};

const char* ProtectedRecordStatusName(ProtectedRecordStatus status);

}  // namespace playden::windows
