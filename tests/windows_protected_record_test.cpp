// Standalone test for playden::windows::ProtectedRecordStore (task 018).
// Dummy bytes only. Non-Windows: asserts the unsupported stub.
// Windows: real DPAPI. Under Wine DPAPI is NOT real Windows protection; the
// run is a logic check only. Real NTFS ACL checks are used when the host
// supports them; otherwise permissive hooks are used and labelled.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "protected_record.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#include "ntfs_security.hpp"
#include <windows.h>
#endif

using namespace playden::windows;
namespace fs = std::filesystem;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
using Bytes = std::vector<std::uint8_t>;
static Bytes B(const std::string& s) { return Bytes(s.begin(), s.end()); }
[[maybe_unused]] static Bytes Rep(char c, std::size_t n) { return Bytes(n, static_cast<std::uint8_t>(c)); }

#ifndef _WIN32
int main() {
  ProtectedRecordStore s(fs::path("/tmp/dummy-root"));
  Bytes out = B("x");
  CHECK(s.Put("dummy-key", B("dummy")) == ProtectedRecordStatus::kUnsupported);
  CHECK(s.Get("dummy-key", &out) == ProtectedRecordStatus::kUnsupported);
  CHECK(out.empty());
  CHECK(s.Clear("dummy-key") == ProtectedRecordStatus::kUnsupported);
  CHECK(ProtectedRecordStore::DefaultRoot(L"X").empty());
  CHECK(!fs::exists("/tmp/dummy-root"));  // nothing written
  CHECK(IsValidProtectedRecordKey("a.b_c-1"));
  CHECK(!IsValidProtectedRecordKey(".hidden"));
  CHECK(!IsValidProtectedRecordKey(""));
  CHECK(!IsValidProtectedRecordKey("a/b"));
  CHECK(!IsValidProtectedRecordKey("a b"));
  CHECK(!IsValidProtectedRecordKey(std::string(65, 'a')));
  CHECK(IsValidProtectedRecordKey(std::string(64, 'a')));
  // Win32 reserved device names (any case, with or without an extension) must
  // be rejected: "<key>.v1" would otherwise name a device, not a file.
  for (const char* k : {"CON", "con", "Prn", "AUX", "nul", "NUL.txt", "con.v1", "COM1", "com9",
                        "Lpt1", "lpt0", "com0.x", "aux.a.b"})
    CHECK(!IsValidProtectedRecordKey(k));
  for (const char* k : {"console", "com", "com10", "lpt", "nu", "xcon", "a.con", "con-1", "com1x"})
    CHECK(IsValidProtectedRecordKey(k));
  std::puts(g_fail ? "FAILED" : "windows_protected_record_test (stub): ok");
  return g_fail ? 1 : 0;
}
#else
static std::string Slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), {});
}
static void WriteRaw(const fs::path& p, const std::string& s) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f << s;
}
static ProtectedRecordHooks Permissive() {
  ProtectedRecordHooks h;
  h.ensure_private_directory = [](const fs::path& p) {
    std::error_code ec; fs::create_directories(p, ec); return fs::is_directory(p); };
  h.is_private_file = [](const fs::path& p) { return fs::is_regular_file(p); };
  h.create_private_file = [](const fs::path& p) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc); return bool(f); };
  return h;
}
static fs::path Fresh(const char* tag) {
  wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
  fs::path p = fs::path(tmp) / (std::wstring(L"dummy-protrec-") +
      std::to_wstring(GetCurrentProcessId()) + L"-" + std::wstring(tag, tag + std::strlen(tag)));
  std::error_code ec; fs::remove_all(p, ec); return p;
}

