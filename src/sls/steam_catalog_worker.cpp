#include "sls/steam_catalog_worker.h"
#include "sls/zip_inflate.h"
#include "sls/native_source_fetch.h"
#include "sls/credential_adapter.h"
#include "steam/secret.h"
#include <utility>
#include <chrono>
#include <algorithm>
namespace playden::sls {
SteamCatalogWorker::SteamCatalogWorker(std::string ca):ca_(std::move(ca)) {thread_=std::thread([this]{Run();});}
SteamCatalogWorker::~SteamCatalogWorker(){stop_=true;if(thread_.joinable())thread_.join();}
void SteamCatalogWorker::Search(std::string query) {
  std::lock_guard<std::mutex> guard(mutex_);
  auto request=pager_.Begin(std::move(query));
  if(!request)return;
  queued_=std::move(request);
  ready_.reset();
}
void SteamCatalogWorker::LoadMore() {
  std::lock_guard<std::mutex> guard(mutex_);
  if(queued_)return;
  if(auto request=pager_.RequestMore())queued_=std::move(request);
}
std::optional<SteamCatalogWorker::Result> SteamCatalogWorker::Poll() {
  std::lock_guard<std::mutex> guard(mutex_);
  return std::exchange(ready_,std::nullopt);
}
void SteamCatalogWorker::Discover(std::uint32_t app_id,ProviderSelection selection) {
  if(!app_id)return;
  std::lock_guard<std::mutex> guard(mutex_);
  discovery_queued_=DiscoveryRequest{app_id,std::move(selection)};
  discovery_ready_.reset();
}
std::optional<SteamCatalogWorker::DiscoveryResult> SteamCatalogWorker::PollDiscovery() {
  std::lock_guard<std::mutex> guard(mutex_);
  return std::exchange(discovery_ready_,std::nullopt);
}
void SteamCatalogWorker::CheckAccount(std::uint64_t generation) {
  std::lock_guard<std::mutex> guard(mutex_);
  account_queued_=generation;
  account_ready_.reset();
}
std::optional<SteamCatalogWorker::AccountResult> SteamCatalogWorker::PollAccount() {
  std::lock_guard<std::mutex> guard(mutex_);
  return std::exchange(account_ready_,std::nullopt);
}
void SteamCatalogWorker::Run(){
  steam::HttpClient http(ca_);
  while(!stop_) {
    std::optional<SteamCatalogPageRequest> query;
    std::optional<DiscoveryRequest> discovery;
    std::optional<std::uint64_t> account;
    {
      std::lock_guard<std::mutex> guard(mutex_);
      account=std::exchange(account_queued_,std::nullopt);
      if(!account)query=std::exchange(queued_,std::nullopt);
      if(!account && !query)discovery=std::exchange(discovery_queued_,std::nullopt);
    }
    if(account) {
      AccountResult outcome;
      outcome.generation=*account;
      std::string key;
      if(ReadStoredKey("moapikey",&key))
        outcome.status=CheckHubcapAccountViaHttp(http,stop_,key);
      else outcome.status.status=HubcapStatus::MissingCredential;
      steam::ZeroizeSecret(key);
      std::lock_guard<std::mutex> guard(mutex_);
      if(!stop_ && !account_queued_)account_ready_=outcome;
      continue;
    }
    if(discovery) {
      DiscoveryResult outcome;
      outcome.app_id=discovery->app_id;
      outcome.resolution=DiscoverManifestWithCredentials(discovery->app_id,discovery->selection,{},
        [&](const std::string&,const std::string& url_template,std::uint32_t app_id,
            std::string_view,std::string* payload,std::string* error) {
          if(stop_.load() || !payload || !error)return false;
          std::string url=url_template;
          const std::string needle="{appid}";
          const auto at=url.find(needle);
          if(at==std::string::npos)return false;
          url.replace(at,needle.size(),std::to_string(app_id));
          if(url.rfind("https://",0)!=0 || url.size()>2048)return false;
          steam::HttpRequest request;
          request.method=steam::HttpMethod::kGet;
          request.url=std::move(url);
          request.timeout_ms=10000;
          request.max_response_bytes=1024*1024;
          request.allow_plain_http=false;
          const auto response=http.Perform(request,stop_);
          if(!response.ok() || response.status_code!=200 || response.body.empty())return false;
          payload->assign(response.body.begin(),response.body.end());
          return true;
        },
        [](std::string_view zip,std::uint32_t app,std::string* manifest,std::string* error) {
          return DecodeZipManifest(zip,app,manifest,error,InflateZipRaw);
        });
      std::lock_guard<std::mutex> guard(mutex_);
      if(!stop_ && !discovery_queued_)discovery_ready_=std::move(outcome);
      continue;
    }
    if(!query){std::this_thread::sleep_for(std::chrono::milliseconds(30));continue;}
    steam::HttpRequest request;
    request.url=query->url;
    request.timeout_ms=10000;
    request.max_response_bytes=512*1024;
    request.headers={{"Accept","application/json"},{"User-Agent","LuaDen/1.0"}};
    auto response=http.Perform(request,stop_);
    const bool transport_ok=!stop_ && response.ok() && response.status_code==200;
    std::string payload;
    if(transport_ok)payload.assign(response.body.begin(),response.body.end());
    {
      std::lock_guard<std::mutex> guard(mutex_);
      if(stop_)continue;
      const auto outcome=pager_.Complete(*query,transport_ok,payload);
      // Stale (query changed) or a newer request already queued: publish nothing.
      if(outcome==SteamCatalogPageOutcome::Stale || queued_)continue;
      Result result;result.query=query->query;result.load_more=query->start!=0;
      result.ok=outcome==SteamCatalogPageOutcome::Applied;
      result.page=pager_.accumulated();
      ready_=std::move(result);
    }
  }
}
}
