// Offline tests for the optional installed-build member of the install record. Synthetic records only.
#include "installs/installed_build.h"

#include <charconv>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#define CHECK(condition)                                                                   \
  do {                                                                                     \
    if (!(condition)) {                                                                    \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition);   \
      std::exit(1);                                                                        \
    }                                                                                      \
  } while (false)

using namespace playden::installs;

namespace {

// The old reader, copied verbatim from install_service.cpp's RecordedBytes (minus the file): it finds
// "install_bytes": by name in the first 4096 bytes. Used to show a record with a build still reads.
std::uint64_t OldReader(std::string_view record) {
  char text[4096] = {};
  const auto read = record.copy(text, sizeof(text) - 1);
  const std::string_view view(text, read);
  const auto key = view.find("\"install_bytes\":");
  if (key == std::string_view::npos) return 0;
  const char* begin = view.data() + key + std::strlen("\"install_bytes\":");
  std::uint64_t value = 0;
  std::from_chars(begin, view.data() + view.size(), value);
  return value;
}

const std::string kOld = R"({"version":1,"app_id":400,"install_bytes":4096,"files":3,"depots":[{"id":420,"manifest":"2222"},{"id":410,"manifest":"1111"}]})" "\n";
const std::string kNew = R"({"version":1,"app_id":400,"install_bytes":4096,"files":3,"depots":[{"id":420,"manifest":"2222"},{"id":410,"manifest":"1111"}],"build":{"app_id":400,"branch":"public","build_id":"9001"}})" "\n";

void Roundtrip() {
  const InstalledBuild build{400, "public", "9001"};
  CHECK(ValidInstalledBuild(build));
  CHECK(SerializeInstalledBuild(build) == R"("build":{"app_id":400,"branch":"public","build_id":"9001"})");
  const auto parsed = ParseInstalledBuild(kNew, 400);
  CHECK(parsed && parsed->app_id == 400 && parsed->branch == "public" && parsed->build_id == "9001");
  CHECK(SerializeInstalledBuild(*parsed) == SerializeInstalledBuild(build));
  // Whitespace and member order do not matter; opaque ids beyond decimal are kept as written.
  const auto spaced = ParseInstalledBuild(
      " {\"build\" : { \"build_id\":\"7a-b_c.d\", \"branch\":\"beta-1\", \"app_id\":400 }, \"app_id\" : 400 }\n", 400);
  CHECK(spaced && spaced->branch == "beta-1" && spaced->build_id == "7a-b_c.d");
  // Invalid builds serialize to nothing.
  CHECK(SerializeInstalledBuild({0, "public", "1"}).empty());
  CHECK(SerializeInstalledBuild({400, "", "1"}).empty());
  CHECK(SerializeInstalledBuild({400, "public", ""}).empty());
  CHECK(SerializeInstalledBuild({400, "pub\"lic", "1"}).empty());
  CHECK(SerializeInstalledBuild({400, "public", "1 2"}).empty());
  CHECK(SerializeInstalledBuild({400, std::string(65, 'a'), "1"}).empty());
  CHECK(SerializeInstalledBuild({400, "public", std::string(65, '1')}).empty());
  CHECK(!SerializeInstalledBuild({400, "public", std::string(64, '1')}).empty());
}

void OldRecordsAndOldReaders() {
  // Old records have no build: unknown, not an error.
  CHECK(!ParseInstalledBuild(kOld, 400));
  CHECK(!ParseInstalledBuild(R"({"install_bytes":4096})", 400));
  CHECK(!ParseInstalledBuild("{}", 400));
  // The old reader still reads install_bytes, with the build added after the depots.
  CHECK(OldReader(kOld) == 4096 && OldReader(kNew) == 4096);
  // And with the build member first, since it only searches by name.
  CHECK(OldReader(R"({"build":{"app_id":400,"branch":"public","build_id":"9001"},"install_bytes":55})") == 55);
  // The only byte-level difference between the formats is the appended member.
  const std::string without = kNew.substr(0, kNew.find(",\"build\""));
  CHECK(without + "}\n" == kOld);
}

void Mismatch() {
  CHECK(!ParseInstalledBuild(kNew, 401));  // another app
  CHECK(!ParseInstalledBuild(kNew, 0));
  // build.app_id differs from the record's app_id.
  CHECK(!ParseInstalledBuild(R"({"app_id":400,"build":{"app_id":401,"branch":"public","build_id":"1"}})", 400));
  // The record's own app_id differs from the one asked for, or is missing / not a plain integer.
  CHECK(!ParseInstalledBuild(R"({"app_id":401,"build":{"app_id":400,"branch":"public","build_id":"1"}})", 400));
  CHECK(!ParseInstalledBuild(R"({"build":{"app_id":400,"branch":"public","build_id":"1"}})", 400));
  CHECK(!ParseInstalledBuild(R"({"app_id":"400","build":{"app_id":400,"branch":"public","build_id":"1"}})", 400));
  CHECK(!ParseInstalledBuild(R"({"app_id":400.0,"build":{"app_id":400,"branch":"public","build_id":"1"}})", 400));
  CHECK(!ParseInstalledBuild(R"({"app_id":0400,"build":{"app_id":400,"branch":"public","build_id":"1"}})", 400));
  CHECK(!ParseInstalledBuild(R"({"app_id":4294967696,"build":{"app_id":400,"branch":"public","build_id":"1"}})", 400));
  // Another store's record never yields a Steam build, even with matching numbers.
  CHECK(!ParseInstalledBuild(R"({"version":1,"app_id":400,"store":"local","game":"x","build":{"app_id":400,"branch":"public","build_id":"1"}})", 400));
}

void Malformed() {
  const char* bad[] = {
      "",                                                                                  // empty
      "not json",
      R"({"app_id":400,"build":{"app_id":400,"branch":"public","build_id":"1"})",         // truncated
      R"({"app_id":400,"build":{"app_id":400,"branch":"public","build_id":"1"}} x)",      // trailing text
      R"({"app_id":400,"build":null})",
      R"({"app_id":400,"build":"public"})",
      R"({"app_id":400,"build":[]})",
      R"({"app_id":400,"build":{}})",
      R"({"app_id":400,"build":{"app_id":400,"branch":"public"}})",                       // missing build_id
      R"({"app_id":400,"build":{"app_id":400,"build_id":"1"}})",                          // missing branch
      R"({"app_id":400,"build":{"branch":"public","build_id":"1"}})",                     // missing app_id
      R"({"app_id":400,"build":{"app_id":400,"branch":"public","build_id":1}})",          // number, not string
      R"({"app_id":400,"build":{"app_id":400,"branch":7,"build_id":"1"}})",
      R"({"app_id":400,"build":{"app_id":400,"branch":"","build_id":"1"}})",
      R"({"app_id":400,"build":{"app_id":400,"branch":"public","build_id":""}})",
      R"({"app_id":400,"build":{"app_id":400,"branch":"pub lic","build_id":"1"}})",
      R"({"app_id":400,"build":{"app_id":400,"branch":"public","build_id":"1\n"}})",      // escape
      R"({"app_id":400,"build":{"app_id":400,"branch":"pub\u006cic","build_id":"1"}})",   // escape spelling a valid name
      R"({"app_id":400,"build":{"app_id":400,"branch":"public","build_id":"1","extra":1}})",  // unknown member
      R"({"app_id":400,"build":{"app_id":400,"app_id":400,"branch":"public","build_id":"1"}})",  // duplicate
      R"({"app_id":400,"build":{"app_id":400,"branch":"public","build_id":"1"},"build":{"app_id":400,"branch":"public","build_id":"2"}})",
      R"({"app_id":400,"app_id":400,"build":{"app_id":400,"branch":"public","build_id":"1"}})",
      R"({"app_id":400,"bui\u006cd":{"app_id":400,"branch":"public","build_id":"1"}})",   // escaped key
      R"({"app_id":400,"build":{"app_id":400,"branch":"public","build_id":"1"},"depots":[1,2,)",  // broken later member
      "{\"app_id\":400,\"build\":{\"app_id\":400,\"branch\":\"public\",\"build_id\":\"1\x01\"}}",  // control byte
      R"(["app_id"])",                                                                     // not an object
  };
  for (const char* record : bad) {
    if (ParseInstalledBuild(record, 400)) {
      std::fprintf(stderr, "accepted malformed record: %s\n", record);
      std::exit(1);
    }
  }
  // Too deep a nesting elsewhere in the record makes it unreadable, not a crash.
  std::string deep = R"({"app_id":400,"x":)" + std::string(40, '[') + std::string(40, ']') +
                     R"(,"build":{"app_id":400,"branch":"public","build_id":"1"}})";
  CHECK(!ParseInstalledBuild(deep, 400));
  // A record over the size cap has no readable build.
  std::string big = R"({"app_id":400,"pad":")" + std::string(kMaxInstallRecordBytes, 'a') +
                    R"(","build":{"app_id":400,"branch":"public","build_id":"1"}})";
  CHECK(!ParseInstalledBuild(big, 400));
  // Other well-formed members, including strings with escapes and nested values, are skipped.
  const auto ok = ParseInstalledBuild(
      R"({"app_id":400,"note":"a \"quoted\" \u00e9","n":[1,2.5e3,-0,true,false,null,{"k":[]}],"build":{"app_id":400,"branch":"public","build_id":"12"}})", 400);
  CHECK(ok && ok->build_id == "12");
}

