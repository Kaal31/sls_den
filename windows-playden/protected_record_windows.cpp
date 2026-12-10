// Windows DPAPI implementation of ProtectedRecordStore. See header.
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "protected_record.hpp"
#include "ntfs_security.hpp"
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
#include <cstring>

namespace playden::windows {
namespace fs = std::filesystem;
namespace {
using S = ProtectedRecordStatus;

void Zeroize(void* p, std::size_t n) {
  volatile unsigned char* v = static_cast<volatile unsigned char*>(p);
  while (n--) *v++ = 0;
}
void Zeroize(std::vector<std::uint8_t>& v) {
  if (!v.empty()) Zeroize(v.data(), v.size());
  v.clear();
}

struct Handle {
  HANDLE h = INVALID_HANDLE_VALUE;
  ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};

// Owns a DPAPI-allocated output blob: zeroized and LocalFree'd on every exit
// path, including an exception thrown while copying it out (std::bad_alloc).
struct DpapiBlob {
  DATA_BLOB b{};
  DpapiBlob() = default;
  DpapiBlob(const DpapiBlob&) = delete;
  DpapiBlob& operator=(const DpapiBlob&) = delete;
  ~DpapiBlob() {
    if (b.pbData) {
      Zeroize(b.pbData, b.cbData);
      LocalFree(b.pbData);
    }
  }
};

// Key-bound entropy: a ciphertext file copied to another key name will not
// unprotect. Not a secret; defence in depth only. NTFS is case-insensitive, so
// keys that differ only in ASCII case name the same file; the entropy folds
// case so they are also the same record (no kCorrupt on a case-different Get).
std::vector<std::uint8_t> Entropy(std::string_view key) {
  static constexpr char kPrefix[] = "playden.protected-record.v1:";
  std::vector<std::uint8_t> e(kPrefix, kPrefix + sizeof(kPrefix) - 1);
  for (char c : key)
    e.push_back(static_cast<std::uint8_t>((c >= 'A' && c <= 'Z') ? c + 32 : c));
  return e;
}

DWORD Attrs(const fs::path& p) { return GetFileAttributesW(p.c_str()); }
bool Missing(DWORD attr) {
  if (attr != INVALID_FILE_ATTRIBUTES) return false;
  const DWORD e = GetLastError();
  return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

fs::path RecordPath(const fs::path& root, std::string_view key, bool temp) {
  std::wstring name(key.begin(), key.end());  // key is validated ASCII
  name += temp ? L".v1.tmp" : L".v1";
  return root / name;
}
}  // namespace

const char* ProtectedRecordStatusName(S s) {
  switch (s) {
    case S::kOk: return "ok";
    case S::kNotFound: return "not_found";
    case S::kUnsupported: return "unsupported";
    case S::kInvalidKey: return "invalid_key";
    case S::kInvalidRoot: return "invalid_root";
    case S::kInvalidPlaintext: return "invalid_plaintext";
    case S::kTooLarge: return "too_large";
    case S::kUntrustedFile: return "untrusted_file";
    case S::kCorrupt: return "corrupt";
    case S::kProtectFailed: return "protect_failed";
    case S::kIoError: return "io_error";
  }
  return "unknown";
}

ProtectedRecordStore::ProtectedRecordStore(fs::path root, ProtectedRecordHooks hooks)
    : root_(std::move(root)), hooks_(std::move(hooks)) {
  if (!hooks_.ensure_private_directory)
    hooks_.ensure_private_directory = [](const fs::path& p) {
      return EnsurePrivateDirectory(p);
    };
  if (!hooks_.is_private_file)
    hooks_.is_private_file = [](const fs::path& p) { return IsPrivateFile(p); };
  if (!hooks_.create_private_file)
    hooks_.create_private_file = [](const fs::path& p) {
      return CreatePrivateFile(p);
    };
  if (!hooks_.replace_file)
    hooks_.replace_file = [](const fs::path& from, const fs::path& to) {
      return MoveFileExW(from.c_str(), to.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    };
}

fs::path ProtectedRecordStore::DefaultRoot(std::wstring_view app_dir) {
  if (app_dir.empty()) return {};
  for (wchar_t c : app_dir)
    if (c < 0x20 || c == L'\\' || c == L'/' || c == L':' || c == L'.' ||
        c == L'<' || c == L'>' || c == L'"' || c == L'|' || c == L'?' || c == L'*')
      return {};
  if (app_dir.back() == L' ') return {};  // Win32 silently strips trailing spaces
  {
    // Reserved device names (CON, NUL, COM1..9, ...) are not directory names.
    std::string ascii;
    for (wchar_t c : app_dir) ascii.push_back(c < 0x80 ? static_cast<char>(c) : '_');
    if (IsWin32ReservedDeviceName(ascii)) return {};
  }
  wchar_t buf[MAX_PATH * 2];
  const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, ARRAYSIZE(buf));
  if (n == 0 || n >= ARRAYSIZE(buf)) return {};
  fs::path base(buf);
  if (!base.is_absolute()) return {};
  return base / std::wstring(app_dir) / L"protected-records";
}

S ProtectedRecordStore::Put(std::string_view key,
                            const std::vector<std::uint8_t>& plaintext) const {
  if (!IsValidProtectedRecordKey(key)) return S::kInvalidKey;
  if (plaintext.empty()) return S::kInvalidPlaintext;
  if (plaintext.size() > kProtectedRecordLimit) return S::kTooLarge;
  if (!root_.is_absolute()) return S::kInvalidRoot;

  // Create missing ancestors (private), outermost first.
  std::vector<fs::path> chain;
  for (fs::path p = root_; !p.empty() && p != p.root_path(); p = p.parent_path()) {
    if (Attrs(p) != INVALID_FILE_ATTRIBUTES) break;
    chain.push_back(p);
  }
  for (auto it = chain.rbegin(); it != chain.rend(); ++it)
    if (!hooks_.ensure_private_directory(*it)) return S::kInvalidRoot;
  if (!hooks_.ensure_private_directory(root_)) return S::kInvalidRoot;

  const fs::path published = RecordPath(root_, key, false);
  const fs::path temp = RecordPath(root_, key, true);

  // An existing but untrusted published file blocks overwrite.
  const DWORD pub_attr = Attrs(published);
  if (!Missing(pub_attr)) {
    if (pub_attr == INVALID_FILE_ATTRIBUTES || !hooks_.is_private_file(published))
      return S::kUntrustedFile;
  }
  // Stale temp: delete only when it is a private regular file.
  const DWORD tmp_attr = Attrs(temp);
  if (!Missing(tmp_attr)) {
    if (tmp_attr == INVALID_FILE_ATTRIBUTES || !hooks_.is_private_file(temp))
      return S::kUntrustedFile;
    if (!DeleteFileW(temp.c_str())) return S::kIoError;
  }

  // Protect.
  std::vector<std::uint8_t> entropy = Entropy(key);
  DATA_BLOB in{static_cast<DWORD>(plaintext.size()),
               const_cast<BYTE*>(plaintext.data())};
  DATA_BLOB ent{static_cast<DWORD>(entropy.size()), entropy.data()};
  DpapiBlob out;
  if (!CryptProtectData(&in, L"playden-protected-record", &ent, nullptr, nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN, &out.b) || !out.b.pbData)
    return S::kProtectFailed;
  std::vector<std::uint8_t> cipher(out.b.pbData, out.b.pbData + out.b.cbData);
  if (cipher.empty() || cipher.size() > kProtectedCiphertextLimit)
    return S::kProtectFailed;

  // Private temp is created (restricted DACL) before any bytes are written.
  if (!hooks_.create_private_file(temp)) {
    // The helper may have created the file before failing (e.g. its ACL
    // re-check). A leftover untrusted temp would block every later Put/Clear
    // for this key, so remove a plain regular file at the temp path.
    const DWORD a = Attrs(temp);
    if (!Missing(a) && a != INVALID_FILE_ATTRIBUTES &&
        !(a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
      DeleteFileW(temp.c_str());
    return S::kIoError;
  }
  S result = S::kIoError;
  {
    Handle h;
    h.h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
                      nullptr);
    bool ok = h.h != INVALID_HANDLE_VALUE;
    std::size_t done = 0;
    while (ok && done < cipher.size()) {
      DWORD w = 0;
      const DWORD chunk = static_cast<DWORD>(
          std::min<std::size_t>(cipher.size() - done, 1u << 20));
      ok = WriteFile(h.h, cipher.data() + done, chunk, &w, nullptr) && w > 0;
      done += w;
    }
    ok = ok && FlushFileBuffers(h.h);
    if (ok) {
      // A failed close of a written handle must not be published.
      const bool closed = CloseHandle(h.h) != 0;
      h.h = INVALID_HANDLE_VALUE;
      if (closed && hooks_.replace_file(temp, published)) {
        result = hooks_.is_private_file(published) ? S::kOk : S::kUntrustedFile;
      }
    }
  }
  if (result != S::kOk) DeleteFileW(temp.c_str());  // unpublished; never promoted
  return result;
}

S ProtectedRecordStore::Get(std::string_view key,
                            std::vector<std::uint8_t>* out) const {
  if (out) Zeroize(*out);
  if (!out) return S::kIoError;
  if (!IsValidProtectedRecordKey(key)) return S::kInvalidKey;
  if (!root_.is_absolute()) return S::kInvalidRoot;
  const fs::path published = RecordPath(root_, key, false);
  const DWORD attr = Attrs(published);
  if (Missing(attr)) return S::kNotFound;  // temp is never consulted
  if (attr == INVALID_FILE_ATTRIBUTES || !hooks_.is_private_file(published))
    return S::kUntrustedFile;

  std::vector<std::uint8_t> cipher;
  {
    Handle h;
    h.h = CreateFileW(published.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                      OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
                      nullptr);
    if (h.h == INVALID_HANDLE_VALUE) return S::kIoError;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h.h, &size)) return S::kIoError;
    if (size.QuadPart <= 0) return S::kCorrupt;
    if (static_cast<unsigned long long>(size.QuadPart) > kProtectedCiphertextLimit)
      return S::kTooLarge;
    cipher.resize(static_cast<std::size_t>(size.QuadPart));
    std::size_t done = 0;
    while (done < cipher.size()) {
      DWORD r = 0;
      if (!ReadFile(h.h, cipher.data() + done,
                    static_cast<DWORD>(cipher.size() - done), &r, nullptr))
        return S::kIoError;
      if (r == 0) return S::kCorrupt;  // shrank while reading
      done += r;
    }
    // Reject growth past the bounded read.
    char extra;
    DWORD r = 0;
    if (ReadFile(h.h, &extra, 1, &r, nullptr) && r != 0) return S::kTooLarge;
  }

