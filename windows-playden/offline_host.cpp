// Lua Den Windows: direct offline SDL/OpenGL host for Playden's real model/renderer.
// This binary never authenticates with Steam, downloads, or installs software.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "homebrew/render.hpp"
#include "homebrew/simulation.hpp"
#include "sls/credential_adapter.h"
#include "sls/provider_preferences.h"
#include "sls/provider_discovery.h"
#include "sls/install_metadata.h"
#ifdef PLAYDEN_WINDOWS_PUBLIC_CATALOG
#include "sls/steam_catalog_worker.h"
#endif
#include "gfx/gl.hpp"
#include "gfx/gl_program.hpp"
#define SDL_MAIN_HANDLED
#include <SDL.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <array>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace {
namespace fs=std::filesystem;
struct Options {
 fs::path assets=PLAYDEN_HOMEBREW_ASSETS_DIR;
 fs::path fixtures=PLAYDEN_HOMEBREW_FIXTURES_DIR;
 fs::path capture;
 fs::path snapshot;
 std::string scenario;
 bool self_test=false;
 bool validate_assets=false;
 bool navigation_test=false;
 bool headless=false;
 int width=1280,height=720;
};
bool Parse(int argc,char** argv,Options* o) {
 for(int i=1;i<argc;i++){
   std::string_view option=argv[i];
   if(option=="--self-test"){o->self_test=true;continue;}
   if(option=="--validate-assets"){o->validate_assets=true;continue;}
   if(option=="--navigation-self-test"){o->navigation_test=true;continue;}
   if(option=="--headless"){o->headless=true;continue;}
   if(i+1>=argc)return false;
   std::string value=argv[++i];
   if(option=="--assets")o->assets=fs::u8path(value);
   else if(option=="--fixtures")o->fixtures=fs::u8path(value);
   else if(option=="--scenario")o->scenario=value;
   else if(option=="--capture")o->capture=fs::u8path(value);
   else if(option=="--snapshot")o->snapshot=fs::u8path(value);
   else return false;
 }
 if(!o->capture.empty())o->headless=true;
 return true;
}
const char* LogicalKey(SDL_Keycode key){
 switch(key){
   case SDLK_UP:case SDLK_w:return "up";
   case SDLK_DOWN:case SDLK_s:return "down";
   case SDLK_LEFT:case SDLK_a:return "left";
   case SDLK_RIGHT:case SDLK_d:return "right";
   case SDLK_RETURN:case SDLK_KP_ENTER:case SDLK_SPACE:return "cross";
   case SDLK_ESCAPE:case SDLK_BACKSPACE:return "circle";
   case SDLK_TAB:return "options";
   default:return nullptr;
 }
}
}
fs::path LogPath() {
#ifdef _WIN32
 wchar_t executable[32768]{};
 if(GetModuleFileNameW(nullptr,executable,32768)>0) {
   const auto location=fs::path(executable).parent_path()/"sls-den-startup.log";
   if(FILE* test=_wfopen(location.c_str(),L"a")) {std::fclose(test); return location;}
 }
 wchar_t temp[MAX_PATH]{};
 if(GetTempPathW(MAX_PATH,temp)>0) return fs::path(temp)/"sls-den-startup.log";
#endif
 return "sls-den-startup.log";
}
std::string Utf8Path(const fs::path& path) {
  const auto bytes=path.u8string();
  return std::string(bytes.begin(),bytes.end());
}
fs::path startup_log;
bool automated_test_mode=false;
void Log(const std::string& message) {
 if(startup_log.empty()) return;
#ifdef _WIN32
 FILE* file=_wfopen(startup_log.c_str(),L"a");
#else
 FILE* file=std::fopen(Utf8Path(startup_log).c_str(),"a");
#endif
 if(!file) return;
 const std::time_t now=std::time(nullptr);
 std::fprintf(file,"[%lld] %s\\n",static_cast<long long>(now),message.c_str());
 std::fclose(file);
}
void StartupError(const std::string& message) {
 Log("ERROR: "+message);
 std::fprintf(stderr,"Lua Den Windows: %s\\n",message.c_str());
#ifdef _WIN32
 if(automated_test_mode)return; // No modal dialogs in headless CI assertions.
 // Do not round-trip a Unicode log path through the Windows ANSI code page.
 std::wstring display_w=L"Lua Den startup failed. See the startup log:\n";
 display_w+=startup_log.wstring();
 MessageBoxW(nullptr,display_w.c_str(),L"Lua Den - Startup error",MB_OK|MB_ICONERROR|MB_TOPMOST);
#endif
}
int main(int argc,char** argv){
 startup_log=LogPath();
 Log("Application started; Windows Playden offline preview");
 try {
 Log("Constructing startup options");
 Options options;
 Log("Startup options initialized");
 Log("Parsing command line");
 if(!Parse(argc,argv,&options)){
   std::fprintf(stderr,"usage: playden-windows-offline [--scenario ID] [--self-test] [--capture PNG] [--snapshot JSON] [--headless]\n");
   return 2;
 }
 automated_test_mode=options.self_test || options.navigation_test || options.headless;
#ifdef _WIN32
 wchar_t executable[32768]{};
 if(GetModuleFileNameW(nullptr,executable,32768)>0){
   const auto dir=fs::path(executable).parent_path();
   Log("Resolving packaged resource folders");
   std::error_code assets_error, fixtures_error;
   if(fs::is_directory(dir/"homebrew-assets",assets_error))
     options.assets=dir/"homebrew-assets";
   if(fs::is_directory(dir/"fixtures",fixtures_error))
     options.fixtures=dir/"fixtures";
   Log("Packaged resource folder lookup complete");
 }
#endif
 Log("Resource locations resolved");
 Log("Assets: "+Utf8Path(options.assets));
 Log("Fixtures: "+Utf8Path(options.fixtures));
 Log("Options: self-test="+std::to_string(options.self_test)+" headless="+std::to_string(options.headless));
 // The simulation model takes no real Steam credentials or network transport.
 Log("Constructing Playden simulation");
 fs::path preview_profile;
#ifdef _WIN32
 if(!options.self_test && !options.navigation_test) {
   if(const wchar_t* appdata=_wgetenv(L"APPDATA"))
     preview_profile=fs::path(appdata)/"SLS Den"/"windows-preview-profile.json";
   else preview_profile=startup_log.parent_path()/"windows-preview-profile.json";
 }
#endif
 playden::homebrew::Simulation simulation(options.fixtures,preview_profile,playden::homebrew::ModelMode::Simulation);
 if(!options.self_test && !options.navigation_test) simulation.EnableWindowsPreviewRuntime();
#ifdef _WIN32
 if(!options.self_test) {
   if(const wchar_t* appdata=_wgetenv(L"APPDATA"))
     simulation.SetSlsSourcePreferencePath(fs::path(appdata)/"SLS Den"/"sources.ini");
   else
     simulation.SetSlsSourcePreferencePath(startup_log.parent_path()/"sources.ini");
 }
#endif
#ifdef PLAYDEN_WINDOWS_PUBLIC_CATALOG
 // The online preview uses only public, unauthenticated catalogue lookup.
 // All installs, launches and ownership states remain simulated.
 std::optional<playden::sls::SteamCatalogWorker> catalog_worker;
 if(!options.self_test && !options.navigation_test && !options.headless)
   catalog_worker.emplace("");
#endif
 if(!options.scenario.empty()&&!simulation.scenario(options.scenario)){
   std::fprintf(stderr,"Unknown scenario: %s\n",options.scenario.c_str());
   return 2;
 }
 if(options.navigation_test){
   // Test state transitions without requiring a GPU or a human to launch the app.
   const std::array<const char*,5> routes={"home","library","downloads","saves","settings"};
   for(const char* route:routes){
     if(!simulation.action(std::string("route:")+route)){
       StartupError(std::string("Navigation test could not switch to ")+route);return 8;
     }
     const std::string expected = std::string(R"("route":")")+route+R"(")";
     if(simulation.snapshot().find(expected)==std::string::npos){
       StartupError(std::string("Navigation route mismatch: ")+route);return 8;
     }
     simulation.action("down");
     simulation.action("cross");
     simulation.action("circle");
   }
   if(!simulation.action("route:library") ||
      !simulation.action("click:rail-favorites") ||
      simulation.snapshot().find(R"("scope":"favorites")")==std::string::npos){
     StartupError("Library rail mouse-action navigation failed");return 8;
   }
   if(!simulation.action("click:rail-all") ||
      simulation.snapshot().find(R"("scope":"all")")==std::string::npos){
     StartupError("Library rail restore-all navigation failed");return 8;
   }
   Log("Library sidebar click action smoke test passed");
   // The renderer's game-card click action is the simulation's details:<id>.
   // Verify details opening, cancellation, and modal-safe return state.
   if(!simulation.action("route:library") ||
      !simulation.action("details:900001") ||
      simulation.snapshot().find(R"("route":"details")")==std::string::npos){
     StartupError("Game-card details navigation failed");return 8;
   }
   simulation.action("circle");
   if(simulation.snapshot().find(R"("route":"library")")==std::string::npos){
     StartupError("Details back navigation did not restore Library");return 8;
   }
   Log("Game-card details and back navigation test passed");
   // Hover selects a cover without opening it; clicks still open Details.
   if(!simulation.action("route:library") ||
      !simulation.action("select:900002")){
     StartupError("Hovered library cover selection failed");return 8;
   }
   const std::string hovered=simulation.snapshot();
   if(hovered.find(R"("route":"library")")==std::string::npos ||
      hovered.find(R"("selected_game_id":900002)")==std::string::npos){
     StartupError("Hover changed the route or failed to select the cover");return 8;
   }
   if(!simulation.action("details:900002") ||
      simulation.snapshot().find(R"("route":"details")")==std::string::npos){
     StartupError("Hovered cover click did not open Details");return 8;
   }
   if(!simulation.action("route:home") || !simulation.action("select:900001") ||
      simulation.snapshot().find(R"("route":"home")")==std::string::npos){
     StartupError("Home cover hover unexpectedly opened game details");return 8;
   }
   Log("Home and Library hover selection versus click activation tests passed");
   // Offline Settings must expose source-specific, masked credential editors.
   if(!simulation.action("route:settings") ||
      !simulation.action("focus:settings-sls-key-moapikey")){
      StartupError("Provider API-key control missing from Settings");return 8;
   }
   simulation.action("cross");
   const std::string secret="preview_secret_test_only_93";
   simulation.text(secret);
   const auto editing=simulation.snapshot();
   if(editing.find(R"("active":true)")==std::string::npos ||
      editing.find(secret)!=std::string::npos){
      StartupError("API-key editor did not mask user input");return 8;
   }
   simulation.action("done");
   if(simulation.snapshot().find(secret)!=std::string::npos){
      StartupError("Provider API key leaked into simulation snapshot");return 8;
   }
   Log("SLS source key masking and snapshot protection smoke test passed");
   if(!simulation.action("focus:settings-hubcap-account") || !simulation.action("cross")) {
     StartupError("Hubcap account status control missing");return 8;
   }
   const auto check=simulation.TakeHubcapAccountCheck();
   if(!check || simulation.TakeHubcapAccountCheck()) {
     StartupError("Hubcap check was not dispatched exactly once");return 8;
   }
   simulation.UpdateHubcapAccountCheck(*check,{playden::sls::HubcapStatus::Ready,false,100,80,100});
   const auto account_row=std::find_if(simulation.view().rows.begin(),simulation.view().rows.end(),
       [](const auto& row){return row.key=="settings-hubcap-account";});
   if(account_row==simulation.view().rows.end() || account_row->value!="Verified · Requests unavailable · 20/100 remaining"){
     StartupError("Hubcap account permission state missing");return 8;
   }
   simulation.UpdateHubcapAccountCheck(*check,{playden::sls::HubcapStatus::Rejected});
   if(simulation.snapshot().find("Credential rejected")!=std::string::npos) {
     StartupError("Duplicate stale account result was accepted");return 8;
   }

   // Public Steam catalog must never become an owned/installed Game row.
   simulation.action("route:library");
   simulation.action("search");
   simulation.text("Portal");
   simulation.action("done");
   if(!simulation.action("focus:library-store-search")) {
     StartupError("Steam Store discovery action is missing from Library");return 8;
   }
   simulation.action("cross");
   auto catalog_request=simulation.TakeSteamCatalogSearchRequest();
   if(!catalog_request || *catalog_request!="Portal" || simulation.TakeSteamCatalogSearchRequest()) {
     StartupError("Steam catalog search request did not hand off once");return 8;
   }
   playden::sls::SteamCatalogPage catalog_page;
   catalog_page.total=1;
   catalog_page.titles.push_back({620,"Portal 2 (public result)"});
   simulation.UpdateSteamCatalogResults(*catalog_request,std::move(catalog_page));
   simulation.tick(); // Rebuild projected rows after the asynchronous result arrives.
   const auto& catalog_rows=simulation.view().rows;
   const auto catalog_found=std::find_if(catalog_rows.begin(),catalog_rows.end(),
     [](const auto& row) {
       return row.key=="steam-catalog-620" && row.title=="Portal 2 (public result)" &&
              row.action=="steam-catalog-info";
     });
   if(catalog_found==catalog_rows.end()) {
     StartupError("Public Steam catalog result was not shown");return 8;
   }
   // Adding a public catalog result creates a local registration only. It must
   // persist across UI restarts without claiming an entitlement or installation.
   const auto added_test_dir=fs::temp_directory_path()/"lua-den-added-registration-ci";
   std::error_code added_error;
   fs::create_directories(added_test_dir,added_error);
   fs::remove(added_test_dir/"added-games.txt",added_error);
   fs::remove(added_test_dir/"added-games-v2.txt",added_error);
   for(const auto* file:{"added-games-v3.txt","added-games-v3.bak","added-games-refresh-v4.txt"})
     fs::remove(added_test_dir/file,added_error);
   simulation.SetSlsSourcePreferencePath(added_test_dir/"sources.ini");
   if(!simulation.action("focus:steam-catalog-add-620") || !simulation.action("cross")) {
     StartupError("Public result Add Game action failed");return 8;
   }
   // Search -> Add Game -> SLS provider discovery -> installer assessment.
   if(!simulation.action("route:library") ||
      !simulation.action("focus:added-discover-620") ||
      !simulation.action("cross")) {
     StartupError("Added Steam title cannot request SLS discovery");return 8;
   }
   const auto source_request=simulation.TakeAddedGameSourceRequest();
   simulation.action("focus:added-discover-620");
   simulation.action("cross");
   if(source_request!=std::optional<std::uint32_t>{620} ||
      simulation.TakeAddedGameSourceRequest()) {
     StartupError("Added-game discovery request not delivered exactly once");return 8;
   }
   const std::vector<playden::sls::Source> discovery_sources{
     {"first","First","https://first.example/{appid}.lua",true},
     {"second","Second","https://second.example/{appid}.lua",true}};
   const auto fetch_fixture=[](const std::string& url,std::string* payload,std::string*) {
     if(url.find("first.example")!=std::string::npos)return false;
     *payload=R"(addappid(620)
setManifestid(620, "123456789")
)";
     return true;
   };
   const auto discovered=playden::sls::ResolveManifest(*source_request,discovery_sources,fetch_fixture);
   if(!discovered.ok || discovered.source_id!="second" ||
      discovered.metadata.depots.size()!=1) {
     StartupError("Added title did not resolve fallback manifest provider");return 8;
   }
   simulation.UpdateAddedGameDiscovery(*source_request,discovered);
   if(simulation.TakeAddedGameSourceRequest()) {
     StartupError("Duplicate active discovery was queued");return 8;
   }
   const auto status_row=std::find_if(simulation.view().rows.begin(),simulation.view().rows.end(),
     [](const auto& row){return row.key=="added-discover-620";});
   if(status_row==simulation.view().rows.end() ||
      status_row->subtitle.find("depot records")==std::string::npos) {
     StartupError("SLS discovery result not visible for registered game");return 8;
   }
   const auto handoff=playden::sls::ResolveInstallMetadata(*source_request,
      discovery_sources,fetch_fixture,{});
   if(handoff.status=="matched" || !handoff.depots.empty()) {
     StartupError("Store/SLS registration incorrectly authorized a download");return 8;
   }
   Log("Steam catalog -> Add Game -> SLS discovery -> installer authorization boundary passed");
   // Seed local advisory timestamps for the registration-display fixture.
   // This does not run provider transport or change install decisions.
   {
     playden::sls::AddedGameRegistry registry;
     if(!registry.Load(added_test_dir) ||
        !registry.ApplyRefresh(620,discovered.source_id,discovered.metadata,1) ||
        !registry.Save(added_test_dir)) {
       StartupError("Unable to seed stale registration cache fixture");return 8;
     }
   }
   {
     playden::homebrew::Simulation reader(options.fixtures,{},playden::homebrew::ModelMode::Simulation);
     reader.SetSlsSourcePreferencePath(added_test_dir/"sources.ini");
     reader.action("route:library");
     const auto& rows=reader.view().rows;
     const auto match=std::find_if(rows.begin(),rows.end(),[](const auto& row) {
       return row.key=="added-game-620" && row.action=="added-game-info" &&
              row.badge=="ADDED" && row.kind==playden::homebrew::RowKind::Action;
     });
     if(match==rows.end()){
       StartupError("Manually added game failed to survive UI restart without becoming owned");return 8;
     }
     if(match->subtitle.find("Cached metadata: stale")==std::string::npos){
       StartupError("Saved registration cache age is not visible after restart");return 8;
     }
     for(const auto* scope:{"installed","favorites","imported","hidden"}){
       if(!reader.action(std::string("click:rail-")+scope)){
         StartupError("Library scope was not reachable");return 8;
       }
       for(const auto& row:reader.view().rows)
         if(row.key=="added-game-620" || row.key=="added-discover-620" || row.key=="remove-added-620"){
           StartupError("Catalog-only registration leaked into a filtered scope");return 8;
         }
     }
     if(!reader.action("click:rail-all") ||
        std::none_of(reader.view().rows.begin(),reader.view().rows.end(),
          [](const auto& row){return row.key=="added-game-620";})){
       StartupError("Catalog-only registration missing after returning to All");return 8;
     }
   }
   Log("Registration cache status and filtered library scopes passed");
   // Reconcile a registered title against injected native snapshots, not
   // against provider metadata. No transport, real files or jobs are created.
   {
     using namespace playden::homebrew;
     Simulation reader(options.fixtures,{},ModelMode::Live);
     reader.SetSlsSourcePreferencePath(added_test_dir/"sources.ini");
     // Live mode deliberately rejects synthetic route: commands. Navigate as a
     // player would instead, and verify the route before testing the snapshot.
     if(!reader.action("click-row:startup-skip") ||
        !reader.action("click-row:home-library") ||
        reader.state().navigation.route!=Route::Library){
       StartupError("Unable to enter live library for registration projection fixture");return 8;
     }
     const auto id=playden::GameId::Steam(620);
     auto shows=[&](const std::string& status) {
       const auto& rows=reader.view().rows;
       return std::any_of(rows.begin(),rows.end(),[&](const auto& row){
         return row.key=="added-game-620" && row.action=="added-game-info" &&
                row.kind==RowKind::Action && row.subtitle.find(status)!=std::string::npos;
       });
     };
     LiveInstallJob job;
     job.game_id=id;
     job.state=JobState::Downloading;
     reader.UpdateInstalls({job},{});
     if(!shows("Downloading")){StartupError("Native transfer status missing from registration");return 8;}
     if(!reader.action("click-row:added-status-620") ||
        reader.state().navigation.route!=Route::Downloads ||
        !reader.TakeInstallRequests().empty()){
       StartupError("Registration transfer navigation changed native operations");return 8;
     }
     if(!reader.action("l1") || reader.state().navigation.route!=Route::Library){
       StartupError("Unable to return from native queue to registration library");return 8;
     }
     reader.UpdateInstalls({},{{id,0,"external",false}});
     if(!shows("Storage unavailable")){StartupError("Unavailable managed installation status missing");return 8;}
     if(!reader.action("click:rail-installed") || !shows("Installed files recorded")){
       StartupError("Known managed installation missing from Installed scope");return 8;
     }
     reader.UpdateInstalls({},{});
     if(shows("Registered only")){StartupError("Removed installation remains in Installed scope");return 8;}
     if(!reader.action("click:rail-all") || !shows("Not installed")){
       StartupError("Registration lost after native installation removed");return 8;
     }
   }
   Log("Registered title native installation-state projection passed");
   // Unregister must not modify real Steam entitlements and must survive restart.
   {
     playden::homebrew::Simulation remover(options.fixtures,{},playden::homebrew::ModelMode::Simulation);
     remover.SetSlsSourcePreferencePath(added_test_dir/"sources.ini");
     remover.action("route:library");
     if(!remover.action("focus:remove-added-620")||!remover.action("cross")){
       StartupError("Manual registration removal was not reachable");return 8;
     }
   }
   {
     playden::homebrew::Simulation reader(options.fixtures,{},playden::homebrew::ModelMode::Simulation);
     reader.SetSlsSourcePreferencePath(added_test_dir/"sources.ini");
     reader.action("route:library");
     for(const auto& row:reader.view().rows)
       if(row.key=="added-game-620"){
         StartupError("Removed manual game registration survived restart");return 8;
       }
   }
   fs::remove_all(added_test_dir,added_error);
   Log("Manual game registration persistence and ownership isolation passed");
   // The previous catalog search leaves Library filtered to "Portal". Open a
   // known fixture game's details explicitly instead of assuming a visible
   // Game row exists, or relying on a stale navigation.detail_id.
   if(!simulation.action("route:library") ||
      !simulation.action("details:900002") ||
      simulation.state().navigation.route!=playden::homebrew::Route::Details ||
      !simulation.state().navigation.detail_id ||
      simulation.state().navigation.detail_id->steam_app()!=std::optional<std::uint32_t>{900002}) {
     StartupError("Could not open known Steam fixture game for fixes test");return 8;
   }
   // With no vetted catalogue, the entry must be informational only.
   const auto& detail_rows=simulation.view().rows;
   const auto fixes=std::find_if(detail_rows.begin(),detail_rows.end(),
     [](const auto& row){return row.key=="details-fixes" && row.action=="details-fixes-info";});
   if(fixes==detail_rows.end()) {
     StartupError("Game details lack the safe fixes readiness entry");return 8;
   }
   Log("Game detail fixes readiness UI smoke test passed");
   // Exercise the real native UI action dispatch and filesystem fix engine on
   // a vetted synthetic installation. Never use a Steam catalogue entry as a root.
   {
     const auto selected=simulation.state().navigation.detail_id;
     const auto app=selected ? selected->steam_app() : std::optional<std::uint32_t>{};
     if(!app){StartupError("Selected fixture game cannot exercise Steam fix flow");return 8;}
     {
       const auto fix_root=fs::temp_directory_path()/"lua-den-ui-fix-flow-ci";
       std::error_code e;
       fs::remove_all(fix_root,e);
       fs::create_directories(fix_root/"drive_c"/"game",e);
       if(e){StartupError("Cannot create curated fix UI fixture");return 8;}
       const auto target=fix_root/"drive_c"/"game"/"settings.ini";
       {std::ofstream original(target,std::ios::binary);original<<"original=1\n";}
       playden::sls::VerifiedGameRoot root{*app,fix_root,"fixture-1",true,true,true};
       playden::sls::CuratedConfigFix definition{*app,"fixture-graphics","Fixture configuration",
         "drive_c/game/settings.ini","original=2\n","fixture-1"};
       auto malformed_definition=definition;
       malformed_definition.id="../invalid";
       simulation.SetVerifiedGameFixes({{*app,root}},{definition,malformed_definition});
       simulation.tick();
       const auto row_has=[&](const std::string& key) {
         const auto& rows=simulation.view().rows;
         return std::any_of(rows.begin(),rows.end(),[&](const auto& row){return row.key==key;});
       };
       if(row_has("fix-apply-../invalid") || row_has("fix-undo-../invalid")) {
         StartupError("Invalid curated definition leaked into native UI actions");return 8;
       }
       if(!row_has("fix-apply-fixture-graphics")||!row_has("fix-undo-fixture-graphics")){
         Log("Curated UI fixture availability="+std::to_string(static_cast<int>(
           playden::sls::CheckGameFixAvailability(root,{definition})))+
           " app="+std::to_string(*app)+
           " route snapshot="+simulation.snapshot());
         for(const auto& row:simulation.view().rows)
           Log("Curated UI diagnostic row: "+row.key+" action="+row.action);
         StartupError("Curated fixes were not rendered on native game details");return 8;
       }
       if(!simulation.action("focus:fix-apply-fixture-graphics")||!simulation.action("cross")) {
         StartupError("Curated Apply action not reachable");return 8;
       }
       auto read_config=[&]() {
         std::ifstream in(target,std::ios::binary);
         return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
       };
       if(read_config()!="original=2\n"){StartupError("UI Apply did not replace configuration");return 8;}
       if(!simulation.state().fixed_cover_ids.count(*app)){
         StartupError("FIXED badge state did not follow applied disk contents");return 8;
       }
       // A fresh model instance must reconstruct FIXED from the on-disk
       // snapshot, not from a session-only in-memory flag.
       {
         playden::homebrew::Simulation reopened(options.fixtures,{},playden::homebrew::ModelMode::Simulation);
         reopened.SetVerifiedGameFixes({{*app,root}},{definition});
         if(!reopened.state().fixed_cover_ids.count(*app)) {
           StartupError("FIXED state did not survive a model restart");return 8;
         }
       }
       // A changed file must survive Unfix with the original backup intact.
       {std::ofstream edited(target,std::ios::binary|std::ios::trunc);edited<<"user-edit=1\n";}
       if(!simulation.action("focus:fix-undo-fixture-graphics")||!simulation.action("cross") ||
          read_config()!="user-edit=1\n" || !fs::exists(target.string()+".lua-den-original")){
         StartupError("UI Unfix overwrote edited user configuration");return 8;
       }
       {std::ofstream restored(target,std::ios::binary|std::ios::trunc);restored<<"original=2\n";}
       // Reopen with the same verified fixture to prove disk-backed restore state.
       simulation.SetVerifiedGameFixes({{*app,root}},{definition});
       simulation.tick();
       if(!simulation.action("focus:fix-undo-fixture-graphics")||!simulation.action("cross")||
          read_config()!="original=1\n"){
         StartupError("UI Unfix did not restore original configuration");return 8;
       }
       if(simulation.state().fixed_cover_ids.count(*app)){
         StartupError("FIXED badge remained active after Unfix");return 8;
       }
       if(fs::exists(target.string()+".lua-den-original")||
          fs::exists(target.string()+".lua-den-applied")){
         StartupError("Unfix left stale backup markers");return 8;
       }
       {
         playden::homebrew::Simulation reopened(options.fixtures,{},playden::homebrew::ModelMode::Simulation);
         reopened.SetVerifiedGameFixes({{*app,root}},{definition});
         if(reopened.state().fixed_cover_ids.count(*app)) {
           StartupError("Restored fix was incorrectly detected after restart");return 8;
         }
       }
       simulation.SetVerifiedGameFixes({},{});
       fs::remove_all(fix_root,e);
     }
   }
   // An unavailable source must never render phantom fixes or hide a valid
   // source match. Remote matches are browse-only, not executable actions.
   {
     if(!simulation.action("route:library") ||
        !simulation.action("details:900002")) {
       StartupError("Cannot reopen game detail for provider isolation test");return 8;
     }
     const auto lookup=playden::sls::DiscoverFixListingsHttp(
       900002,"Fixture Game",{}, {}, {"ryuu","perondepot","nerai"},
       [](std::string_view source,std::uint32_t,std::string_view)
           -> playden::sls::FixLookupResponse {
         if(source=="ryuu")return {404,{"Unlisted Ryuu fix"}};
         if(source=="perondepot")return {503,{"Offline mirror fix"}};
         if(source=="nerai")return {200,{"Available NERAI fix"}};
         return {0,{}};
       });
     simulation.SetFixListings(900002,lookup);
     auto present=[&](std::string_view title) {
       return std::any_of(simulation.view().rows.begin(),simulation.view().rows.end(),
                          [&](const auto& row){return row.title==title;});
     };
     if(!present("Available NERAI fix") || present("Unlisted Ryuu fix") ||
        present("Offline mirror fix")) {
       StartupError("Provider error isolation failed in native Fixes UI");return 8;
     }
     const auto found=std::find_if(simulation.view().rows.begin(),simulation.view().rows.end(),
         [](const auto& row){return row.title=="Available NERAI fix";});
     if(found==simulation.view().rows.end() || found->action!="details-fixes-info") {
       StartupError("Remote Fixes listing unexpectedly exposes installation action");return 8;
     }
     simulation.SetFixListings(900002,{});
   }
   Log("Mixed 404/503/200 native Fixes display test passed");
   Log("Curated native Fixes listing -> Apply -> Unfix smoke test passed");

   simulation.action("route:home");
   simulation.action("route:library");
   simulation.action("focus:clear-search");
   simulation.action("cross");
   Log("Public Steam Store discovery request and isolated result smoke test passed");

   // Both Hubcap and lua.tools credentials must use masked manual entry.
   if(!simulation.action("route:settings") ||
      !simulation.action("focus:settings-sls-key-luatools")){
     StartupError("lua.tools manual credential editor missing");return 8;
   }
   simulation.action("cross");
   const std::string lua_key="manual_luatools_secret_728";
   simulation.text(lua_key);
   if(simulation.snapshot().find(lua_key)!=std::string::npos){
     StartupError("lua.tools secret leaked in Settings snapshot");return 8;
   }
   simulation.action("done");
   if(simulation.snapshot().find(lua_key)!=std::string::npos){
     StartupError("lua.tools secret leaked after save");return 8;
   }
   Log("Manual lua.tools credential masking smoke test passed");
   // Local status uses only a synthetic enum; never read real tokens in this test.
   if(!simulation.action("focus:settings-luatools-local-session") || !simulation.action("cross")) {
     StartupError("Lua.tools local session status control missing");return 8;
   }
   const auto local_check=simulation.TakeLuatoolsLocalSessionCheck();
   if(!local_check || simulation.TakeLuatoolsLocalSessionCheck()) {
     StartupError("Lua.tools local check not dispatched exactly once");return 8;
   }
   simulation.UpdateLuatoolsLocalSessionCheck(*local_check,playden::sls::LocalSessionStatus::RenewalDue);
   const auto local_row=std::find_if(simulation.view().rows.begin(),simulation.view().rows.end(),
       [](const auto& row){return row.key=="settings-luatools-local-session";});
   if(local_row==simulation.view().rows.end() || local_row->value!="Saved session; renewal due") {
     StartupError("Lua.tools local session timing status missing");return 8;
   }
   simulation.UpdateLuatoolsLocalSessionCheck(*local_check,playden::sls::LocalSessionStatus::Expired);
   if(simulation.snapshot().find("Saved session expired")!=std::string::npos) {
     StartupError("Stale local session result accepted");return 8;
   }
   Log("Lua.tools local session status and stale result smoke test passed");
   // SDL mouse hitboxes resolve to click-row:<key>. Mouse and Enter must
   // activate the same Settings toggle, not merely move focus.
   if(!simulation.action("route:settings") ||
      !simulation.action("focus:settings-motion")) {
     StartupError("Settings toggle not focusable");return 8;
   }
   const bool original_motion=simulation.state().reduced_motion;
   if(!simulation.action("click-row:settings-motion") ||
      simulation.state().reduced_motion==original_motion) {
     StartupError("Mouse-style Settings toggle click did not activate");return 8;
   }
   if(!simulation.action("focus:settings-motion") ||
      !simulation.action("cross") ||
      simulation.state().reduced_motion!=original_motion) {
     StartupError("Enter/Cross did not activate focused Settings toggle");return 8;
   }
   Log("Mouse click and keyboard toggle parity smoke test passed");


   // Source rows must be focusable, selectable, and reversible without network I/O.
   if(!simulation.action("route:settings") ||
      !simulation.action("focus:settings-sls-default-0")){
     StartupError("SLSDeck source row is missing from Settings");return 8;
   }
   simulation.action("cross");
   if(!simulation.action("focus:settings-sls-default-0")){
     StartupError("Disabled source row disappeared");return 8;
   }
   simulation.action("cross");
   if(!simulation.action("focus:settings-sls-default-0")){
     StartupError("Re-enabled source row disappeared");return 8;
   }
   Log("SLSDeck provider enable/disable/enable test passed");
   // Shared model must round-trip provider preferences on both Windows and PS5.
   playden::sls::ProviderSelection sources;
   if(!sources.toggle(0) || !sources.toggle(4) ||
      sources.disabled_csv()!="morrenus,ryuu"){
     StartupError("Portable source preferences did not serialize deterministically");return 8;
   }
   playden::sls::ProviderSelection restored;
   if(!restored.load_disabled_csv(sources.disabled_csv()) ||
      restored.enabled(0) || restored.enabled(4) || !restored.enabled(1)){
     StartupError("Portable source preferences did not restore");return 8;
   }
   if(restored.load_disabled_csv("ryuu,unrecognized-source") ||
      restored.enabled(0) || restored.enabled(4)){
     StartupError("Invalid source preference input changed the saved selection");return 8;
   }
   Log("Cross-platform source preference serialization test passed");
   const auto preference_test=fs::temp_directory_path()/"sls-den-provider-preferences-ci.ini";
   std::error_code preference_error;
   fs::remove(preference_test,preference_error);
   if(!playden::sls::SaveSelection(preference_test,sources) ||
      !playden::sls::LoadSelection(preference_test,&restored) ||
      restored.disabled_csv()!=sources.disabled_csv()){
      StartupError("Provider source preference file round-trip failed");return 8;
   }
   fs::remove(preference_test,preference_error);
   Log("Portable provider preference disk round-trip test passed");
   const auto ui_preference_path=fs::temp_directory_path()/"sls-den-source-ui-restart-ci.ini";
   fs::remove(ui_preference_path,preference_error);
   {
      playden::homebrew::Simulation writer(options.fixtures,{},playden::homebrew::ModelMode::Simulation);
      writer.SetSlsSourcePreferencePath(ui_preference_path);
      if(!writer.action("route:settings") ||
         !writer.action("focus:settings-sls-default-0")) {
         StartupError("Could not focus persisted source setting");return 8;
      }
      writer.action("cross");
   }
   {
      playden::homebrew::Simulation reader(options.fixtures,{},playden::homebrew::ModelMode::Simulation);
      reader.SetSlsSourcePreferencePath(ui_preference_path);
      reader.action("route:settings");
      const auto& rows=reader.view().rows;
      const auto row=std::find_if(rows.begin(),rows.end(),
         [](const auto& item){return item.key=="settings-sls-default-0";});
      if(row==rows.end() || row->value!="Disabled") {
         StartupError("Source preference did not survive a new UI process");return 8;
      }
   }
   fs::remove(ui_preference_path,preference_error);
   Log("Provider preference restart persistence test passed");

   if(!simulation.action("route:settings") ||
      !simulation.action("focus:settings-sls-probe")){
      StartupError("Offline source discovery control is missing");return 8;
   }
   simulation.action("cross");
   if(!simulation.action("focus:settings-sls-probe") ||
      simulation.view().rows.empty()){
      StartupError("Fixture manifest discovery did not return to Settings");return 8;
   }
   // The fixture-only resolver should select Sushi after Ryuu's synthetic miss.
   const auto& discovery_view=simulation.view();
   const auto probe=std::find_if(discovery_view.rows.begin(),discovery_view.rows.end(),
      [](const auto& row){return row.key=="settings-sls-probe";});
   if(probe==discovery_view.rows.end() || probe->value.find("sushi")==std::string::npos){
      StartupError("Fixture manifest discovery did not validate provider fallback");return 8;
   }
   Log("Offline fixture-based source discovery test passed");
   // Provider diagnostics are shared between Windows and PS5, and never expose keys.
   const auto before_key=playden::sls::DiagnoseProviders(playden::sls::ProviderSelection{},{});
   if(before_key.size()!=5 || before_key[4].status!="missing_key" ||
      before_key[1].status!="ready"){
      StartupError("Source diagnostics failed missing-key/ready classification");return 8;
   }
   playden::sls::ProviderSelection disabled_provider;
   disabled_provider.toggle(4);
   const auto after_toggle=playden::sls::DiagnoseProviders(disabled_provider,{"moapikey"});
   if(after_toggle[4].status!="disabled"){
      StartupError("Source diagnostics ignored disabled provider");return 8;
   }
   disabled_provider.toggle(4);
   const auto after_credential=playden::sls::DiagnoseProviders(disabled_provider,{"moapikey"});
   if(after_credential[4].status!="credential_configured"){
      StartupError("Source diagnostics failed configured-key classification");return 8;
   }
   Log("Portable provider diagnostics classification test passed");
   // Credential-aware discovery must keep keys separate from URL templates.
   // All transport results here are synthetic; no network traffic is permitted.
   playden::sls::ProviderSelection only_morrenus;
   for(std::size_t i=0;i<4;++i)only_morrenus.toggle(i);
   constexpr const char* fixture_key="fixture-morrenus-secret-not-for-logs";
   int credential_requests=0;
   auto keyed_fetch=[&](const std::string& provider,const std::string& url,
                        std::uint32_t appid,std::string_view credential,
                        std::string* payload,std::string*){
      ++credential_requests;
      if(provider!="morrenus" || appid!=480 ||
         url.find("<moapikey>")==std::string::npos ||
         credential!=fixture_key) return false;
      *payload="addappid(480)\nsetManifestid(480, \"123456789\")\n";
      return true;
   };
   auto missing_key_resolution=playden::sls::DiscoverManifestWithCredentials(
       480,only_morrenus,{},keyed_fetch);
   if(missing_key_resolution.ok || credential_requests!=0 ||
      missing_key_resolution.attempts.back().status!="missing_key"){
      StartupError("Credential-less source was incorrectly fetched");return 8;
   }
   auto resolution=playden::sls::DiscoverManifestWithCredentials(
       480,only_morrenus,
       [](std::string_view key,std::string* out){
          if(key!="moapikey")return false;
          *out="fixture-morrenus-secret-not-for-logs";
          return true;
       },keyed_fetch);
   if(!resolution.ok || resolution.source_id!="morrenus" ||
      resolution.metadata.depots.size()!=1 || credential_requests!=1){
      StartupError("Credential-aware fixture resolution failed");return 8;
   }
   auto invalid_payload=playden::sls::DiscoverManifestWithCredentials(
       480,only_morrenus,
       [](std::string_view,std::string* out){*out="some-fixture-key";return true;},
       [](const std::string&,const std::string&,std::uint32_t,std::string_view,
          std::string* payload,std::string*){*payload="not a manifest";return true;});
   if(invalid_payload.ok || invalid_payload.attempts.back().status!="invalid_manifest"){
      StartupError("Invalid manifest wasn't rejected by credential resolver");return 8;
   }
   Log("Credential-aware manifest resolver fixture tests passed");









   // Shared install queue acceptance tests reuse the exact mouse click-row actions.
   {
     using namespace playden::homebrew;
     Simulation queue(options.fixtures,{},ModelMode::Simulation);
     const auto job=[&](std::string_view id)->const Job* {
       for(const auto& j:queue.state().jobs)if(j.id==id)return &j;
       return nullptr;
     };
     const auto row=[&](std::string_view key)->bool {
       for(const auto& r:queue.view().rows)if(r.key==key && r.enabled)return true;
       return false;
     };
     if(!queue.scenario("default") || !queue.action("route:downloads") ||
        !queue.action("click-row:job-job-1")){
       StartupError("Shared queue card failed mouse-style activation");return 8;
     }
     if(row("job-pause-job-1") && !queue.action("click-row:job-pause-job-1")){
       StartupError("Shared pause action failed mouse-style activation");return 8;
     }
     queue.tick(5);
     if(!job("job-1") || job("job-1")->state!=JobState::Paused ||
        !queue.action("click-row:job-job-1") ||
        !queue.action("click-row:job-resume-job-1")){
       StartupError("Shared download pause/resume control failed");return 8;
     }
     const auto previous=job("job-1")->completed_bytes;
     queue.tick(30);
     if(!job("job-1") || job("job-1")->completed_bytes<=previous){
       StartupError("Shared download progress did not update model");return 8;
     }
     // A scenario changes the existing model rather than guaranteeing a fresh
     // queue. Exercise cancellation and recovery in independent instances.
     {
       Simulation cancel_queue(options.fixtures,{},ModelMode::Simulation);
       if(!cancel_queue.scenario("default") ||
          !cancel_queue.action("route:downloads") ||
          !cancel_queue.action("click-row:job-job-1") ||
          !cancel_queue.action("click-row:job-cancel-job-1")) {
         StartupError("Fresh download cancellation action is not clickable");return 8;
       }
       if(cancel_queue.state().navigation.focus_key!="cancel") {
         StartupError("Download cancellation confirmation did not default to decline");return 8;
       }
       cancel_queue.action("circle");
       const auto& jobs=cancel_queue.state().jobs;
       const auto found=std::find_if(jobs.begin(),jobs.end(),
         [](const Job& item){return item.id=="job-1";});
       if(found==jobs.end() || found->state==JobState::Cancelled) {
         StartupError("Declined cancellation changed the download job");return 8;
       }
     }
     {
       // A second fresh fixture verifies the affirmative path separately:
       // accepting the destructive confirmation must cancel only its job.
       Simulation confirm_queue(options.fixtures,{},ModelMode::Simulation);
       if(!confirm_queue.scenario("default") ||
          !confirm_queue.action("route:downloads") ||
          !confirm_queue.action("click-row:job-job-1") ||
          !confirm_queue.action("click-row:job-cancel-job-1") ||
          !confirm_queue.action("click-row:confirm-destructive")) {
         StartupError("Confirm download cancellation action is not clickable");return 8;
       }
       const auto& jobs=confirm_queue.state().jobs;
       const auto found=std::find_if(jobs.begin(),jobs.end(),
         [](const Job& item){return item.id=="job-1";});
       if(found==jobs.end() || found->state!=JobState::Cancelled) {
         StartupError("Confirmed cancellation did not cancel the selected download");return 8;
       }
     }
     {
       Simulation recovery(options.fixtures,{},ModelMode::Simulation);
       if(!recovery.scenario("restart-recovery") ||
          !recovery.action("route:downloads")) {
         StartupError("Interrupted transfer fixture did not initialize");return 8;
       }
       const auto recovery_job=[&]() -> const Job* {
         for(const auto& item:recovery.state().jobs)
           if(item.id=="job-1")return &item;
         return nullptr;
       };
       if(!recovery_job() || recovery_job()->state==JobState::Downloaded ||
          !recovery.action("click-row:job-job-1") ||
          !recovery.action("click-row:job-resume-job-1") ||
          !recovery_job() || recovery_job()->state!=JobState::Downloading) {
         StartupError("Shared interrupted transfer recovery failed");return 8;
       }
     }
     {
       // Exercise the same destructive confirmation through controller-style
       // navigation, not a direct mouse row activation.
       Simulation controller_queue(options.fixtures,{},ModelMode::Simulation);
       if(!controller_queue.scenario("default") ||
          !controller_queue.action("route:downloads") ||
          !controller_queue.action("click-row:job-job-1") ||
          !controller_queue.action("click-row:job-cancel-job-1") ||
          !controller_queue.action("down") ||
          controller_queue.state().navigation.focus_key!="confirm-destructive" ||
          !controller_queue.action("cross")) {
         StartupError("Controller download cancellation confirmation failed");return 8;
       }
       const auto& jobs=controller_queue.state().jobs;
       const auto found=std::find_if(jobs.begin(),jobs.end(),
         [](const Job& item){return item.id=="job-1";});
       if(found==jobs.end() || found->state!=JobState::Cancelled) {
         StartupError("Controller-confirmed cancellation did not cancel download");return 8;
       }
     }
     {
       // Circle must dismiss the destructive confirmation without mutating the
       // download, and must restore navigation to the originating action menu.
       Simulation controller_decline(options.fixtures,{},ModelMode::Simulation);
       if(!controller_decline.scenario("default") ||
          !controller_decline.action("route:downloads") ||
          !controller_decline.action("click-row:job-job-1") ||
          !controller_decline.action("click-row:job-cancel-job-1") ||
          controller_decline.state().navigation.modals.empty() ||
          controller_decline.state().navigation.modals.back().id!="confirmation" ||
          !controller_decline.action("down") ||
          controller_decline.state().navigation.focus_key!="confirm-destructive" ||
          !controller_decline.action("circle")) {
         StartupError("Controller decline of download cancellation failed");return 8;
       }
       const auto& jobs=controller_decline.state().jobs;
       const auto found=std::find_if(jobs.begin(),jobs.end(),
         [](const Job& item){return item.id=="job-1";});
       if(found==jobs.end() || found->state==JobState::Cancelled ||
          (!controller_decline.state().navigation.modals.empty() &&
           controller_decline.state().navigation.modals.back().id=="confirmation")) {
         StartupError("Controller Circle did not dismiss confirmation safely");return 8;
       }
     }
     {
       // After declining, the same job must still allow the user to reopen
       // cancellation and confirm it. This catches stale modal/focus state.
       Simulation retry_cancel(options.fixtures,{},ModelMode::Simulation);
       if(!retry_cancel.scenario("default") ||
          !retry_cancel.action("route:downloads") ||
          !retry_cancel.action("click-row:job-job-1") ||
          !retry_cancel.action("click-row:job-cancel-job-1") ||
          !retry_cancel.action("circle")) {
         StartupError("Cancel/retry fixture setup failed");return 8;
       }
       if(retry_cancel.state().navigation.modals.empty() ||
          retry_cancel.state().navigation.modals.back().id!="job-actions" ||
          !retry_cancel.action("click-row:job-cancel-job-1") ||
          !retry_cancel.action("down") ||
          retry_cancel.state().navigation.focus_key!="confirm-destructive" ||
          !retry_cancel.action("cross")) {
         StartupError("Cancellation cannot be reopened after controller decline");return 8;
       }
       const auto& jobs=retry_cancel.state().jobs;
       const auto found=std::find_if(jobs.begin(),jobs.end(),
         [](const Job& item){return item.id=="job-1";});
       if(found==jobs.end() || found->state!=JobState::Cancelled) {
         StartupError("Reopened controller cancellation did not cancel selected job");return 8;
       }
     }
     Log("Shared queue progress, pause/resume, cancel and recovery and controller confirmation/decline tests passed");
   }
   Log("Five-route navigation and cross/circle action smoke test passed");
 }
 if(options.validate_assets){
   // Verify the actual renderer font files through native Unicode file handles.
   const std::array<const wchar_t*,4> fonts={
      L"barlow-regular.huifont",L"barlow-semibold.huifont",
      L"barlow-condensed-semibold.huifont",L"noto-greek-fallback.huifont"};
   for(const auto* font:fonts){
     const fs::path file=options.assets/"fonts"/font;
#ifdef _WIN32
     FILE* input=_wfopen(file.c_str(),L"rb");
#else
     FILE* input=std::fopen(Utf8Path(file).c_str(),"rb");
#endif
     if(!input){StartupError("Required renderer font could not be opened: "+Utf8Path(file));return 6;}
     const int first=std::fgetc(input);
     std::fclose(input);
     if(first==EOF){StartupError("Renderer font file is empty: "+Utf8Path(file));return 6;}
   }
   Log("Packaged renderer font files verified");
 }
 if(options.self_test){
   // Exercise the same mappings used by live keyboard input.
   const bool keyboard_mapping=
      std::string_view(LogicalKey(SDLK_RETURN))=="cross" &&
      std::string_view(LogicalKey(SDLK_SPACE))=="cross" &&
      std::string_view(LogicalKey(SDLK_ESCAPE))=="circle" &&
      std::string_view(LogicalKey(SDLK_UP))=="up";
   if(!keyboard_mapping){
     StartupError("Windows keyboard action mapping regression");
     return 7;
   }
   Log("Keyboard action mapping self-test passed");
   auto data=simulation.snapshot();
   if(data.empty()){StartupError("Simulation snapshot was empty");return 3;}
   Log("Simulation self-test passed");
   std::puts("PASS: native Windows Playden offline simulation initialized");
   return 0;
 }
 Log("Initializing SDL video and controllers");
 SDL_SetMainReady();
 if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER)!=0){
   std::fprintf(stderr,"SDL init failed: %s\n",SDL_GetError());return 1;
 }
 SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,4);
 SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,1);
 SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
 SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS,SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
 SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
 Log("Creating OpenGL 4.1 window and context");
 SDL_Window* window=SDL_CreateWindow(
#ifdef PLAYDEN_WINDOWS_PUBLIC_CATALOG
      "Lua Den - Playden Online Store Preview",
#else
      "Lua Den - Playden Offline Preview",
#endif

   SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,options.width,options.height,
   SDL_WINDOW_OPENGL|SDL_WINDOW_RESIZABLE|(options.headless?SDL_WINDOW_HIDDEN:SDL_WINDOW_SHOWN));
 SDL_GLContext context=window?SDL_GL_CreateContext(window):nullptr;
 if(!window||!context){
   std::fprintf(stderr,"OpenGL 4.1 unavailable: %s\n",SDL_GetError());
   if(context)SDL_GL_DeleteContext(context);
   if(window)SDL_DestroyWindow(window);
   SDL_Quit();return 1;
 }
