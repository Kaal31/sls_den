// The install record's optional build member, written by the existing install completion only when
// Steam's own plan chose every depot. Synthetic transport replies and empty depots: no network,
// credentials, provider data or content. The members of the record other than "build" are asserted
// byte for byte so the old record format is shown to be unchanged.
#include "installs/installed_build.h"
#include "steam/backend/depot_installer.h"
#include "steam/backend/steam_install_runner.h"
#include "steam_id.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#define CHECK(condition)                                                                   \
  do {                                                                                     \
    if (!(condition)) {                                                                    \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition);   \
      std::exit(1);                                                                        \
    }                                                                                      \
  } while (false)

using namespace playden;
using namespace playden::steam;
namespace fs = std::filesystem;

namespace {

class Sessions final : public SessionRepository {
 public:
  Result<std::optional<StoredSession>> Load() const override {
    return Result<std::optional<StoredSession>>::Success(StoredSession{1, "fixture", "fixture-refresh", "fixture-access", {}});
  }
  Result<void> Save(const StoredSession&) const override { return Result<void>::Success(); }
  Result<void> Clear() const override { return Result<void>::Success(); }
};

fs::path TempRoot(const char* name) {
  const auto root = fs::temp_directory_path() /
      (std::string("playden-record-build-") + name + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::remove_all(root);
  fs::create_directories(root);
  return root;
}

std::string Slurp(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::string text(std::istreambuf_iterator<char>(in), {});
  // The installer writes the record in text mode: Windows adds CRs, which are not part of the format.
  text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
  return text;
}

// Hooks that grant what is asked (except `skip`, a borrowed depot the account is refused) and serve empty depots.
InstallerHooks EmptyDepotHooks(std::vector<std::uint32_t> skip = {}) {
  InstallerHooks hooks;
  hooks.access = [skip](const StoredSession&, std::uint32_t, const std::vector<DepotRequest>& requests, const std::atomic<bool>&) {
    DepotAccessResult result;
    result.error = CmError::kNone;
    for (const auto& request : requests) {
      if (std::find(skip.begin(), skip.end(), request.depot_id) != skip.end()) result.skipped.push_back(request.depot_id);
      else result.grants.push_back({request.depot_id, request.manifest_gid, {}, 0});
    }
    return result;
  };
  hooks.servers = [](std::uint32_t, const std::atomic<bool>&, std::vector<ContentServer>* out) {
    *out = {{"fixture.invalid", "fixture.invalid", 1}};
    return CdnError::kNone;
  };
  hooks.manifest = [](const ContentServer&, const DepotGrant& grant, const std::atomic<bool>&, DepotManifest* out) {
    out->depot_id = grant.depot_id;
    out->gid = grant.manifest_gid;
    return InstallError::kNone;
  };
  hooks.free_bytes = [](const std::string&) { return 1ull << 40; };
  return hooks;
}

DepotInfo Depot(std::uint32_t id, std::uint64_t gid, bool borrowed = false) {
  DepotInfo depot;
  depot.id = id;
  depot.manifest_gid = gid;
  if (borrowed) depot.depot_from_app = 999;
  return depot;
}

constexpr const char* kBuild = R"(,"build":{"app_id":400,"branch":"public","build_id":"9001"})";
constexpr const char* kRecord = R"({"version":1,"app_id":400,"install_bytes":0,"files":0,"depots":[{"id":420,"manifest":"2222"},{"id":410,"manifest":"1111"}])";

InstallOutcome RunInstaller(const fs::path& root, std::optional<installs::InstalledBuild> build, std::vector<std::uint32_t> skip = {},
                            GameId game = {}, std::uint32_t app = 400) {
  Sessions sessions;
  DepotInstaller installer(EmptyDepotHooks(skip));
  InstallTarget target;
  target.app_id = app;
  target.game = game;
  target.install_root = root.generic_string();
  target.depots = {Depot(420, 2222), Depot(410, 1111, !skip.empty())};
  target.build = std::move(build);
  std::atomic<bool> cancel{false};
  const auto session = sessions.Load();
  return installer.Run(*session.value(), target, cancel);
}

void InstallerWritesTheBuildOnlyWhenGiven() {
  const installs::InstalledBuild build{400, "public", "9001"};
  {
    // Without a build the record is exactly the old format.
    const auto root = TempRoot("none");
    CHECK(RunInstaller(root, std::nullopt).error == InstallError::kNone);
    CHECK(Slurp(root / DepotInstaller::kInstallRecord) == std::string(kRecord) + "}\n");
    CHECK(!installs::ReadInstalledBuild((root / DepotInstaller::kInstallRecord).string(), 400));
    fs::remove_all(root);
  }
  {
    // With one, the same record plus the additive member; the rest is byte for byte unchanged.
    const auto root = TempRoot("given");
    CHECK(RunInstaller(root, build).error == InstallError::kNone);
    CHECK(Slurp(root / DepotInstaller::kInstallRecord) == std::string(kRecord) + kBuild + "}\n");
    const auto read = installs::ReadInstalledBuild((root / DepotInstaller::kInstallRecord).string(), 400);
    CHECK(read && read->app_id == 400 && read->branch == "public" && read->build_id == "9001");
    CHECK(!installs::ReadInstalledBuild((root / DepotInstaller::kInstallRecord).string(), 401));
    fs::remove_all(root);
  }
  {
    // A build for another app, or an invalid one, is not written.
    const auto root = TempRoot("mismatch");
    CHECK(RunInstaller(root, installs::InstalledBuild{401, "public", "9001"}).error == InstallError::kNone);
    CHECK(Slurp(root / DepotInstaller::kInstallRecord) == std::string(kRecord) + "}\n");
    fs::remove_all(root);
    const auto bad = TempRoot("invalid");
    CHECK(RunInstaller(bad, installs::InstalledBuild{400, "public", "1\"}"}).error == InstallError::kNone);
    CHECK(Slurp(bad / DepotInstaller::kInstallRecord) == std::string(kRecord) + "}\n");
    fs::remove_all(bad);
  }
  {
    // A depot the account was refused is installed without: the install is not exactly that build.
    const auto root = TempRoot("skipped");
    const auto outcome = RunInstaller(root, build, {410});
    CHECK(outcome.error == InstallError::kNone && outcome.skipped_depots == std::vector<std::uint32_t>{410});
    const auto text = Slurp(root / DepotInstaller::kInstallRecord);
    CHECK(text.find("\"build\"") == std::string::npos && text.find("\"id\":420") != std::string::npos);
    fs::remove_all(root);
  }
  {
    // Another store's game never records a Steam build.
    const auto root = TempRoot("store");
    CHECK(RunInstaller(root, build, {}, GameId::Local("0f8fad5b-d9cb-469f-a165-70867728950e")).error == InstallError::kNone);
    CHECK(Slurp(root / DepotInstaller::kInstallRecord).find("\"build\"") == std::string::npos);
    fs::remove_all(root);
  }
  {
    // A Steam game given explicitly is a Steam game.
    const auto root = TempRoot("steam");
    CHECK(RunInstaller(root, build, {}, GameId::Steam(400)).error == InstallError::kNone);
    CHECK(Slurp(root / DepotInstaller::kInstallRecord).find("\"build_id\":\"9001\"") != std::string::npos);
    fs::remove_all(root);
  }
  {
    // A failed run writes no record at all, build or not.
    const auto root = TempRoot("failed");
    Sessions sessions;
    auto hooks = EmptyDepotHooks();
    hooks.manifest = [](const ContentServer&, const DepotGrant&, const std::atomic<bool>&, DepotManifest*) { return InstallError::kRejected; };
    DepotInstaller installer(hooks);
    InstallTarget target;
    target.app_id = 400;
    target.install_root = root.generic_string();
    target.depots = {Depot(420, 2222)};
    target.build = installs::InstalledBuild{400, "public", "9001"};
    std::atomic<bool> cancel{false};
    const auto session = sessions.Load();
    CHECK(installer.Run(*session.value(), target, cancel).error != InstallError::kNone);
    CHECK(!fs::exists(root / DepotInstaller::kInstallRecord));
    fs::remove_all(root);
  }
}

class Acquisition final : public AcquisitionSource {
 public:
  std::string branches;  // the "branches" block of the synthetic app info
  AppInfoBuffers FetchAppInfo(const StoredSession&, const std::vector<std::uint32_t>& apps, const std::atomic<bool>&) override {
    CHECK(apps == std::vector<std::uint32_t>{400});
    AppInfoBuffers result;
    result.error = CmError::kNone;
    result.buffers[400] = std::string(R"VDF("appinfo" { "appid" "400" "depots" {
      "420" { "config" { "oslist" "windows" } "manifests" { "public" { "gid" "2222" "size" "100" } } }
      "410" { "config" { "oslist" "windows" } "manifests" { "public" { "gid" "1111" "size" "100" } } }
      )VDF") + branches + " } }";
    return result;
  }
  AcquisitionResult FetchAcquisitionDates(const StoredSession&, const std::atomic<bool>&) override {
    AcquisitionResult result;
    result.error = CmError::kNone;
    result.owned_apps = {400};
    result.owned_depots = {410, 420};
    return result;
  }
};

