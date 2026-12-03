#pragma once
#include "sls/steam_catalog_search.h"
#include "sls/steam_catalog_pager.h"
#include "sls/provider_discovery.h"
#include "sls/hubcap_account_status.h"
#include "steam/backend/http_client.h"
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
namespace playden::sls {
class SteamCatalogWorker {
public:
  explicit SteamCatalogWorker(std::string ca_bundle);
  ~SteamCatalogWorker();
  SteamCatalogWorker(const SteamCatalogWorker&)=delete;
  SteamCatalogWorker& operator=(const SteamCatalogWorker&)=delete;
  void Search(std::string query);
  // Requests the next page of the current query (public search only). No-op when nothing more can be loaded.
  // Result.page is always the accumulated page; on a load-more failure ok=false and page holds the prior results.
  void LoadMore();
  struct Result { std::string query; bool ok=false; SteamCatalogPage page; bool load_more=false; };
  std::optional<Result> Poll();
  void Discover(std::uint32_t app_id,ProviderSelection selection);
  struct DiscoveryResult { std::uint32_t app_id=0; Resolution resolution; };
  std::optional<DiscoveryResult> PollDiscovery();
  void CheckAccount(std::uint64_t generation);
  struct AccountResult { std::uint64_t generation=0; HubcapAccountStatus status; };
  std::optional<AccountResult> PollAccount();
private:
  void Run();
  std::string ca_;
  std::mutex mutex_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  SteamCatalogPager pager_;
  std::optional<SteamCatalogPageRequest> queued_;
  std::optional<Result> ready_;
  struct DiscoveryRequest { std::uint32_t app_id=0; ProviderSelection selection; };
  std::optional<DiscoveryRequest> discovery_queued_;
  std::optional<DiscoveryResult> discovery_ready_;
  std::optional<std::uint64_t> account_queued_;
  std::optional<AccountResult> account_ready_;
};
}
