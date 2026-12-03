#include "sls/provider_preferences.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

namespace {

namespace fs = std::filesystem;
using playden::sls::kDefaultProviders;
using playden::sls::LoadSelection;
using playden::sls::ProviderSelection;
using playden::sls::SaveSelection;

int failures = 0;

void Check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << "\n";
    ++failures;
  }
}

class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    std::error_code ec;
    const auto root = fs::temp_directory_path(ec);
    if (ec) {
      Check(false, "resolves the process temporary directory");
      return;
    }
    static std::atomic<std::uint64_t> sequence{0};
    const auto tid = std::hash<std::thread::id>{}(std::this_thread::get_id());
    for (int attempt = 0; attempt < 128; ++attempt) {
      const auto stamp = static_cast<std::uint64_t>(
          std::chrono::steady_clock::now().time_since_epoch().count());
      const auto n = sequence.fetch_add(1, std::memory_order_relaxed);
      auto candidate = root / ("sls-provider-preferences-" + std::to_string(stamp) +
                               "-" + std::to_string(tid) + "-" + std::to_string(n));
      if (fs::create_directory(candidate, ec) && !ec) {
        path_ = std::move(candidate);
        break;
      }
    }
    Check(!path_.empty(), "creates a unique portable temporary test directory");
  }

  TemporaryDirectory(const TemporaryDirectory&) = delete;
  TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
  TemporaryDirectory(TemporaryDirectory&& other) noexcept : path_(std::move(other.path_)) {
    other.path_.clear();
  }
  TemporaryDirectory& operator=(TemporaryDirectory&& other) noexcept {
    if (this != &other) {
      Reset();
      path_ = std::move(other.path_);
      other.path_.clear();
    }
    return *this;
  }

  ~TemporaryDirectory() { Reset(); }

  const fs::path& path() const { return path_; }

  fs::path file(std::string_view name) const { return path_ / std::string(name); }

 private:
  void Reset() {
    if (path_.empty()) {
      return;
    }
    std::error_code ec;
    fs::remove_all(path_, ec);
    path_.clear();
  }

  fs::path path_;
};

// Append a suffix natively (wchar-safe on Windows). Do not build a new path
// from a narrow encoding of path.native().
fs::path WithNativeSuffix(fs::path path, const char* suffix) {
  path += suffix;
  return path;
}

void WriteBytes(const fs::path& path, std::string_view bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  out.flush();
  Check(out.good(), "writes fixture bytes");
}

std::string ReadBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool AllEnabled(const ProviderSelection& selection) {
  for (std::size_t i = 0; i < kDefaultProviders.size(); ++i) {
    if (!selection.enabled(i)) return false;
  }
  return true;
}