// Runs the production runner on the synthetic plan and returns the finished record's text.
std::string RunRunner(const std::string& branches, bool with_sources, bool provider_matches = false,
                      std::vector<std::uint32_t>* depots_requested = nullptr) {
  const auto root = TempRoot("runner");
  Sessions sessions;
  Acquisition acquisition;
  acquisition.branches = branches;
  auto hooks = EmptyDepotHooks();
  const auto inner = hooks.access;
  hooks.access = [&, inner](const StoredSession& s, std::uint32_t app, const std::vector<DepotRequest>& requests, const std::atomic<bool>& c) {
    if (depots_requested)
      for (const auto& request : requests) depots_requested->push_back(request.depot_id);
    return inner(s, app, requests, c);
  };
  SteamInstallRunner runner(sessions, acquisition, std::move(hooks), [&](const std::string&, std::string* data, std::string*) {
    if (!provider_matches) return false;  // the provider is out of reach: the Steam plan stands, but is not "disabled"
    *data = "addappid(410)\nsetManifestid(410, \"1111\")\naddappid(420)\nsetManifestid(420, \"2222\")\n";
    return true;
  });
  if (with_sources)
    runner.SetManifestSources([] { return std::vector<sls::Source>{{"fixture", "Fixture", "https://fixture.invalid/{appid}.lua", true}}; });
  std::atomic<bool> cancel{false};
  const auto result = runner.Install(SteamId(400), root.generic_string(), cancel, {}, {});
  CHECK(result.ok);
  const auto text = Slurp(root / DepotInstaller::kInstallRecord);
  fs::remove_all(root);
  return text;
}