  std::vector<std::uint8_t> entropy = Entropy(key);
  DATA_BLOB in{static_cast<DWORD>(cipher.size()), cipher.data()};
  DATA_BLOB ent{static_cast<DWORD>(entropy.size()), entropy.data()};
  DpapiBlob plain;  // zeroized + freed even if the copy-out below throws
  if (!CryptUnprotectData(&in, nullptr, &ent, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &plain.b) || !plain.b.pbData)
    return S::kCorrupt;
  if (plain.b.cbData == 0) return S::kCorrupt;
  if (plain.b.cbData > kProtectedRecordLimit) return S::kTooLarge;
  out->assign(plain.b.pbData, plain.b.pbData + plain.b.cbData);
  return S::kOk;
}

S ProtectedRecordStore::Clear(std::string_view key) const {
  if (!IsValidProtectedRecordKey(key)) return S::kInvalidKey;
  if (!root_.is_absolute()) return S::kInvalidRoot;
  const fs::path published = RecordPath(root_, key, false);
  const fs::path temp = RecordPath(root_, key, true);
  // The published record is the secret-bearing file: remove it first, so an
  // untrusted or undeletable stale temp can never leave it behind. Both are
  // always attempted; the first problem found is reported.
  S result = S::kOk;
  const DWORD attr = Attrs(published);
  if (!Missing(attr)) {
    // Never follow reparse points or delete directories.
    if (attr == INVALID_FILE_ATTRIBUTES ||
        (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
      result = S::kUntrustedFile;
    else if (!DeleteFileW(published.c_str()))
      result = S::kIoError;
  }
  const DWORD tmp_attr = Attrs(temp);
  if (!Missing(tmp_attr)) {
    S t = S::kOk;
    if (tmp_attr == INVALID_FILE_ATTRIBUTES || !hooks_.is_private_file(temp))
      t = S::kUntrustedFile;
    else if (!DeleteFileW(temp.c_str()))
      t = S::kIoError;
    if (result == S::kOk) result = t;
  }
  return result;
}

}  // namespace playden::windows
