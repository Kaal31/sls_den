// Exercise the production SessionInstallRunner -> SteamInstallRunner ->
// DepotInstaller with deterministic, synthetic transport replies. No network,
// provider credentials, real Steam content, or console runtime is required.
#include "steam/backend/steam_install_runner.h"
#include "steam_id.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

using namespace playden;
using namespace playden::steam;
namespace fs = std::filesystem;

void Check(bool value, const char* reason) {
  if (!value) { std::cerr << "FAIL: " << reason << '\n'; std::exit(1); }
}

class Sessions final : public SessionRepository {
public:
  bool present = true;
  Result<std::optional<StoredSession>> Load() const override {
    if (!present) return Result<std::optional<StoredSession>>::Success(std::nullopt);
    return Result<std::optional<StoredSession>>::Success(
        StoredSession{1, "fixture", "fixture-refresh", "fixture-access", {}});
  }
  Result<void> Save(const StoredSession&) const override { return Result<void>::Success(); }
  Result<void> Clear() const override { return Result<void>::Success(); }
};

class Acquisition final : public AcquisitionSource {
public:
  CmError error = CmError::kNone;
  bool entitled = true;
  unsigned app_calls = 0, license_calls = 0;
  AppInfoBuffers FetchAppInfo(const StoredSession&, const std::vector<std::uint32_t>& apps,
                              const std::atomic<bool>&) override {
    ++app_calls;
    Check(apps == std::vector<std::uint32_t>{400}, "native runner requests selected app");
    AppInfoBuffers result;
    result.error = CmError::kNone;
    result.buffers[400] = R"VDF("appinfo" { "appid" "400" "depots" {
      "420" { "config" { "oslist" "windows" } "manifests" { "public" { "gid" "2222" "size" "100" } } }
      "410" { "config" { "oslist" "windows" } "manifests" { "public" { "gid" "1111" "size" "100" } } }
    } })VDF";
    return result;
  }
  AcquisitionResult FetchAcquisitionDates(const StoredSession&, const std::atomic<bool>&) override {
    ++license_calls;
    AcquisitionResult result;
    result.error = error;
    if (entitled && result.ok()) {
      result.owned_apps = {400};
      result.owned_depots = {410, 420};
    }
    return result;
  }
};