bool FileLooksNonSecret(std::string_view text) {
  const std::string_view forbidden[] = {
      "http", "https", "api_key", "moapikey", "token", "secret", "password",
      "credential", "authorization", "bearer", "/", "\\", " ", "=", ":"};
  for (const auto token : forbidden) {
    if (text.find(token) != std::string_view::npos) return false;
  }
  for (unsigned char byte : text) {
    const bool ok = (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') ||
                    byte == '-' || byte == ',' || byte == '\n';
    if (!ok) return false;
  }
  return true;
}

bool SameEnabled(const ProviderSelection& a, const ProviderSelection& b) {
  if (a.disabled_csv() != b.disabled_csv()) return false;
  for (std::size_t i = 0; i < kDefaultProviders.size(); ++i) {
    if (a.enabled(i) != b.enabled(i)) return false;
  }
  return true;
}

void DisableEnableRoundTrip() {
  TemporaryDirectory directory;
  const auto path = directory.file("selection.txt");

  ProviderSelection original;
  Check(AllEnabled(original) && original.disabled_csv().empty(),
        "fresh selection enables every bundled provider");
  Check(original.toggle(0) && original.toggle(4) &&
            original.disabled_csv() == "morrenus,ryuu" && !original.enabled(0) &&
            original.enabled(1) && original.enabled(2) && original.enabled(3) &&
            !original.enabled(4),
        "disabling two providers serializes deterministically");
  Check(SaveSelection(path, original), "disable selection saves");

  ProviderSelection restored;
  Check(LoadSelection(path, &restored) && SameEnabled(restored, original),
        "disabled selection survives a restart");
  Check(FileLooksNonSecret(ReadBytes(path)) && ReadBytes(path) == "morrenus,ryuu\n",
        "saved selection is a canonical non-secret csv");

  Check(restored.toggle(0) && restored.enabled(0) && !restored.enabled(4),
        "re-enabling one provider leaves the other disabled");
  Check(SaveSelection(path, restored), "partial re-enable saves");
  ProviderSelection after_one;
  Check(LoadSelection(path, &after_one) && after_one.disabled_csv() == "morrenus" &&
            after_one.enabled(0) && !after_one.enabled(4),
        "partial re-enable survives a restart");

  Check(after_one.toggle(4) && AllEnabled(after_one) && after_one.disabled_csv().empty(),
        "re-enabling the last provider restores defaults in memory");
  Check(SaveSelection(path, after_one), "fully enabled selection saves");
  ProviderSelection defaults;
  Check(LoadSelection(path, &defaults) && AllEnabled(defaults) &&
            ReadBytes(path) == "\n",
        "clearing every disable restores the default enabled set on disk");
}

void DefaultRestoration() {
  TemporaryDirectory directory;
  const auto missing = directory.file("missing.txt");

  ProviderSelection defaults;
  Check(!LoadSelection(missing, &defaults) && AllEnabled(defaults),
        "a missing file leaves the default enabled set unchanged");

  ProviderSelection already_disabled;
  Check(already_disabled.toggle(1) && already_disabled.toggle(2),
        "pre-existing in-memory selection is prepared");
  const auto before = already_disabled.disabled_csv();
  Check(!LoadSelection(missing, &already_disabled) &&
            already_disabled.disabled_csv() == before && !already_disabled.enabled(1) &&
            !already_disabled.enabled(2),
        "a missing file does not clear a live selection");

  const auto empty_line = directory.file("defaults.txt");
  WriteBytes(empty_line, "\n");
  ProviderSelection restored;
  Check(restored.toggle(3), "dirty selection before default file load");
  Check(LoadSelection(empty_line, &restored) && AllEnabled(restored) &&
            restored.disabled_csv().empty(),
        "an empty disabled list restores the default enabled set");
}

void MalformedAndUnknownEntries() {
  TemporaryDirectory directory;
  const auto path = directory.file("selection.txt");
  ProviderSelection seed;
  Check(seed.toggle(0) && seed.toggle(4) && SaveSelection(path, seed),
        "valid fixture is saved before malformed loads");
  const auto valid = ReadBytes(path);

  const char* fixtures[] = {
      "ryuu,unrecognized-source\n",
      "ryuu,,morrenus\n",
      "unknown-fixture\n",
      "ryuu,\n",
      ",ryuu\n",
      "ryuu, morrenus\n",
      "ryuu\nmorrenus\n",
      "ryuu,moapikey=fixture-secret\n",
      "https://fixtures.invalid/{appid}\n",
      "ryuu,sushi,not-a-provider\n",
      "RYUU\n",
      "ryuu;\n",
      "",
  };
  for (const char* fixture : fixtures) {
    WriteBytes(path, fixture);
    ProviderSelection loaded;
    Check(loaded.toggle(2), "selection is dirty before a malformed load");
    Check(!LoadSelection(path, &loaded) && loaded.disabled_csv() == "sushi-cdn" &&
              loaded.enabled(0) && !loaded.enabled(2),
          "malformed or unknown entries leave the live selection unchanged");
  }

  WriteBytes(path, valid);
  // Bytes after a valid first line, including a second CSV line, are rejected.
  WriteBytes(path, "morrenus,ryuu\nextra\n");
  ProviderSelection extra;
  Check(extra.toggle(3), "selection is dirty before trailing-data load");
  Check(!LoadSelection(path, &extra) && extra.disabled_csv() == "twentytwo",
        "trailing data after the preference line is rejected");

  std::string oversized(513, 'a');
  oversized[4] = ',';
  WriteBytes(path, oversized + "\n");
  ProviderSelection big;
  Check(big.toggle(1), "selection is dirty before an oversized load");
  Check(!LoadSelection(path, &big) && big.disabled_csv() == "sushi",
        "oversized preference lines are rejected");

  Check(!LoadSelection(path, nullptr), "a null output pointer is rejected");
  Check(!LoadSelection(fs::path(), &big) && big.disabled_csv() == "sushi",
        "an empty load path is rejected without mutation");
  Check(!LoadSelection(directory.path(), &big) && big.disabled_csv() == "sushi",
        "a directory is not loaded as a preference file");
}

void LegacyMigration() {
  TemporaryDirectory directory;

  struct LegacyCase {
    const char* name;
    const char* bytes;
    const char* expected_csv;
  };
  const LegacyCase cases[] = {
      {"lf", "morrenus,ryuu\n", "morrenus,ryuu"},
      {"crlf", "morrenus,ryuu\r\n", "morrenus,ryuu"},
      {"no-newline", "morrenus,ryuu", "morrenus,ryuu"},
      {"cr-only-before-eof", "morrenus,ryuu\r", "morrenus,ryuu"},
      {"unsorted", "ryuu,morrenus\n", "morrenus,ryuu"},
      {"duplicates", "ryuu,ryuu,morrenus\n", "morrenus,ryuu"},
      {"legacy-empty-lf", "\n", ""},
      {"legacy-empty-crlf", "\r\n", ""},
  };
  for (const auto& test : cases) {
    const auto path = directory.file(std::string("legacy-") + test.name + ".txt");
    WriteBytes(path, test.bytes);
    ProviderSelection loaded;
    Check(LoadSelection(path, &loaded) && loaded.disabled_csv() == test.expected_csv,
          "legacy preference bytes migrate");
    if (std::string(test.expected_csv) == "morrenus,ryuu") {
      Check(!loaded.enabled(0) && loaded.enabled(1) && !loaded.enabled(4),
            "legacy disabled ids restore the same enablement");
    } else {
      Check(AllEnabled(loaded), "legacy empty list restores defaults");
    }
    Check(SaveSelection(path, loaded) && FileLooksNonSecret(ReadBytes(path)),
          "migrated legacy preferences resave canonically");
    if (std::string(test.expected_csv).empty()) {
      Check(ReadBytes(path) == "\n", "migrated empty list is a single newline");
    } else {
      Check(ReadBytes(path) == std::string(test.expected_csv) + "\n",
            "migrated csv is sorted with a trailing newline");
    }
  }
}

void FailureToSavePreservesUnrelatedSettings() {
  TemporaryDirectory directory;
  const auto path = directory.file("selection.txt");
  const auto sibling = directory.file("badge-options.txt");
  WriteBytes(sibling, "unrelated-fixture=keep\n");

  ProviderSelection first;
  Check(first.toggle(0) && first.toggle(4) && SaveSelection(path, first),
        "initial selection saves beside unrelated settings");
  const auto original = ReadBytes(path);
  const auto sibling_original = ReadBytes(sibling);
  Check(original == "morrenus,ryuu\n" && sibling_original == "unrelated-fixture=keep\n",
        "unrelated sibling settings are left alone by a successful save");
  Check(!fs::exists(WithNativeSuffix(path, ".tmp")),
        "a successful save leaves no temporary file");

  ProviderSelection next;
  Check(next.toggle(1), "a different selection is prepared for a failed save");

  Check(!SaveSelection(fs::path(), next) && ReadBytes(path) == original &&
            ReadBytes(sibling) == sibling_original,
        "an empty save path fails and preserves existing files");

  const auto blocked_parent = directory.file("not-a-directory");
  WriteBytes(blocked_parent, "blocked");
  Check(!SaveSelection(blocked_parent / "selection.txt", next) &&
            ReadBytes(blocked_parent) == "blocked" && ReadBytes(path) == original &&
            ReadBytes(sibling) == sibling_original,
        "a non-directory parent fails without disturbing other settings");

  const auto as_directory = directory.file("dir-selection");
  fs::create_directory(as_directory);
  const auto nested = as_directory / "keep-me.txt";
  WriteBytes(nested, "nested-unrelated\n");
  Check(!SaveSelection(as_directory, next) && fs::is_directory(as_directory) &&
            ReadBytes(nested) == "nested-unrelated\n" && ReadBytes(path) == original,
        "saving over a directory fails and preserves its contents");

  const auto tmp = WithNativeSuffix(path, ".tmp");
  fs::create_directory(tmp);
  const auto tmp_nested = tmp / "keep-tmp.txt";
  WriteBytes(tmp_nested, "tmp-unrelated\n");
  Check(!SaveSelection(path, next) && ReadBytes(path) == original &&
            ReadBytes(sibling) == sibling_original && fs::is_directory(tmp) &&
            ReadBytes(tmp_nested) == "tmp-unrelated\n",
        "a blocked temporary path fails without rewriting the original or siblings");
  fs::remove_all(tmp);

  // The live in-memory selection is independent of a failed save.
  Check(next.disabled_csv() == "sushi" && ReadBytes(path) == "morrenus,ryuu\n",
        "a failed save does not publish the in-memory selection");

  Check(SaveSelection(path, next) && ReadBytes(path) == "sushi\n" &&
            ReadBytes(sibling) == sibling_original,
        "a later successful save still preserves unrelated sibling settings");
  Check(!fs::exists(tmp), "a recovered save leaves no temporary file");
  Check(!fs::exists(WithNativeSuffix(path, ".sls-den-save-bak")),
        "a successful save leaves no windows replacement backup file");
}

void InterruptedPublicationRecovery() {
  TemporaryDirectory directory;
  const std::string bak_suffix = ".sls-den-save-bak";

  {  // Backup-only state: failed restore left only the backup.
    const auto path = directory.file("backup-only.txt");
    WriteBytes(WithNativeSuffix(path, bak_suffix.c_str()), "morrenus,ryuu\n");
    ProviderSelection loaded;
    Check(LoadSelection(path, &loaded) && loaded.disabled_csv() == "morrenus,ryuu",
          "backup-only state recovers the sole valid file");
    Check(fs::exists(path) && ReadBytes(path) == "morrenus,ryuu\n",
          "backup-only recovery restores the live file");
  }
  {  // Corrupt current + valid backup: backup used, corrupt file never deleted.
    const auto path = directory.file("corrupt-current.txt");
    WriteBytes(path, "sushi,,\n");
    WriteBytes(WithNativeSuffix(path, bak_suffix.c_str()), "twentytwo\n");
    ProviderSelection loaded;
    Check(LoadSelection(path, &loaded) && loaded.disabled_csv() == "twentytwo",
          "corrupt current falls back to a valid backup");
    Check(ReadBytes(path) == "sushi,,\n" &&
              fs::exists(WithNativeSuffix(path, bak_suffix.c_str())),
          "load does not delete or overwrite files when current exists");
    ProviderSelection next;
    Check(next.toggle(1) && SaveSelection(path, next) && ReadBytes(path) == "sushi\n" &&
              !fs::exists(WithNativeSuffix(path, bak_suffix.c_str())),
          "a later save heals the corrupt file and clears the backup");
  }
  {  // Corrupt current, no backup / corrupt backup: fail, leave outputs untouched.
    const auto path = directory.file("both-bad.txt");
    WriteBytes(path, "bad,,x\n");
    WriteBytes(WithNativeSuffix(path, bak_suffix.c_str()), ",bad\n");
    ProviderSelection loaded;
    Check(loaded.toggle(0), "sentinel selection prepared");
    Check(!LoadSelection(path, &loaded) && loaded.disabled_csv() == "ryuu",
          "invalid current and invalid backup fail without touching output");
    Check(ReadBytes(path) == "bad,,x\n", "invalid files are preserved");
  }
  {  // Stale backup: valid current wins.
    const auto path = directory.file("stale.txt");
    WriteBytes(path, "ryuu\n");
    WriteBytes(WithNativeSuffix(path, bak_suffix.c_str()), "morrenus\n");
    ProviderSelection loaded;
    Check(LoadSelection(path, &loaded) && loaded.disabled_csv() == "ryuu",
          "valid current wins over a stale backup");
    ProviderSelection next;
    Check(next.toggle(3) && SaveSelection(path, next) && ReadBytes(path) == "twentytwo\n" &&
              !fs::exists(WithNativeSuffix(path, bak_suffix.c_str())),
          "successful save clears a stale backup");
  }
  {  // Interrupted publication: leftover partial .tmp is ignored and overwritten.
    const auto path = directory.file("interrupted.txt");
    WriteBytes(path, "ryuu\n");
    WriteBytes(WithNativeSuffix(path, ".tmp"), "partial,,");
    ProviderSelection loaded;
    Check(LoadSelection(path, &loaded) && loaded.disabled_csv() == "ryuu",
          "a leftover temporary file never affects loading");
    ProviderSelection next;
    Check(next.toggle(1) && SaveSelection(path, next) && ReadBytes(path) == "sushi\n" &&
              !fs::exists(WithNativeSuffix(path, ".tmp")),
          "save after interruption replaces the partial temporary file");
  }
  {  // Unicode paths including backup recovery.
    const auto path = directory.path() / "שחזור-ユニコード" / "בחירה.txt";
    fs::create_directories(path.parent_path());
    WriteBytes(WithNativeSuffix(path, bak_suffix.c_str()), "sushi\n");
    ProviderSelection loaded;
    Check(LoadSelection(path, &loaded) && loaded.disabled_csv() == "sushi" && fs::exists(path),
          "unicode path backup-only state recovers");
    ProviderSelection next;
    Check(next.toggle(0) && SaveSelection(path, next) && ReadBytes(path) == "ryuu\n",
          "unicode path replaces an existing file");
  }
  {  // Blocked temp write with backup contract present: nothing lost.
    const auto path = directory.file("blocked.txt");
    WriteBytes(path, "ryuu\n");
    const auto tmp = WithNativeSuffix(path, ".tmp");
    fs::create_directory(tmp);
    ProviderSelection next;
    Check(next.toggle(1) && !SaveSelection(path, next) && ReadBytes(path) == "ryuu\n",
          "blocked temporary write leaves the live file intact");
    fs::remove_all(tmp);
  }
}

namespace {
fs::path g_race_live;
void RaceWriteLive() { WriteBytes(g_race_live, "twentytwo\n"); }
struct FaultReset { ~FaultReset() { playden::sls::detail::Faults() = {}; } };
}  // namespace

void ExternalReviewFaults() {
  using playden::sls::detail::Faults;
  TemporaryDirectory directory;
  FaultReset reset;
  const std::string bak = ".sls-den-save-bak";

  {  // (1) failed close/sync must not publish or drop the backup.
    const auto path = directory.file("close.txt");
    WriteBytes(path, "ryuu\n");
    WriteBytes(WithNativeSuffix(path, bak.c_str()), "morrenus\n");
    ProviderSelection next;
    Check(next.toggle(1), "close fixture selection");
    Faults().fail_close = true;
    Check(!SaveSelection(path, next) && ReadBytes(path) == "ryuu\n" &&
              ReadBytes(WithNativeSuffix(path, bak.c_str())) == "morrenus\n" &&
              !fs::exists(WithNativeSuffix(path, ".tmp")),
          "failed close() fails the save, keeps live and backup, removes tmp");
    Faults() = {};
    Faults().fail_sync = true;
    Check(!SaveSelection(path, next) && ReadBytes(path) == "ryuu\n" &&
              ReadBytes(WithNativeSuffix(path, bak.c_str())) == "morrenus\n" &&
              !fs::exists(WithNativeSuffix(path, ".tmp")),
          "failed durable flush fails the save, keeps live and backup");
    Faults() = {};
  }
  {  // (2) present-but-unreadable live file must not fall back to a stale backup.
    const auto path = directory.file("unreadable.txt");
    WriteBytes(path, "ryuu\n");
    WriteBytes(WithNativeSuffix(path, bak.c_str()), "morrenus\n");
    ProviderSelection loaded;
    Check(loaded.toggle(3), "sentinel");
    Faults().unreadable = &path;
    Check(!LoadSelection(path, &loaded) && loaded.disabled_csv() == "twentytwo" &&
              ReadBytes(path) == "ryuu\n" &&
              ReadBytes(WithNativeSuffix(path, bak.c_str())) == "morrenus\n",
          "unreadable live file fails; output untouched; nothing renamed");
    Faults() = {};
  }
  {  // (4) a live file that appears during restore must never be clobbered.
    const auto path = directory.file("race.txt");
    WriteBytes(WithNativeSuffix(path, bak.c_str()), "morrenus\n");
    g_race_live = path;
    Faults().before_restore = &RaceWriteLive;
    ProviderSelection loaded;
    Check(LoadSelection(path, &loaded) && ReadBytes(path) == "twentytwo\n",
          "backup restore never replaces a live file that appeared concurrently");
    Faults() = {};
  }
}

void ParentDirectoriesAndUnicodePaths() {
  TemporaryDirectory directory;
  const auto nested = directory.path() / "prefs-יוניקוד" / "nested" / "selection.txt";
  ProviderSelection selection;
  Check(selection.toggle(3) && SaveSelection(nested, selection),
        "save creates parent directories including a unicode path");
  ProviderSelection restored;
  Check(LoadSelection(nested, &restored) && restored.disabled_csv() == "twentytwo" &&
            FileLooksNonSecret(ReadBytes(nested)),
        "unicode path preferences survive a restart without secret material");
}

void ExistingSerializationContract() {
  // Mirrors the portable serialization checks in the Windows offline host,
  // as an independent unit test with no UI, network, or credential access.
  ProviderSelection sources;
  Check(sources.toggle(0) && sources.toggle(4) &&
            sources.disabled_csv() == "morrenus,ryuu",
        "portable source preferences serialize deterministically");
  ProviderSelection restored;
  Check(restored.load_disabled_csv(sources.disabled_csv()) && !restored.enabled(0) &&
            !restored.enabled(4) && restored.enabled(1),
        "portable source preferences restore");
  Check(!restored.load_disabled_csv("ryuu,unrecognized-source") &&
            !restored.enabled(0) && !restored.enabled(4),
        "invalid source preference input does not change the saved selection");

  // In-memory validation must match disk: reject empty tokens and unknown IDs
  // without mutating the previous selection. Empty CSV enables every provider.
  // Duplicate known IDs collapse and serialize canonically.
  ProviderSelection memory;
  Check(memory.toggle(2), "in-memory selection is seeded before csv validation");
  const auto before = memory.disabled_csv();
  Check(!memory.load_disabled_csv("ryuu,") && memory.disabled_csv() == before,
        "a trailing comma is rejected in memory without mutation");
  Check(!memory.load_disabled_csv(",ryuu") && memory.disabled_csv() == before,
        "a leading comma is rejected in memory without mutation");
  Check(!memory.load_disabled_csv("ryuu,,morrenus") && memory.disabled_csv() == before,
        "repeated commas are rejected in memory without mutation");
  Check(!memory.load_disabled_csv("ryuu,unrecognized-source") &&
            memory.disabled_csv() == before,
        "an unknown id is rejected in memory without mutation");
  Check(memory.load_disabled_csv("") && AllEnabled(memory) &&
            memory.disabled_csv().empty(),
        "an empty csv enables every provider");
  Check(memory.load_disabled_csv("ryuu,ryuu,morrenus") &&
            memory.disabled_csv() == "morrenus,ryuu" && !memory.enabled(0) &&
            !memory.enabled(4),
        "duplicate known ids collapse and serialize canonically");

  TemporaryDirectory directory;
  const auto path = directory.file("sls-den-provider-preferences-ci.ini");
  Check(SaveSelection(path, sources) && LoadSelection(path, &restored) &&
            restored.disabled_csv() == sources.disabled_csv(),
        "provider source preference file round-trips");
}

}  // namespace

int main() {
  DisableEnableRoundTrip();
  DefaultRestoration();
  MalformedAndUnknownEntries();
  LegacyMigration();
  FailureToSavePreservesUnrelatedSettings();
  ParentDirectoriesAndUnicodePaths();
  InterruptedPublicationRecovery();
  ExternalReviewFaults();
  ExistingSerializationContract();

  if (failures != 0) {
    std::cerr << failures << " provider preference assertion(s) failed\n";
    return EXIT_FAILURE;
  }
  std::puts("sls_provider_preferences_test: all assertions passed");
  return EXIT_SUCCESS;
}
