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
// Default page size used by SteamStoreSearchUrl(query) and by SteamCatalogWorker::Search / Run.
constexpr std::uint32_t kSteamCatalogDefaultCount=30;
std::string SteamStoreSearchUrl(std::string_view query,std::uint32_t start=0,std::uint32_t count=kSteamCatalogDefaultCount);
// Parses the first page (start 0, up to kSteamCatalogMaxCount rows). On failure *page is left unchanged.
// This is not the worker's request size; see the integration contract below.
bool ParseSteamStoreSearchResponse(std::string_view body, SteamCatalogPage* page);
// Parses the page requested with the same start/count given to SteamStoreSearchUrl (count 1..100,
// start<=kSteamCatalogMaxStart). Rows beyond count are ignored. On failure *page is left unchanged.
bool ParseSteamStoreSearchPage(std::string_view body, std::uint32_t start, std::uint32_t count, SteamCatalogPage* page);
// Appends a parsed page to the accumulated result. Only the page that starts at accumulated->next_start is
// accepted (out-of-order or replayed pages return false and change nothing). Titles already present are skipped;
// a page that adds no new title ends pagination (has_more=false), so repeated pages cannot loop forever.
bool AppendSteamCatalogPage(SteamCatalogPage* accumulated, const SteamCatalogPage& next);
// Integration contract with the existing SteamCatalogWorker (worker and UI are not changed here):
// - Search() and Run() call SteamStoreSearchUrl(query), which requests start=0 and
//   kSteamCatalogDefaultCount (30). They then parse with ParseSteamStoreSearchResponse, which is
//   page 0 / kSteamCatalogMaxCount (100). A store response that honours count=30 therefore parses
//   identically under both entry points. Extra rows beyond 30, if a server ignored count, are
//   accepted only by the legacy entry point (up to 100). Follow-up pagination must pass the same
//   start and count to SteamStoreSearchUrl and ParseSteamStoreSearchPage; the legacy wrapper always
//   uses start=0 and must not be used for later pages.
// - The worker publishes the first page only. Host and console UI call
//   UpdateSteamCatalogResults(query, page) and do not read has_more or request next_start.
//   has_more on a worker result does not mean the worker will load another page.
// - The worker passes the raw HTTP body (max 512 KiB, matching the parser limit) into the parser.
//   Title entity decoding is single-pass inside the parser; invalid, control and surrogate numeric
//   entities and unknown names stay literal. Queries rejected by SteamStoreSearchUrl are not queued.
// - Pages contain public catalog id+name records only; no ownership, licence or install state.
}