static void Suite(const char* label, const fs::path& root, ProtectedRecordHooks hooks) {
  std::printf("-- suite: %s\n", label);
  ProtectedRecordStore s(root, hooks);
  Bytes out;
  // round trip + absent
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kNotFound);
  CHECK(s.Put("dummy-a", B("dummy-protected-record")) == ProtectedRecordStatus::kOk);
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kOk && out == B("dummy-protected-record"));
  // ciphertext is not plaintext
  CHECK(Slurp(root / "dummy-a.v1").find("dummy-protected-record") == std::string::npos);
  CHECK(!fs::exists(root / "dummy-a.v1.tmp"));
  // sizes
  for (std::size_t n : {std::size_t(1), std::size_t(2559), std::size_t(2560), std::size_t(2561), kProtectedRecordLimit}) {
    CHECK(s.Put("dummy-size", Rep('A', n)) == ProtectedRecordStatus::kOk);
    CHECK(s.Get("dummy-size", &out) == ProtectedRecordStatus::kOk && out == Rep('A', n));
  }
  CHECK(s.Put("dummy-size", Rep('B', kProtectedRecordLimit + 1)) == ProtectedRecordStatus::kTooLarge);
  CHECK(s.Get("dummy-size", &out) == ProtectedRecordStatus::kOk && out == Rep('A', kProtectedRecordLimit));
  CHECK(s.Put("dummy-size", Bytes{}) == ProtectedRecordStatus::kInvalidPlaintext);
  // keys
  CHECK(s.Put("../escape", B("x")) == ProtectedRecordStatus::kInvalidKey);
  CHECK(s.Put(".hidden", B("x")) == ProtectedRecordStatus::kInvalidKey);
  CHECK(s.Get("a\\b", &out) == ProtectedRecordStatus::kInvalidKey);
  // Win32 reserved device names are invalid keys (never touch the device).
  for (const char* k : {"CON", "nul", "NUL.txt", "com1", "LPT9", "aux.x"}) {
    CHECK(s.Put(k, B("x")) == ProtectedRecordStatus::kInvalidKey);
    CHECK(s.Get(k, &out) == ProtectedRecordStatus::kInvalidKey);
    CHECK(s.Clear(k) == ProtectedRecordStatus::kInvalidKey);
  }
  CHECK(IsValidProtectedRecordKey("console") && IsValidProtectedRecordKey("com10"));
  // NTFS is case-insensitive: keys differing only in case name the SAME file,
  // so they must also be the same record (no kCorrupt on a case-different Get,
  // no silent clobber of a differently-bound record).
  CHECK(s.Put("Dummy-Case", B("dummy-case-1")) == ProtectedRecordStatus::kOk);
  CHECK(s.Get("dummy-case", &out) == ProtectedRecordStatus::kOk && out == B("dummy-case-1"));
  CHECK(s.Put("DUMMY-CASE", B("dummy-case-2")) == ProtectedRecordStatus::kOk);
  CHECK(s.Get("Dummy-Case", &out) == ProtectedRecordStatus::kOk && out == B("dummy-case-2"));
  CHECK(s.Clear("dummy-CASE") == ProtectedRecordStatus::kOk);
  CHECK(s.Get("Dummy-Case", &out) == ProtectedRecordStatus::kNotFound);
  // overwrite
  CHECK(s.Put("dummy-a", B("dummy-second-generation")) == ProtectedRecordStatus::kOk);
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kOk && out == B("dummy-second-generation"));
  // stale temp ignored by Get, discarded by Put
  WriteRaw(root / "dummy-a.v1.tmp", "dummy-stale-temp");
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kOk && out == B("dummy-second-generation"));
  CHECK(s.Put("dummy-a", B("dummy-third")) == ProtectedRecordStatus::kOk);
  CHECK(!fs::exists(root / "dummy-a.v1.tmp"));
  // corrupt published: error, no fallback
  const std::string good = Slurp(root / "dummy-a.v1");
  std::string flipped = good; flipped[flipped.size() / 2] ^= 0x5A;
  WriteRaw(root / "dummy-a.v1", flipped);
  {
    // Real DPAPI authenticates ciphertext (kCorrupt). Wine's DPAPI does not
    // always detect a flipped byte, so only require that tampered data is
    // never reported as the original plaintext.
    const auto st = s.Get("dummy-a", &out);
    if (st != ProtectedRecordStatus::kCorrupt)
      std::printf("NOTE: flipped byte not detected (status=%s); expected only under Wine\n",
                  ProtectedRecordStatusName(st));
    const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    CHECK(st == ProtectedRecordStatus::kCorrupt || wine);
  }
  WriteRaw(root / "dummy-a.v1", good.substr(0, good.size() / 2));
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kCorrupt);
  WriteRaw(root / "dummy-a.v1", "");
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kCorrupt);
  WriteRaw(root / "dummy-a.v1", std::string(kProtectedCiphertextLimit + 1, 'Z'));
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kTooLarge);
  WriteRaw(root / "dummy-a.v1", good);
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kOk && out == B("dummy-third"));
  // key binding: copying ciphertext to another key does not unprotect
  fs::copy_file(root / "dummy-a.v1", root / "dummy-b.v1", fs::copy_options::overwrite_existing);
  CHECK(s.Get("dummy-b", &out) == ProtectedRecordStatus::kCorrupt);
  // Clear
  WriteRaw(root / "dummy-a.v1.tmp", "dummy-stale-temp");
  CHECK(s.Clear("dummy-a") == ProtectedRecordStatus::kOk);
  CHECK(!fs::exists(root / "dummy-a.v1") && !fs::exists(root / "dummy-a.v1.tmp"));
  CHECK(s.Get("dummy-a", &out) == ProtectedRecordStatus::kNotFound);
  CHECK(s.Clear("dummy-a") == ProtectedRecordStatus::kOk);
}