#ifdef _WIN32
 Log("Initializing GLEW OpenGL entry points");
 glewExperimental = GL_TRUE;
 const GLenum glew_result = glewInit();
 if (glew_result != GLEW_OK) {
   std::fprintf(stderr,"OpenGL entry-point loading failed: %s\n",glewGetErrorString(glew_result));
   SDL_GL_DeleteContext(context); SDL_DestroyWindow(window); SDL_Quit(); return 1;
 }
 glGetError(); // GLEW may leave GL_INVALID_ENUM on core-profile contexts.
#endif
 SDL_GL_SetSwapInterval(options.headless?0:1);
 hui::gfx::set_glsl_prefix("#version 410 core\n");
 int exit_code=0;
 try{
   const auto* gl_vendor=reinterpret_cast<const char*>(glGetString(GL_VENDOR));
 const auto* gl_renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));
 const auto* gl_version=reinterpret_cast<const char*>(glGetString(GL_VERSION));
 Log(std::string("OpenGL vendor: ")+(gl_vendor?gl_vendor:"unknown"));
 Log(std::string("OpenGL renderer: ")+(gl_renderer?gl_renderer:"unknown"));
 Log(std::string("OpenGL version: ")+(gl_version?gl_version:"unknown"));
 Log("Constructing Playden renderer");
   playden::homebrew::Render renderer(options.assets);
   Log("Renderer constructed, entering UI loop");
   bool running=true;
   bool first_frame=true;
   SDL_GameController* controller=nullptr;
   int stick_x=0,stick_y=0;
   std::string last_hover_action;
   auto open_controller=[&](){
     if(controller)return;
     for(int i=0;i<SDL_NumJoysticks();++i)
       if(SDL_IsGameController(i)){
         controller=SDL_GameControllerOpen(i);
         if(controller){Log("SDL gamepad connected");break;}
       }
   };
   open_controller();
   SDL_StartTextInput();
   const auto start=std::chrono::steady_clock::now();
   auto prev=start;
   while(running){
     SDL_Event e{};
     while(SDL_PollEvent(&e)){
       if(e.type==SDL_QUIT)running=false;
       else if(e.type==SDL_KEYDOWN && !e.key.repeat){
         if(const auto* action=LogicalKey(e.key.keysym.sym))simulation.action(action);
       }else if(e.type==SDL_MOUSEMOTION){
         int window_w=0,window_h=0;
         SDL_GetWindowSize(window,&window_w,&window_h);
         if(window_w>0 && window_h>0){
           const float px=static_cast<float>(e.motion.x)*1920.0f/window_w;
           const float py=static_cast<float>(e.motion.y)*1080.0f/window_h;
           if(const auto action=renderer.hover_test(px,py)){
             // A hover moves selection; it never activates a game or clicks a control.
             if(*action!=last_hover_action){
               simulation.action(*action);
               last_hover_action=*action;
             }
           }else last_hover_action.clear();
         }
       }else if(e.type==SDL_MOUSEWHEEL){
         // Cover shelves are horizontal; vertical wheel remains vertical on other screens.
         // Shift+wheel always moves horizontally. Native horizontal wheel/trackpad
         // deltas also move between covers, including when the wheel is diagonal.
         const auto& state=simulation.state();
         const bool on_home=state.navigation.route==playden::homebrew::Route::Home &&
                            state.navigation.modals.empty();
         const bool horizontal=(SDL_GetModState() & KMOD_SHIFT)!=0;
         const int dx=e.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-e.wheel.x:e.wheel.x;
         const int dy=e.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-e.wheel.y:e.wheel.y;
         auto wheel_actions=[&](int delta,const char* positive,const char* negative){
           for(int n=0;n<std::min(6,std::abs(delta));++n)
             simulation.action(delta>0?positive:negative);
         };
         if(dx!=0)wheel_actions(dx,"right","left");
         if(dy!=0) {
           if(horizontal || on_home)wheel_actions(dy,"left","right");
           else wheel_actions(dy,"up","down");
         }
       }else if(e.type==SDL_MOUSEBUTTONDOWN && e.button.button==SDL_BUTTON_LEFT){
         int window_w=0,window_h=0;
         SDL_GetWindowSize(window,&window_w,&window_h);
         if(window_w>0 && window_h>0){
           const float px=static_cast<float>(e.button.x)*1920.0f/window_w;
           const float py=static_cast<float>(e.button.y)*1080.0f/window_h;
           // Use hitboxes from the last rendered frame; no hardcoded mouse regions.
           if(auto action=renderer.hit_test(px,py)) {
             const bool changed=simulation.action(*action);
             if(!changed) Log("Mouse click ignored: "+*action);
           }
         }
       }else if(e.type==SDL_CONTROLLERDEVICEADDED)open_controller();
       else if(e.type==SDL_CONTROLLERDEVICEREMOVED){
         if(controller && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller))==e.cdevice.which){
           SDL_GameControllerClose(controller);controller=nullptr;
           stick_x=stick_y=0;
           open_controller();
         }
       }else if(e.type==SDL_CONTROLLERAXISMOTION && controller &&
                 e.caxis.which==SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller))){
         const auto axis=static_cast<SDL_GameControllerAxis>(e.caxis.axis);
         if(axis==SDL_CONTROLLER_AXIS_LEFTX || axis==SDL_CONTROLLER_AXIS_LEFTY){
           // Dead-zone plus edge triggering: one navigation step per tilt,
           // rather than hundreds of actions per SDL axis event.
           const int direction=e.caxis.value>16000?1:e.caxis.value< -16000?-1:0;
           int& previous=axis==SDL_CONTROLLER_AXIS_LEFTX?stick_x:stick_y;
           if(direction!=previous && direction!=0)
             simulation.action(axis==SDL_CONTROLLER_AXIS_LEFTX
                 ?(direction>0?"right":"left")
                 :(direction>0?"down":"up"));
           previous=direction;
         }
       }else if(e.type==SDL_CONTROLLERBUTTONDOWN){
         const auto button=static_cast<SDL_GameControllerButton>(e.cbutton.button);
         const char* action=nullptr;
         switch(button){
           case SDL_CONTROLLER_BUTTON_A:action="cross";break;
           case SDL_CONTROLLER_BUTTON_B:action="circle";break;
           case SDL_CONTROLLER_BUTTON_X:action="square";break;
           case SDL_CONTROLLER_BUTTON_Y:action="triangle";break;
           case SDL_CONTROLLER_BUTTON_DPAD_UP:action="up";break;
           case SDL_CONTROLLER_BUTTON_DPAD_DOWN:action="down";break;
           case SDL_CONTROLLER_BUTTON_DPAD_LEFT:action="left";break;
           case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:action="right";break;
           case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:action="l1";break;
           case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:action="r1";break;
           case SDL_CONTROLLER_BUTTON_START:action="options";break;
           default:break;
         }
         if(action)simulation.action(action);
       }else if(e.type==SDL_TEXTINPUT)simulation.text(e.text.text);
     }
     const auto now=std::chrono::steady_clock::now();
     const float dt=std::chrono::duration<float>(now-prev).count();
     prev=now;
     SDL_GL_GetDrawableSize(window,&options.width,&options.height);