int main() {
  const auto base = fs::temp_directory_path() / ("sls-native-runner-" +
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(base);
  Sessions sessions;
  Acquisition acquisition;
  std::atomic<bool> cancel{false};
  unsigned source_calls = 0, access_calls = 0, server_calls = 0, manifest_calls = 0, progress_calls = 0;
  CmError access_error = CmError::kNone;
  bool outage = false, cancel_source = false;
  std::string metadata_status;
  std::vector<InstallStep> steps;
  InstallerHooks hooks;
  hooks.access = [&](const StoredSession&, std::uint32_t app,
                     const std::vector<DepotRequest>& requests, const std::atomic<bool>&) {
    ++access_calls;
    Check(app == 400 && requests.size() == 2, "native access receives complete authorized plan");
    Check(requests[0].depot_id == 420 && requests[0].manifest_gid == 2222 &&
          requests[1].depot_id == 410 && requests[1].manifest_gid == 1111,
          "native access retains Steam mounting order and GIDs");
    DepotAccessResult result;
    result.error = access_error;
    if (result.ok())
      for (const auto& r : requests) result.grants.push_back({r.depot_id, r.manifest_gid, {}, 0});
    return result;
  };
  hooks.servers = [&](std::uint32_t, const std::atomic<bool>&, std::vector<ContentServer>* servers) {
    ++server_calls;
    *servers = {{"fixture.invalid", "fixture.invalid", 1}};
    return CdnError::kNone;
  };
  hooks.manifest = [&](const ContentServer&, const DepotGrant& grant,
                       const std::atomic<bool>&, DepotManifest* out) {
    ++manifest_calls;
    out->depot_id = grant.depot_id;
    out->gid = grant.manifest_gid;
    ManifestFile empty;
    empty.path = "fixture-" + std::to_string(grant.depot_id) + ".txt";
    out->files = {empty};
    return InstallError::kNone;
  };
  hooks.chunk = [](const ContentServer&, std::uint32_t, const std::string&, std::size_t,
                   const std::atomic<bool>&, std::vector<std::uint8_t>*) {
    Check(false, "zero-byte fixture must never fetch a chunk");
    return CdnError::kNetwork;
  };
  hooks.free_bytes = [](const std::string&) { return 1ull << 40; };

  SteamInstallRunner runner(sessions, acquisition, std::move(hooks),
      [&](const std::string& url, std::string* data, std::string*) {
        ++source_calls;
        if (cancel_source) { cancel.store(true); return false; }
        if (outage || url.find("primary") != std::string::npos) return false;
        *data = "addappid(410)\nsetManifestid(410, \"1111\")\n"
                "addappid(420)\nsetManifestid(420, \"2222\")\n";
        return true;
      });
  runner.SetManifestSources([] {
    return std::vector<playden::sls::Source>{
        {"primary", "Primary", "https://primary.example.invalid/{appid}.lua", true},
        {"backup", "Backup", "https://backup.example.invalid/{appid}.lua", true},
        {"disabled", "Disabled", "https://disabled.example.invalid/{appid}.lua", false}};
  });
  runner.SetLog([&](std::uint32_t, const char* step, const char* category, const char*) {
    if (std::string(step) == "source_metadata") metadata_status = category;
  });
  auto run = [&](const char* name) {
    steps.clear();
    return runner.Install(SteamId(400), (base / name).generic_string(), cancel,
        [&](std::uint64_t, std::uint64_t, std::uint64_t) { ++progress_calls; },
        [&](InstallStep step) { steps.push_back(step); });
  };
  sessions.present = false;
  auto result = run("no-session");
  Check(result.retry_later && !result.ok && acquisition.app_calls == 0 && source_calls == 0,
        "missing session waits without provider or installer requests");
  sessions.present = true;
  acquisition.entitled = false;
  result = run("unlicensed");
  Check(!result.ok && source_calls == 0 && access_calls == 0,
        "unlicensed fixture never reaches provider or downloader");
  acquisition.entitled = true;
  access_error = CmError::kRejected;
  result = run("refused");
  Check(!result.ok && source_calls == 2 && metadata_status == "matched" &&
        access_calls == 1 && server_calls == 0 && manifest_calls == 0,
        "provider success cannot override native access refusal");
  access_error = CmError::kNetwork;
  result = run("retry");
  Check(!result.ok && result.retry_later && access_calls == 2 && server_calls == 0,
        "native network failure propagates retry state");
  access_error = CmError::kNone;
  acquisition.error = CmError::kRejected;
  const auto before = source_calls;
  result = run("retry");
  Check(!result.ok && source_calls == before && access_calls == 2,
        "retry rechecks session entitlements before provider or content access");
  acquisition.error = CmError::kNone;
  result = run("retry");
  Check(result.ok && access_calls == 3 && manifest_calls == 2 && progress_calls > 0 &&
        steps.size() == 2 && steps[0] == InstallStep::kCheckingLicenses &&
        steps[1] == InstallStep::kDownloading, "native runner completes after reauthorization");
  Check(fs::is_regular_file(base / "retry" / "fixture-420.txt") &&
        fs::is_regular_file(base / "retry" / "fixture-410.txt") &&
        fs::is_regular_file(base / "retry" / DepotInstaller::kInstallRecord),
        "native installer publishes actual fixture files and completion record");
  outage = true;
  result = run("provider-outage");
  Check(result.ok && metadata_status == "unavailable" && access_calls == 4 &&
        fs::is_regular_file(base / "provider-outage" / DepotInstaller::kInstallRecord),
        "provider outage does not block the authorized native installer");
  outage = false;
  cancel_source = true;
  result = run("cancel");
  Check(result.canceled && !result.ok && access_calls == 4 &&
        !fs::exists(base / "cancel" / DepotInstaller::kInstallRecord),
        "source cancellation stops before native content access");
  // Exercise the production authenticated metadata boundary. This uses
  // synthetic credentials and responses only, with no external requests.
  cancel.store(false);
  cancel_source = false;
  runner.SetManifestSources([] { return std::vector<sls::Source>{}; });
  unsigned credential_reads=0, credential_requests=0;
  std::string fixture_key;
  sls::ProviderSelection only_keyed;
  for (std::size_t i=0; i<4; ++i) only_keyed.toggle(i);
  runner.SetCredentialManifestSources(
      [&] { return only_keyed; },
      [&](std::string_view, std::string* out) {
        ++credential_reads;
        *out=fixture_key;
        return !out->empty();
      },
      [&](const std::atomic<bool>&) -> sls::CredentialSourceFetch {
        return [&](const std::string&, const std::string&, std::uint32_t id,
                   std::string_view credential, std::string* payload, std::string*) {
          ++credential_requests;
          Check(id==400, "authenticated transport receives requested app ID");
          if (credential != "fixture-valid") return false;
          *payload="addappid(410)\nsetManifestid(410, \"1111\")\n"
                   "addappid(420)\nsetManifestid(420, \"2222\")\n";
          return true;
        };
      });
  result=run("missing-provider-key");
  Check(result.ok && metadata_status=="unavailable" && credential_reads==1 &&
        credential_requests==0 && access_calls==5,
        "missing provider key skips transport and preserves native install");
  fixture_key="fixture-rejected";
  result=run("rejected-provider-key");
  Check(result.ok && metadata_status=="unavailable" && credential_reads==2 &&
        credential_requests==1 && access_calls==6,
        "rejected provider credential never blocks authorized Steam installation");
  fixture_key="fixture-valid";
  access_error=CmError::kRejected;
  result=run("provider-cannot-grant");
  Check(!result.ok && metadata_status=="matched" && credential_requests==2 && access_calls==7,
        "accepted provider credentials cannot override Steam content refusal");
  access_error=CmError::kNone;
  result=run("credential-success");
  Check(result.ok && metadata_status=="matched" && credential_requests==3 &&
        access_calls==8 && fs::is_regular_file(base/"credential-success"/DepotInstaller::kInstallRecord),
        "accepted provider metadata reaches actual authorized installer");
  acquisition.entitled=false;
  result=run("credential-no-license");
  Check(!result.ok && credential_requests==3 && access_calls==8,
        "unauthorized application never reaches authenticated metadata transport");
  fs::remove_all(base);
  std::cout << "PASS: native session, source fallback, entitlement checks, retry, cancellation and install record\n";
}
