// Trigger Hubcap authentication validation
// CI verification
// Phase 1 final recovery validation: resume with an existing native file list.
// Exercise the production SessionInstallRunner -> SteamInstallRunner ->
// DepotInstaller with deterministic, synthetic transport replies. No network,
// provider credentials, real Steam content, or console runtime is required.
#include "steam/backend/steam_install_runner.h"
#include "steam_id.h"
#include "sls/added_game_registry.h"
#include "sls/native_source_fetch.h"
#include "steam/secret.h"

#include <algorithm>
#include <memory>
#include <atomic>
#include <cstdint>
#include <string_view>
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
  // Independent fixture responses: app discovery and account acquisition
  // are deliberately not derived from the external provider or registration.
  CmError error = CmError::kNone;
  CmError app_info_error = CmError::kNone;
  bool app_info_present = true;
  bool entitled = true;
  unsigned app_calls = 0, license_calls = 0;
  AppInfoBuffers FetchAppInfo(const StoredSession&, const std::vector<std::uint32_t>& apps,
                              const std::atomic<bool>&) override {
    ++app_calls;
    Check(apps == std::vector<std::uint32_t>{400}, "native runner requests selected app");
    AppInfoBuffers result;
    result.error = app_info_error;
    if (!result.ok() || !app_info_present) return result;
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


// Static encrypted chunks generated from our own harmless text fixtures.
// Each decrypts to a stored ZIP containing exactly 14 bytes; the SHA-1
// digests below identify those bytes. Expected concatenation is 28 bytes.
// Encrypted using the native fixture format,
// with a synthetic all-zero key. No real Steam data or provider keys.
std::vector<std::uint8_t> HexBytes(std::string_view hex) {
  auto nibble=[](char c) { return c<='9' ? c-'0' : c-'a'+10; };
  std::vector<std::uint8_t> bytes;
  for (std::size_t i=0;i+1<hex.size();i+=2)
    bytes.push_back(static_cast<std::uint8_t>((nibble(hex[i])<<4)|nibble(hex[i+1])));
  return bytes;
}
void NativeJournalRecovery(const fs::path& root) {
  const std::string first_sha="90924d12e30584a2ef9818d80c5b569ca586cf30";
  const std::string second_sha="15f827741f4e1d6e33deeb165bb531cf7ad205fb";
  const auto first_bytes=HexBytes(
      "b65d30030c88b44c975a343f93fb3c095c8c22c8d2deb6beb9910820ae51c6bb"
      "eb993494d486840a2e7fb37c6710b1ede7bef1f8947c93e31cd0643074dec38b0"
      "cac67c858716ff2c4f41f6c278c14b6afe6197df8bfe4966340e56b20c41124b"
      "5370ce6abfa8596af2c910175ea5b2062f19ef0732cf7e2b8e230f41c086e091"
      "e2c5c160fa1ec0c929c71734b73ca79");
  const auto second_bytes=HexBytes(
      "b65d30030c88b44c975a343f93fb3c09b86fcbd099bc6c835a1551788eb6b712b"
      "d75e00d32b7746b5af4612fccfc48200b6d20f8de91549bd5411c94d1dac5af3e"
      "92ac63e64c6e0f071c023e78fceb6d2b8d0f82c81cbecceaa4427468b91bec1c"
      "3925c48340eede66d6292ad87351a57641f6dc4783bf0b7d60a94402cbc354747"
      "0614c1a9bd45f9b4ede0c348755a5");
  auto chunk=[](std::string_view sha,std::uint64_t offset,std::size_t bytes) {
    ManifestChunk c;
    const auto digest=HexBytes(sha);
    std::copy(digest.begin(),digest.end(),c.sha.begin());
    c.offset=offset; c.original_size=14; c.compressed_size=static_cast<std::uint32_t>(bytes);
    return c;
  };
  ManifestFile file;
  file.path="fixture.txt";file.size=28;
  file.chunks={chunk(first_sha,0,first_bytes.size()),chunk(second_sha,14,second_bytes.size())};
  Sessions sessions;
  Acquisition acquisition;
  std::atomic<bool> cancel{false};
  std::atomic<unsigned> first_requests{0},second_requests{0};
  unsigned provider_requests=0,access_requests=0;
  bool provider_outage=false;
  auto make_runner=[&] {
    InstallerHooks hooks;
    hooks.access=[&](const StoredSession&,std::uint32_t,const std::vector<DepotRequest>& requests,
                     const std::atomic<bool>&) {
      ++access_requests;
      Check(requests.size()==2 && requests[0].depot_id==420 && requests[0].manifest_gid==2222 &&
            requests[1].depot_id==410 && requests[1].manifest_gid==1111,
            "resume uses the native authorized depot plan");
      DepotAccessResult result;result.error=CmError::kNone;
      for(const auto& r:requests)result.grants.push_back({r.depot_id,r.manifest_gid,{},0});
      return result;
    };
    hooks.servers=[](std::uint32_t,const std::atomic<bool>&,std::vector<ContentServer>* out) {
      *out={{"fixture.invalid","fixture.invalid",1}};return CdnError::kNone;
    };
    hooks.manifest=[&](const ContentServer&,const DepotGrant& grant,const std::atomic<bool>&,
                       DepotManifest* out) {
      out->depot_id=grant.depot_id;out->gid=grant.manifest_gid;
      if(grant.depot_id==420)out->files={file};
      return InstallError::kNone;
    };
    hooks.chunk=[&](const ContentServer&,std::uint32_t depot,const std::string& sha,std::size_t,
                    const std::atomic<bool>& stop,std::vector<std::uint8_t>* out) {
      if(stop.load())return CdnError::kCanceled;
      Check(depot==420,"fixture fetch uses authorized depot");
      if(sha==first_sha){++first_requests;*out=first_bytes;return CdnError::kNone;}
      if(sha==second_sha){++second_requests;*out=second_bytes;return CdnError::kNone;}
      return CdnError::kNetwork;
    };
    hooks.free_bytes=[](const std::string&){return 1ull<<40;};
    auto runner=std::make_unique<SteamInstallRunner>(sessions,acquisition,std::move(hooks),
        [&](const std::string&,std::string* data,std::string*) {
          ++provider_requests;
          if(provider_outage)return false;
          *data="addappid(410)\nsetManifestid(410, \"1111\")\n"
                "addappid(420)\nsetManifestid(420, \"2222\")\n";
          return true;
        });
    runner->SetManifestSources([] {
      return std::vector<sls::Source>{{"fixture","Fixture","https://fixture.invalid/{appid}.lua",true}};
    });
    runner->SetTuning([]{return DownloadTuning{1,256};});
    return runner;
  };
  // Interrupt only after native write+flush of the first journaled chunk.
  {
    auto runner=make_runner();
    const auto result=runner->Install(SteamId(400),root.generic_string(),cancel,
        [&](std::uint64_t done,std::uint64_t,std::uint64_t){if(done>0)cancel.store(true);},{});
    Check(result.canceled && !result.ok,"first run interrupted after progress");
  }
  const auto journal=root/DepotInstaller::kJournalDir/"journal";
  const auto record=root/DepotInstaller::kInstallRecord;
  Check(fs::is_regular_file(journal) && !fs::exists(record),
        "interrupted run retains native journal without completion record");
  Check(fs::is_regular_file(root / DepotInstaller::kFileList),
        "interrupted run retains the native file list that resume must replace");
  {
    std::ifstream in(journal,std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(in),{}};
    Check(contents.find("#v2 420:2222,410:1111")!=std::string::npos &&
          contents.find("420\t0\tfixture.txt")!=std::string::npos &&
          contents.find("420\t14\tfixture.txt")==std::string::npos,
          "journal contains only the verified first chunk and native manifest identity");
  }
  // A fresh runner must reauthorize, not trust the saved journal as a license.
  cancel.store(false);
  acquisition.entitled=false;
  {
    auto runner=make_runner();
    const auto denied=runner->Install(SteamId(400),root.generic_string(),cancel,{},{});
    Check(!denied.ok && provider_requests==1 && access_requests==1 &&
          fs::is_regular_file(journal) && !fs::exists(record),
          "restart with lost entitlement stops before metadata and native content requests");
  }
  // The metadata provider is now unavailable. A new runner must reuse the
  // native journal and fetch only the outstanding authorized chunk.
  acquisition.entitled=true;
  provider_outage=true;
  first_requests.store(0);second_requests.store(0);
  {
    auto runner=make_runner();
    std::string install_category, install_detail;
    runner->SetLog([&](std::uint32_t, const char* step, const char* category, const char* detail) {
      if (std::string(step) == "install") { install_category = category; install_detail = detail; }
    });
    const auto result=runner->Install(SteamId(400),root.generic_string(),cancel,{},{});
    if (!result.ok || provider_requests != 2 || access_requests != 2) {
      std::cerr << "RECOVERY diagnostic: failure=" << result.failure
                << " retry=" << result.retry_later << " canceled=" << result.canceled
                << " provider_requests=" << provider_requests
                << " access_requests=" << access_requests
                << " install_category=" << install_category
                << " install_detail=" << install_detail << '\n';
    }
    Check(result.ok && provider_requests==2 && access_requests==2,
          "fresh runner resumes despite metadata outage");
  }
  Check(first_requests.load()==0 && second_requests.load()==1,
        "completed chunk not downloaded again");
  Check(fs::is_regular_file(record) && !fs::exists(journal),
        "native completion record replaces recovery journal");
  std::ifstream in(root/"fixture.txt",std::ios::binary);
  const std::string contents{std::istreambuf_iterator<char>(in),{}};
  Check(contents=="fixture-first-fixture-second","resumed file matches original fixture bytes");
  std::cout<<"PASS: native journal recovery with fresh runner and unavailable metadata\n";
}

// Explicit CI-only command: the normal runner tests remain entirely synthetic.
int NativeHubcapAccountSmoke() {
  const char* value=std::getenv("HUBCAP_API");
  if(!value || !*value) {
    std::cout<<"SKIP: native Hubcap account status (credential unavailable)\n";
    return 0;
  }
  std::string key(value);
  std::atomic<bool> cancel{false};
  HttpClient http("");
  const auto account=sls::CheckHubcapAccountViaHttp(http,cancel,key);
  steam::ZeroizeSecret(key);
  if(account.status!=sls::HubcapStatus::Ready) {
    std::cerr<<"FAIL: native Hubcap account status, category="<<static_cast<int>(account.status)<<'\n';
    return 1;
  }
  const auto invalid=sls::CheckHubcapAccountViaHttp(http,cancel,"smm_"+std::string(96,'0'));
  if(invalid.status!=sls::HubcapStatus::Rejected) {
    std::cerr<<"FAIL: native Hubcap invalid credential rejection, category="<<static_cast<int>(invalid.status)<<'\n';
    return 1;
  }
  std::cout<<"PASS: native HTTPS Hubcap account status and credential rejection\n";
  return 0;
}
int main(int argc,char** argv) {
  if(argc==2 && std::string_view(argv[1])=="--hubcap-account-smoke")
    return NativeHubcapAccountSmoke();
  const auto base = fs::temp_directory_path() / ("sls-native-runner-" +
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(base);
  Sessions sessions;
  Acquisition acquisition;
  std::atomic<bool> cancel{false};
  unsigned source_calls = 0, access_calls = 0, server_calls = 0, manifest_calls = 0, progress_calls = 0;
  CmError access_error = CmError::kNone;
  CdnError server_error = CdnError::kNone;
  bool outage = false, cancel_source = false;
  const std::string complete_metadata =
      "addappid(410)\nsetManifestid(410, \"1111\")\n"
      "addappid(420)\nsetManifestid(420, \"2222\")\n";
  std::string fixture_metadata = complete_metadata;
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
    if (server_error != CdnError::kNone) return server_error;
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
        *data = fixture_metadata;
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
  // Synthetic payloads are deliberately independent of the account credential.
  // No provider endpoint is contacted by these fixture callbacks.
  std::string keyed_fixture_metadata=complete_metadata;
  bool cancel_keyed_fixture=false;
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
          if(cancel_keyed_fixture) { cancel.store(true); return false; }
          *payload=keyed_fixture_metadata;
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
  // A successful synthetic credential does not establish the integrity of
  // the returned metadata. Existing access hooks assert the original depot
  // order and manifest IDs on every invocation.
  acquisition.entitled=true;
  const auto before_keyed_access=access_calls;
  const auto before_keyed_fetch=credential_requests;
  keyed_fixture_metadata=
      "addappid(410)\nsetManifestid(410, \"9991\")\n"
      "addappid(420)\nsetManifestid(420, \"9992\")\n";
  result=run("credential-stale-manifest");
  Check(result.ok && access_calls==before_keyed_access+1 &&
        credential_requests==before_keyed_fetch+1,
        "stale synthetic manifest IDs cannot replace authorized manifest IDs");
  keyed_fixture_metadata=complete_metadata+
      "addappid(999)\nsetManifestid(999, \"9999\")\n";
  result=run("credential-extra-depot");
  Check(result.ok && metadata_status=="unowned-depot" &&
        access_calls==before_keyed_access+2,
        "extra synthetic depot is excluded from the authorized plan");
  Check(!fs::exists(base/"credential-extra-depot"/"fixture-999.txt"),
        "extra synthetic depot has no installed file");
  keyed_fixture_metadata="not metadata";
  result=run("credential-malformed-payload");
  Check(result.ok && metadata_status=="unavailable" &&
        access_calls==before_keyed_access+3,
        "malformed authenticated fixture retains original authorized plan");
  keyed_fixture_metadata=complete_metadata;
  cancel_keyed_fixture=true;
  result=run("credential-canceled");
  Check(result.canceled && !result.ok &&
        access_calls==before_keyed_access+3 &&
        !fs::exists(base/"credential-canceled"/DepotInstaller::kInstallRecord),
        "canceled authenticated fixture stops before content access");
  cancel_keyed_fixture=false;
  cancel.store(false);
  acquisition.entitled=false;
  std::cout<<"PASS: authenticated synthetic metadata integrity and cancellation\n";
  // Fork-specific Add Game lifecycle, using a temporary registry and only
  // our synthetic text data. Discovery, registration and acquisition remain
  // separate; the registry never acts as a source of Steam authorization.
  sls::AddedGameRegistry registry;
  Check(registry.Upsert(400, "Synthetic registered game"), "register fixture catalogue entry");
  const std::vector<sls::Source> registration_sources{
      {"fixture", "Fixture", "https://fixture.invalid/{appid}.lua", true}};
  unsigned registration_fetches = 0;
  const auto discovered = sls::ResolveManifest(400, registration_sources,
      [&](const std::string& url, std::string* data, std::string*) {
        ++registration_fetches;
        Check(url == "https://fixture.invalid/400.lua", "registration resolves selected fixture");
        *data = complete_metadata;
        return true;
      });
  const auto registry_root = base / "registered-games";
  Check(discovered.ok && registration_fetches == 1 &&
        registry.ApplyDiscovery(400, discovered.source_id, discovered.metadata) &&
        registry.Save(registry_root), "persist discovered fixture metadata");
  sls::AddedGameRegistry restored;
  Check(restored.Load(registry_root), "reload registered game in fresh registry");
  const auto* registered = restored.Find(400);
  Check(registered && registered->title == "Synthetic registered game" &&
        registered->source_id == "fixture" && registered->metadata.depots.size() == 2,
        "registered fixture retains metadata independently of installation");
  Check(!fs::exists(registry_root / DepotInstaller::kInstallRecord),
        "registration is not an installed game");

  // Use the existing native runner and its fake source callback, not another
  // installer. Reset the optional keyed fixture so these cases exercise the
  // ordinary source path independently of the earlier authentication cases.
  runner.SetCredentialManifestSources({}, {}, {});
  runner.SetManifestSources([&] { return registration_sources; });
  const auto registered_id = registered->app_id;
  Check(registered_id == 400, "selected record is the test-only game");
  const auto before_registered_source = source_calls;
  const auto before_registered_access = access_calls;
  result = runner.Install(SteamId(registered_id), (base / "registered-unlicensed").generic_string(),
                          cancel, {}, {});
  Check(!result.ok && source_calls == before_registered_source &&
        access_calls == before_registered_access,
        "restored metadata does not grant synthetic entitlement");
  acquisition.entitled = true;
  acquisition.app_info_present = false;
  result = run("missing-app-info");
  Check(!result.ok && !result.retry_later && source_calls == before_registered_source &&
        access_calls == before_registered_access, "missing app info stops before content");
  acquisition.app_info_present = true;
  acquisition.app_info_error = CmError::kTimeout;
  result = run("app-info-timeout");
  Check(!result.ok && result.retry_later && source_calls == before_registered_source &&
        access_calls == before_registered_access, "app info timeout can be retried");
  acquisition.app_info_error = CmError::kNone;
  acquisition.error = CmError::kTimeout;
  result = run("acquisition-timeout");
  Check(!result.ok && result.retry_later && source_calls == before_registered_source &&
        access_calls == before_registered_access, "acquisition timeout can be retried");
  acquisition.error = CmError::kNone;

  fixture_metadata = "addappid(410)\nsetManifestid(410, \"1111\")\n";
  result = run("incomplete-metadata");
  Check(result.ok && metadata_status == "incomplete" &&
        access_calls == before_registered_access + 1,
        "incomplete provider data preserves full fixture plan");
  fixture_metadata = complete_metadata;
  server_error = CdnError::kNetwork;
  const auto before_manifest = manifest_calls;
  result = run("registered-content-retry");
  Check(!result.ok && result.retry_later && manifest_calls == before_manifest &&
        !fs::exists(base / "registered-content-retry" / DepotInstaller::kInstallRecord),
        "simulated server outage leaves no completion record");
  server_error = CdnError::kNone;
  result = runner.Install(SteamId(registered_id), (base / "registered-content-retry").generic_string(),
                          cancel, {}, {});
  Check(result.ok && metadata_status == "matched" &&
        fs::is_regular_file(base / "registered-content-retry" / DepotInstaller::kInstallRecord),
        "registered fixture completes via native runner after server recovery");
  Check(restored.Erase(registered_id) && restored.Save(registry_root),
        "remove registration using existing registry");
  sls::AddedGameRegistry after_removal;
  Check(after_removal.Load(registry_root) && !after_removal.Find(registered_id) &&
        fs::is_regular_file(base / "registered-content-retry" / DepotInstaller::kInstallRecord),
        "registration removal is independent of native installed files");
  std::cout << "PASS: registered fixture discovery, persistence, independent acquisition and content retry\n";
  NativeJournalRecovery(base / "journal-recovery");
  fs::remove_all(base);
  std::cout << "PASS: native session, source fallback, entitlement checks, retry, cancellation and install record\n";
}
