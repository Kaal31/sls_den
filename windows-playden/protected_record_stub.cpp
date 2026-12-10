// Non-Windows compile-time stub for ProtectedRecordStore: every operation
// reports kUnsupported. There is deliberately no file-based fallback.
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef _WIN32
#include "protected_record.hpp"
namespace playden::windows {
ProtectedRecordStore::ProtectedRecordStore(std::filesystem::path root,
                                           ProtectedRecordHooks hooks)
    : root_(std::move(root)), hooks_(std::move(hooks)) {}
std::filesystem::path ProtectedRecordStore::DefaultRoot(std::wstring_view) {
  return {};
}
ProtectedRecordStatus ProtectedRecordStore::Put(
    std::string_view, const std::vector<std::uint8_t>&) const {
  return ProtectedRecordStatus::kUnsupported;
}
ProtectedRecordStatus ProtectedRecordStore::Get(
    std::string_view, std::vector<std::uint8_t>* out) const {
  if (out) out->clear();
  return ProtectedRecordStatus::kUnsupported;
}
ProtectedRecordStatus ProtectedRecordStore::Clear(std::string_view) const {
  return ProtectedRecordStatus::kUnsupported;
}
const char* ProtectedRecordStatusName(ProtectedRecordStatus s) {
  return s == ProtectedRecordStatus::kUnsupported ? "unsupported" : "other";
}
}  // namespace playden::windows
#endif
