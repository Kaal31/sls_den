// Host CI registration: CMake adds library_query and library_organization under
// BUILD_TESTING AND NOT PLAYDEN_PLATFORM_PS5 (cmake/PlaydenCore.cmake). That is not
// enough for Windows execution. Existing workflows do not run these tests on this
// branch: windows-playden-offline.yml configures -DBUILD_TESTING=OFF;
// windows-sls-integration.yml runs a fixed sls_* fixture list only; sls-den-macos.yml
// would include them in the full ctest suite but triggers only on sls-manifest-integration.
// None of the workflows run on pull requests or task/* branches.
//
// UI coverage gap (Phase 1): these tests cover QueryLibrary and, in
// library_organization_test, OrganizationStore plus a test-local composition of
// favorites / hidden / hide-demos / compat-playable. They do not exercise the shared
// simulation UI in src/homebrew/browse.cpp (installed, imported, collection and hidden
// scopes; installed, genre-adventure and controller-full filters; recent-played,
// recent-added, playtime and install-size sorts; simulation_mode ASCII folding versus
// FoldLibraryText; Home shelves). A shared filter helper is deferred to Phase 2.
// Title-descending keeps an ascending identity tie-break; that is the intended rule.
#include "library/query.h"
#include <cstdio>
#include <cstdlib>
#include "steam_id.h"
using namespace playden;
static void Check(bool condition,const char* description){
 if(!condition){std::fprintf(stderr,"FAIL: %s\n",description);std::exit(1);}
}
int main(){
 const std::vector<GameSummary> games={
  {SteamId(20),"Portal 2","","","Valve"}, {SteamId(10),"portal","","","Valve"},
  {SteamId(30),"ÉTÉ: L’Aventure!","","","Studio Étoile"},
  {SteamId(40),"Straße","","","Example"}, {SteamId(50),"星の旅","","","星工房"},
  {SteamId(60),"ŁÓDŹ","","","Example"}, {SteamId(70),"portal","","","Other"}};
 Check(QueryLibrary(games,{},LibrarySort::AppId)==std::vector<GameId>({SteamId(10),SteamId(20),SteamId(30),SteamId(40),SteamId(50),SteamId(60),SteamId(70)}),"empty query returns every supplied game");
 Check(QueryLibrary(games,{"PORTAL"})==std::vector<GameId>({SteamId(10),SteamId(70),SteamId(20)}),"case-insensitive Latin search and stable ID tie break");
 Check(QueryLibrary(games,{"été:"})==std::vector<GameId>({SteamId(30)}),"accented Latin casefold retains punctuation");
 Check(QueryLibrary(games,{"strasse"})==std::vector<GameId>({SteamId(40)}),"Latin multi-character casefold");
 Check(QueryLibrary(games,{"łódź"})==std::vector<GameId>({SteamId(60)}),"extended Latin casefold");
 Check(QueryLibrary(games,{"の旅"})==std::vector<GameId>({SteamId(50)}),"non-Latin substring search");
 Check(QueryLibrary(games,{"portal","VALVE"},LibrarySort::TitleDescending)==std::vector<GameId>({SteamId(20),SteamId(10)}),"developer filter uses real supplied metadata");
 Check(QueryLibrary(games,{"missing"}).empty(),"no results remains empty");
 Check(QueryLibrary(games,{""}).size()==7,"clearing query recovers full library");
 const std::vector<GameSummary> duplicates={{SteamId(2),"A"},{SteamId(2),"B"},{SteamId(0),"Invalid"},{SteamId(1),"A"}};
 Check(QueryLibrary(duplicates)==std::vector<GameId>({SteamId(1),SteamId(2)}),"deduplicate valid stable identities");
 auto malformed=games;malformed.push_back({SteamId(99),std::string("Bad\xff",4)});
 Check(QueryLibrary(malformed,{"portal"}).size()==3,"malformed unrelated UTF-8 cannot break query");

 // Mixed owned (Steam) and imported (Local) records. Identities stay distinct even
 // when folded titles collide. Search is title-only; query does not infer install
 // or playability, and does not hide demos.
 const auto imported=GameId::Local("0b8f6c1e-4d2a-4f3b-9a1c-2e5d7f8a9b0c");
 const auto imported_street=GameId::Local("aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee");
 const std::vector<GameSummary> mixed={
  {SteamId(10),"Portal","","A description mentioning Straße","Valve",std::nullopt,std::nullopt,std::nullopt,false},
  {SteamId(20),"Portal 2","","","Valve"},
  {imported,"portal","","","Indie Studio"},
  {imported_street,"Straße","","","Example",std::nullopt,std::nullopt,std::nullopt,true},
  {SteamId(10),"Later Duplicate Should Be Ignored","","","Other"},
  {SteamId(0),"Invalid","","","X"},
  {GameId{Store::kLocal,"not-a-uuid"},"Broken Local","","","X"},
  {SteamId(80),"Unrelated","","Valve appears only here","Other"}};
 Check(QueryLibrary(mixed,{"PORTAL"})==std::vector<GameId>({SteamId(10),imported,SteamId(20)}),
       "case-insensitive search keeps owned and imported portal titles distinct and stable");
 Check(QueryLibrary(mixed,{"portal","VALVE"})==std::vector<GameId>({SteamId(10),SteamId(20)}),
       "text and developer filters combine and do not collapse imported records into owned ones");
 Check(QueryLibrary(mixed,{"","valve"},LibrarySort::AppId)==std::vector<GameId>({SteamId(10),SteamId(20)}),
       "developer-only filter is a case-folded exact match");
 Check(QueryLibrary(mixed,{"","Val"}).empty(),"developer filter is not a substring match");
 Check(QueryLibrary(mixed,{"valve"}).empty(),"title search does not match developer or description text");
 Check(QueryLibrary(mixed,{"strasse"})==std::vector<GameId>({imported_street}),
       "description text cannot satisfy a title search");
 Check(QueryLibrary(mixed,{},LibrarySort::AppId)==
           std::vector<GameId>({SteamId(10),SteamId(20),SteamId(80),imported,imported_street}),
       "AppId order is store then identity; demos stay visible; invalid records are dropped");
 // Confirmed: both title sort directions keep an ascending identity tie-break.
 Check(QueryLibrary(mixed,{"PORTAL"},LibrarySort::TitleDescending)==
           std::vector<GameId>({SteamId(20),SteamId(10),imported}),
       "title-descending still uses ascending identity for equal folded titles");
 Check(QueryLibrary(mixed,{"missing-title"}).empty(),"mixed library can still yield no results");
 Check(QueryLibrary({},{"portal"}).empty(),"an empty library stays empty");
 Check(QueryLibrary(mixed,{""}).size()==5,"clearing the query restores every valid distinct record");

 // First supplied title is the one used for sorting when the same identity repeats.
 const std::vector<GameSummary> first_title_wins={
  {SteamId(2),"Zebra"},{SteamId(2),"Alpha"},{SteamId(3),"Mango"}};
 Check(QueryLibrary(first_title_wins)==std::vector<GameId>({SteamId(3),SteamId(2)}),
       "duplicate identity keeps the first supplied title for sort");
 const std::vector<GameSummary> local_duplicates={
  {imported,"Zebra"},{imported,"Alpha"},{imported_street,"Alpha"}};
 Check(QueryLibrary(local_duplicates)==std::vector<GameId>({imported_street,imported}),
       "duplicate imported identity is removed without merging a different Local record");

 std::puts("library_query_test passed");
}