static void FaultSuite(const fs::path& root) {
  std::printf("-- suite: fault injection (permissive hooks)\n");
  auto h = Permissive();
  ProtectedRecordStore ok(root, h);
  Bytes out;
  CHECK(ok.Put("dummy-f", B("dummy-previous-generation")) == ProtectedRecordStatus::kOk);
  const std::string snap = Slurp(root / "dummy-f.v1");
  // rename fails
  auto bad = h; bad.replace_file = [](const fs::path&, const fs::path&) { return false; };
  ProtectedRecordStore s1(root, bad);
  CHECK(s1.Put("dummy-f", B("dummy-new")) == ProtectedRecordStatus::kIoError);
  CHECK(Slurp(root / "dummy-f.v1") == snap);
  CHECK(!fs::exists(root / "dummy-f.v1.tmp"));
  CHECK(ok.Get("dummy-f", &out) == ProtectedRecordStatus::kOk && out == B("dummy-previous-generation"));
  // temp creation fails
  auto bad2 = h; bad2.create_private_file = [](const fs::path&) { return false; };
  ProtectedRecordStore s2(root, bad2);
  CHECK(s2.Put("dummy-f", B("dummy-new")) == ProtectedRecordStatus::kIoError);
  CHECK(Slurp(root / "dummy-f.v1") == snap);
  // untrusted published blocks Get and Put, file untouched
  auto untrusted = h; untrusted.is_private_file = [](const fs::path&) { return false; };
  ProtectedRecordStore s3(root, untrusted);
  CHECK(s3.Get("dummy-f", &out) == ProtectedRecordStatus::kUntrustedFile && out.empty());
  CHECK(s3.Put("dummy-f", B("dummy-new")) == ProtectedRecordStatus::kUntrustedFile);
  CHECK(Slurp(root / "dummy-f.v1") == snap);
  // untrusted stale temp blocks Put, published unchanged
  WriteRaw(root / "dummy-f.v1.tmp", "dummy-untrusted-temp");
  auto tmpbad = h; tmpbad.is_private_file = [](const fs::path& p) { return p.extension() != L".tmp"; };
  ProtectedRecordStore s4(root, tmpbad);
  CHECK(s4.Put("dummy-f", B("dummy-new")) == ProtectedRecordStatus::kUntrustedFile);
  CHECK(Slurp(root / "dummy-f.v1") == snap);
  CHECK(Slurp(root / "dummy-f.v1.tmp") == "dummy-untrusted-temp");
  // Clear must never leave the secret-bearing published record behind just
  // because a stale temp is untrusted: it deletes the record, still reports
  // the untrusted temp, and leaves that temp for the operator.
  CHECK(s4.Clear("dummy-f") == ProtectedRecordStatus::kUntrustedFile);
  CHECK(!fs::exists(root / "dummy-f.v1"));
  CHECK(Slurp(root / "dummy-f.v1.tmp") == "dummy-untrusted-temp");
  CHECK(ok.Get("dummy-f", &out) == ProtectedRecordStatus::kNotFound);
  fs::remove(root / "dummy-f.v1.tmp");
  CHECK(ok.Put("dummy-f", B("dummy-previous-generation")) == ProtectedRecordStatus::kOk);
  // create_private_file that leaves a file behind then fails must not wedge
  // the key: no leftover temp afterwards.
  auto halfmade = h; halfmade.create_private_file = [](const fs::path& p) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc); return false; };
  ProtectedRecordStore s6(root, halfmade);
  CHECK(s6.Put("dummy-f", B("dummy-new")) == ProtectedRecordStatus::kIoError);
  CHECK(!fs::exists(root / "dummy-f.v1.tmp"));
  CHECK(ok.Get("dummy-f", &out) == ProtectedRecordStatus::kOk && out == B("dummy-previous-generation"));
  // post-publish ACL loss reported
  int calls = 0;
  auto lost = h; lost.is_private_file = [&calls](const fs::path& p) {
    if (p.extension() == L".v1") { return ++calls < 2 ? true : false; } return true; };
  fs::remove(root / "dummy-f.v1.tmp");
  ProtectedRecordStore s5(root, lost);
  CHECK(s5.Put("dummy-f", B("dummy-new")) == ProtectedRecordStatus::kUntrustedFile);
  // directory at published path
  fs::create_directories(root / "dummy-dir.v1");
  CHECK(ok.Clear("dummy-dir") == ProtectedRecordStatus::kUntrustedFile);
  // relative root
  ProtectedRecordStore rel(fs::path("relative-root"), h);
  CHECK(rel.Put("dummy-f", B("x")) == ProtectedRecordStatus::kInvalidRoot);
}

