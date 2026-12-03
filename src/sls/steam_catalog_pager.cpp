#include "sls/steam_catalog_pager.h"
#include <utility>
namespace playden::sls {
std::optional<SteamCatalogPageRequest> SteamCatalogPager::Begin(std::string query) {
  SteamCatalogPageRequest request;
  request.url=SteamStoreSearchUrl(query,0,kSteamCatalogDefaultCount);
  if(request.url.empty())return std::nullopt;
  query_=std::move(query); accumulated_=SteamCatalogPage{}; pages_=0; failures_=0; in_flight_=true;
  request.query=query_; request.generation=++generation_;
  return request;
}
std::optional<SteamCatalogPageRequest> SteamCatalogPager::RequestMore() {
  if(in_flight_ || generation_==0 || !accumulated_.has_more || pages_==0)return std::nullopt;
  if(pages_>=kSteamCatalogMaxPagesPerQuery || failures_>=kSteamCatalogMaxConsecutiveFailures)return std::nullopt;
  if(accumulated_.next_start>kSteamCatalogMaxStart)return std::nullopt;
  SteamCatalogPageRequest request;
  request.start=accumulated_.next_start; request.count=kSteamCatalogDefaultCount;
  request.url=SteamStoreSearchUrl(query_,request.start,request.count);
  if(request.url.empty())return std::nullopt;
  request.query=query_; request.generation=generation_; in_flight_=true;
  return request;
}
SteamCatalogPageOutcome SteamCatalogPager::Complete(const SteamCatalogPageRequest& request,bool transport_ok,std::string_view body) {
  if(!in_flight_ || request.generation!=generation_ || request.query!=query_ || request.start!=accumulated_.next_start)
    return SteamCatalogPageOutcome::Stale;
  in_flight_=false;
  SteamCatalogPage page;
  if(!transport_ok || !ParseSteamStoreSearchPage(body,request.start,request.count,&page) ||
     !AppendSteamCatalogPage(&accumulated_,page)) {
    if(failures_<kSteamCatalogMaxConsecutiveFailures)++failures_;
    return SteamCatalogPageOutcome::Failed;
  }
  failures_=0; ++pages_;
  // An exhausted cap ends pagination for this query even if the server reports more.
  if(pages_>=kSteamCatalogMaxPagesPerQuery)accumulated_.has_more=false;
  return SteamCatalogPageOutcome::Applied;
}
}