#ifdef PLAYDEN_WINDOWS_PUBLIC_CATALOG
     if(catalog_worker) {
       if(auto query=simulation.TakeSteamCatalogSearchRequest()) {
         catalog_worker->Search(*query);
       }
       if(auto result=catalog_worker->Poll()) {
         if(result->ok) simulation.UpdateSteamCatalogResults(result->query,std::move(result->page));
         else simulation.FailSteamCatalogSearch(result->query);
       }
     }
#endif
     if(auto app=simulation.TakeAddedGameSourceRequest()) {
#ifdef PLAYDEN_WINDOWS_PUBLIC_CATALOG
       if(catalog_worker) catalog_worker->Discover(*app,simulation.SelectedSlsSources());
       else simulation.UpdateAddedGameSourceStatus(*app,"Source discovery transport unavailable");
#else
       simulation.UpdateAddedGameSourceStatus(*app,
         "Offline preview · Use online preview to check configured SLS sources");
#endif
     }
     if(auto generation=simulation.TakeLuatoolsLocalSessionCheck())
       simulation.UpdateLuatoolsLocalSessionCheck(*generation,playden::sls::InspectStoredLuatoolsSession());
     if(auto generation=simulation.TakeHubcapAccountCheck()) {
#ifdef PLAYDEN_WINDOWS_PUBLIC_CATALOG
       if(catalog_worker)catalog_worker->CheckAccount(*generation);
       else simulation.UpdateHubcapAccountCheck(*generation,{playden::sls::HubcapStatus::Unavailable});
#else
       simulation.UpdateHubcapAccountCheck(*generation,{playden::sls::HubcapStatus::Unavailable});
#endif
     }