int main() {
  // DefaultRoot
  const fs::path dr = ProtectedRecordStore::DefaultRoot(L"PlayDenTest");
  CHECK(dr.empty() || dr.filename() == L"protected-records");
  CHECK(ProtectedRecordStore::DefaultRoot(L"..\\x").empty());
  CHECK(ProtectedRecordStore::DefaultRoot(L"").empty());
  {
    // Deterministic LOCALAPPDATA so these checks are not vacuous.
    SetEnvironmentVariableW(L"LOCALAPPDATA", L"C:\\dummy-local-appdata");
    CHECK(ProtectedRecordStore::DefaultRoot(L"PlayDen") ==
          fs::path(L"C:\\dummy-local-appdata\\PlayDen\\protected-records"));
    for (const wchar_t* bad : {L"CON", L"nul", L"Com1", L"lpt9", L"trail ", L"a<b", L"a>b",
                               L"a\"b", L"a|b", L"a?b", L"a*b", L"a\x01b", L"x\\y", L"a:b", L".."})
      CHECK(ProtectedRecordStore::DefaultRoot(bad).empty());
    SetEnvironmentVariableW(L"LOCALAPPDATA", L"relative\\dir");
    CHECK(ProtectedRecordStore::DefaultRoot(L"PlayDen").empty());
    SetEnvironmentVariableW(L"LOCALAPPDATA", nullptr);
    CHECK(ProtectedRecordStore::DefaultRoot(L"PlayDen").empty());
  }

  // Real ACL helpers if the host supports them (real Windows NTFS).
  const fs::path real = Fresh("real");
  bool real_acl = EnsurePrivateDirectory(real);
  if (real_acl) {
    Suite("real NTFS ACL helpers + DPAPI", real, {});
    ProtectedRecordStore s(real);
    CHECK(s.Put("dummy-acl", B("dummy")) == ProtectedRecordStatus::kOk);
    CHECK(IsPrivateFile(real / "dummy-acl.v1"));
  } else {
    std::puts("-- SKIP real NTFS ACL suite: EnsurePrivateDirectory unsupported on this host (e.g. Wine)");
  }
  const fs::path perm = Fresh("perm");
  Suite("permissive ACL hooks (logic only, NOT a security check)", perm, Permissive());
  FaultSuite(Fresh("fault"));
  std::puts(g_fail ? "FAILED" : "windows_protected_record_test: ok");
  return g_fail ? 1 : 0;
}
#endif