void ReadFromFile() {
  namespace fs = std::filesystem;
  const auto dir = fs::temp_directory_path() / ("playden-installed-build-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  const auto path = (dir / ".playden-install.json").string();
  CHECK(!ReadInstalledBuild(path, 400));  // no file
  std::ofstream(path, std::ios::binary) << kNew;
  const auto parsed = ReadInstalledBuild(path, 400);
  CHECK(parsed && parsed->build_id == "9001");
  CHECK(!ReadInstalledBuild(path, 7));
  std::ofstream(path, std::ios::binary | std::ios::trunc) << kOld;
  CHECK(!ReadInstalledBuild(path, 400));
  std::ofstream(path, std::ios::binary | std::ios::trunc) << "";
  CHECK(!ReadInstalledBuild(path, 400));
  std::ofstream(path, std::ios::binary | std::ios::trunc) << std::string(kMaxInstallRecordBytes + 10, ' ') << kNew;
  CHECK(!ReadInstalledBuild(path, 400));
  CHECK(!ReadInstalledBuild(dir.string(), 400));  // a directory
  fs::remove_all(dir);
}

}  // namespace

int main() {
  Roundtrip();
  OldRecordsAndOldReaders();
  Mismatch();
  Malformed();
  ReadFromFile();
  std::puts("installed_build_test: ok");
  return 0;
}