#ifdef PLAYDEN_WINDOWS_PUBLIC_CATALOG
     if(catalog_worker) {
       if(auto account=catalog_worker->PollAccount())
         simulation.UpdateHubcapAccountCheck(account->generation,account->status);
       if(auto outcome=catalog_worker->PollDiscovery()) {
         simulation.UpdateAddedGameDiscovery(outcome->app_id,outcome->resolution);
       }
     }
#endif
     simulation.tick();
     renderer.draw(simulation,options.width,options.height,
         std::clamp(dt,0.001f,0.1f));
     SDL_GL_SwapWindow(window);
     if(first_frame){ Log("First UI frame presented"); first_frame=false; }
     if(options.headless){
       if(!options.capture.empty()&&!renderer.capture_png(options.capture,options.width,options.height))
         exit_code=4;
       running=false;
     }
     if(!options.headless)SDL_Delay(8);
   }
   if(controller)SDL_GameControllerClose(controller);
   SDL_StopTextInput();
 }catch(const std::exception& error) {
   Log(std::string("ERROR: Renderer/UI exception: ")+error.what());
   StartupError(std::string("Renderer initialization failed: ")+error.what());
   std::fprintf(stderr,"Playden offline UI: %s\n",error.what());exit_code=1;
 }catch(...) {
   Log("ERROR: Unknown renderer/UI exception");
   exit_code=1;
 }
 if(!options.snapshot.empty()){
   #ifdef _WIN32
   std::FILE* file=_wfopen(options.snapshot.c_str(),L"wb");
#else
   std::FILE* file=std::fopen(Utf8Path(options.snapshot).c_str(),"wb");
#endif
   if(!file)exit_code=5;
   else{
     const auto data=simulation.snapshot();
     if(std::fwrite(data.data(),1,data.size(),file)!=data.size())exit_code=5;
     std::fclose(file);
   }
 }
 SDL_GL_DeleteContext(context);
 SDL_DestroyWindow(window);
 SDL_Quit();
 Log("Exiting with status "+std::to_string(exit_code));
 return exit_code;
 } catch(const std::exception& error) {
   StartupError(std::string("Startup exception: ")+error.what());
   return 1;
 } catch(...) {
   StartupError("Unknown startup exception");
   return 1;
 }
}
