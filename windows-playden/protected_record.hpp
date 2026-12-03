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
  kInvalidKey,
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

// Key: 1..64 chars of [A-Za-z0-9._-], not starting with '.'.
bool IsValidProtectedRecordKey(std::string_view key);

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
  // Missing is kOk. Removes an unpublished private temp, then the record.
  ProtectedRecordStatus Clear(std::string_view key) const;

  const std::filesystem::path& root() const { return root_; }

 private:
  std::filesystem::path root_;
  ProtectedRecordHooks hooks_;
};

const char* ProtectedRecordStatusName(ProtectedRecordStatus status);

}  // namespace playden::windows