void RunnerRecordsTheBuildFromSteamsOwnPlan() {
  const std::string head = kRecord;
  // The public build from the same app info that chose the depots.
  std::vector<std::uint32_t> requested;
  CHECK(RunRunner(R"("branches" { "public" { "buildid" "9001" } "beta" { "buildid" "9002" } })", false, false, &requested) ==
        head + kBuild + "}\n");
  CHECK(requested == (std::vector<std::uint32_t>{420, 410}));  // depot selection and request order are what they were
  // Nothing else about the install changes without a build: the record is the old format exactly.
  std::vector<std::uint32_t> without;
  CHECK(RunRunner("", false, false, &without) == head + "}\n");
  CHECK(without == requested);
  // Unknown or unusable build ids stay absent.
  CHECK(RunRunner(R"("branches" { "beta" { "buildid" "9002" } })", false) == head + "}\n");
  CHECK(RunRunner(R"("branches" { "public" { "buildid" "0" } })", false) == head + "}\n");
  CHECK(RunRunner(R"("branches" { "public" { "timeupdated" "5" } })", false) == head + "}\n");
  CHECK(RunRunner(R"("branches" { "Public" { "buildid" "9001" } })", false) == head + "}\n");
  // Optional source/provider metadata in play (even when it is unreachable or did not match): not Steam's own plan.
  CHECK(RunRunner(R"("branches" { "public" { "buildid" "9001" } })", true, false) == head + "}\n");
  CHECK(RunRunner(R"("branches" { "public" { "buildid" "9001" } })", true, true) == head + "}\n");
}

}  // namespace

int main() {
  InstallerWritesTheBuildOnlyWhenGiven();
  RunnerRecordsTheBuildFromSteamsOwnPlan();
  std::puts("install_record_build_test: ok");
  return 0;
}
