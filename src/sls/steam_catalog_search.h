#pragma once
// Public Steam title discovery. Search results are catalog entries, never ownership records.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
namespace playden::sls {
struct SteamCatalogTitle { std::uint32_t app_id=0; std::string name; };
// start/next_start are result-row offsets (rows the response contained, including skipped duplicates and
// malformed rows), so a client that requests next_start always moves forward. has_more is false for an empty,
// malformed-only or exhausted page and never points past kSteamCatalogMaxStart. Fields after total are filled by
// ParseSteamStoreSearchPage; page.total keeps the server-reported count capped at 1,000,000.
struct SteamCatalogPage { std::vector<SteamCatalogTitle> titles; std::uint32_t total=0;
  std::uint32_t start=0; std::uint32_t next_start=0; bool has_more=false; };
constexpr std::uint32_t kSteamCatalogMaxStart=10000;
constexpr std::uint32_t kSteamCatalogMaxCount=100;
std::string SteamStoreSearchUrl(std::string_view query,std::uint32_t start=0,std::uint32_t count=30);
// Parses the first page (start 0, up to 100 rows). On failure *page is left unchanged.
bool ParseSteamStoreSearchResponse(std::string_view body, SteamCatalogPage* page);
// Parses the page requested with the same start/count given to SteamStoreSearchUrl (count 1..100,
// start<=kSteamCatalogMaxStart). Rows beyond count are ignored. On failure *page is left unchanged.
bool ParseSteamStoreSearchPage(std::string_view body, std::uint32_t start, std::uint32_t count, SteamCatalogPage* page);
// Appends a parsed page to the accumulated result. Only the page that starts at accumulated->next_start is
// accepted (out-of-order or replayed pages return false and change nothing). Titles already present are skipped;
// a page that adds no new title ends pagination (has_more=false), so repeated pages cannot loop forever.
bool AppendSteamCatalogPage(SteamCatalogPage* accumulated, const SteamCatalogPage& next);
}
