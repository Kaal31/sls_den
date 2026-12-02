#pragma once

#include "steam/backend/cdn_client.h"
#include "sls/provider_discovery.h"
#include "steam/backend/cm_client.h"
#include "steam/backend/depot_installer.h"
#include "steam/install_service.h"

namespace playden::steam {

std::string FormatInstallStats(const char* phase, const InstallStats& stats);
using InstallLogFn = std::function<void(std::uint32_t app, const char* step, const char* category, const char* detail)>;
void LogInstallTrace(const InstallLogFn& log, std::uint32_t app, const char* marker);

// Installs a Steam game: PICS app info for the depot selection (Windows, English, public
// branch), then the resumable depot installer.
class SteamInstallRunner final : public SessionInstallRunner {
 public:
  SteamInstallRunner(SessionRepository& sessions, CmClient& cm, CdnClient& cdn)
      : SessionInstallRunner(sessions), cm_(cm), installer_(cm, cdn) {}
  // Offline integration tests supply synthetic transport responses to the same
  // runner and DepotInstaller. Production uses the constructor above.
  SteamInstallRunner(SessionRepository& sessions, AcquisitionSource& acquisition,
                     InstallerHooks hooks, sls::SourceFetch fixture_fetch)
      : SessionInstallRunner(sessions), cm_(acquisition), installer_(std::move(hooks)),
        fixture_fetch_(std::move(fixture_fetch)) {}
  Result InstallApp(const StoredSession& session, std::uint32_t id, const std::string& root,
                 const std::atomic<bool>& cancel,
                 const std::function<void(std::uint64_t, std::uint64_t, std::uint64_t)>& progress,
                 const std::function<void(InstallStep)>& step) override;
  std::string Remove(const std::string& root) override;
  void SetTuning(std::function<DownloadTuning()> tuning) { tuning_ = std::move(tuning); }
  // Configure before the worker starts. Reads the saved setting on the worker;
  // no UI state is accessed from that thread. Empty disables source requests.
  void SetManifestSource(std::function<std::string()> url, std::string ca_bundle) {
    source_url_ = std::move(url); source_ca_ = std::move(ca_bundle);
  }
  void SetManifestSources(std::function<std::vector<sls::Source>()> sources) {
    source_list_ = std::move(sources);
  }
  // Host-supplied authenticated metadata transport, independent of Steam.
  // Configure before starting the worker; no provider is enabled implicitly.
  using CredentialTransport = std::function<sls::CredentialSourceFetch(const std::atomic<bool>&)>;
  void SetCredentialManifestSources(std::function<sls::ProviderSelection()> selection,
                                    sls::CredentialLookup lookup, CredentialTransport transport) {
    provider_selection_ = std::move(selection);
    credential_lookup_ = std::move(lookup);
    credential_transport_ = std::move(transport);
  }
  // Optional sanitized log: the Steam app ID, step, error category and a short detail; never
  // tokens or account identifiers. Called on the install worker.
  using LogFn = InstallLogFn;
  void SetLog(LogFn log) {
    log_ = log;
    installer_.SetStats([this, log](const char* phase, const InstallStats& stats) {
      if (log) {
        const auto detail = FormatInstallStats(phase, stats);
        log(current_app_.load(), "stats", phase, detail.c_str());
      }
    });
    installer_.SetTrace([this, log](const char* step) { LogInstallTrace(log, current_app_.load(), step); });
  }

 private:
  AcquisitionSource& cm_;
  DepotInstaller installer_;
  LogFn log_;
  std::function<DownloadTuning()> tuning_;
  std::atomic<std::uint32_t> current_app_{0};
  std::function<std::string()> source_url_;
  std::function<std::vector<sls::Source>()> source_list_;
  std::string source_ca_;
  sls::SourceFetch fixture_fetch_;
  std::function<sls::ProviderSelection()> provider_selection_;
  sls::CredentialLookup credential_lookup_;
  CredentialTransport credential_transport_;
};

// User-facing text for an install failure category.
const char* InstallFailureText(InstallError error);

}  // namespace playden::steam
