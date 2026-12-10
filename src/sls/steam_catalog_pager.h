#pragma once
// Pure (no network, no threads) paging state for the public Steam store search worker.
// Not thread-safe: the owner (SteamCatalogWorker) serialises access with its mutex.
#include "sls/steam_catalog_search.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
namespace playden::sls {
// Hard caps so a misbehaving response can never make the worker page forever.
constexpr std::uint32_t kSteamCatalogMaxPagesPerQuery=20;      // 20 * 30 rows = 600 rows at most
constexpr std::uint32_t kSteamCatalogMaxConsecutiveFailures=3; // then LoadMore stops until a new Begin
struct SteamCatalogPageRequest {
  std::string query; std::string url;
  std::uint32_t start=0, count=kSteamCatalogDefaultCount;
  std::uint64_t generation=0;
};
enum class SteamCatalogPageOutcome {
  Applied,   // page parsed and appended; accumulated() changed
  Stale,     // query changed (new Begin) or request is not the one in flight; nothing changed
  Failed,    // transport/parse failure or page rejected by the append helper; prior results preserved
};
class SteamCatalogPager {
public:
  // Starts a new query at start=0. Invalidates any in-flight request. Empty optional if the query is rejected.
  std::optional<SteamCatalogPageRequest> Begin(std::string query);
  // Next page for the current query: start == accumulated().next_start, same count. Empty if there is nothing to
  // load, a request is already in flight, the page cap or failure cap is reached.
  std::optional<SteamCatalogPageRequest> RequestMore();
  // Applies the outcome of `request`. body is ignored when transport_ok is false.
  SteamCatalogPageOutcome Complete(const SteamCatalogPageRequest& request,bool transport_ok,std::string_view body);
  const std::string& query() const {return query_;}
  const SteamCatalogPage& accumulated() const {return accumulated_;}
  std::uint64_t generation() const {return generation_;}
  std::uint32_t pages_loaded() const {return pages_;}
  std::uint32_t consecutive_failures() const {return failures_;}
  bool in_flight() const {return in_flight_;}
private:
  std::string query_; SteamCatalogPage accumulated_;
  std::uint64_t generation_=0; std::uint32_t pages_=0, failures_=0; bool in_flight_=false;
};
}
