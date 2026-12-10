#include "sls/added_game_registry.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <iterator>
#include <sstream>
#include <string>
#include <iomanip>
#include <vector>
#include <map>
#if !defined(_WIN32)
#include <unistd.h>
#endif
using namespace playden::sls;
static void Check(bool ok,const char* msg){if(!ok){std::cerr<<"FAIL: "<<msg<<"\n";std::exit(1);}}

static std::string Slurp(const std::filesystem::path& file) {
  std::ifstream in(file,std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
}
static void WriteFile(const std::filesystem::path& file,const std::string& body) {
  std::ofstream out(file,std::ios::binary|std::ios::trunc);
  out<<body;
}
static ManifestMetadata Meta(std::uint32_t app,std::uint64_t gid) {
  ManifestMetadata metadata;
  metadata.app_id=app;
  metadata.depots={{app+1,gid,true,512}};
  return metadata;
}
// Deterministic freshness/refresh tests: explicit `now` values, synthetic metadata,
// temporary directories only. Nothing here touches a network, an install or a licence.
static void RunFreshnessTests() {
  constexpr std::uint64_t kDay=24ull*60*60;
  constexpr std::uint64_t t0=1700000000;
  const FreshnessPolicy week;   // default: 7 days
  const auto root=std::filesystem::temp_directory_path()/"sls-registry-freshness-ci";
  std::error_code ec;
  std::filesystem::remove_all(root,ec);
  std::filesystem::create_directories(root,ec);
  Check(!ec,"freshness temp directory");

  // Pure evaluation: missing, boundaries, rollback, custom policy.
  AddedGameRecord record;
  Check(EvaluateFreshness(record,t0,week)==MetadataFreshness::kNeverRefreshed &&
        MetadataNeedsRefresh(MetadataFreshness::kNeverRefreshed),"missing timestamp needs refresh");
  record.refresh.refreshed_at=t0;
  Check(EvaluateFreshness(record,t0,week)==MetadataFreshness::kFresh,"age zero is fresh");
  Check(EvaluateFreshness(record,t0+7*kDay,week)==MetadataFreshness::kFresh &&
        !MetadataNeedsRefresh(MetadataFreshness::kFresh),"age equal to max is still fresh");
  Check(EvaluateFreshness(record,t0+7*kDay+1,week)==MetadataFreshness::kStale &&
        MetadataNeedsRefresh(MetadataFreshness::kStale),"one second past max is stale");
  Check(EvaluateFreshness(record,t0-1,week)==MetadataFreshness::kClockRollback &&
        MetadataNeedsRefresh(MetadataFreshness::kClockRollback),"clock rollback needs refresh");
  Check(EvaluateFreshness(record,0,week)==MetadataFreshness::kClockRollback,"now=0 is a rollback");
  Check(EvaluateFreshness(record,t0+61,FreshnessPolicy{60})==MetadataFreshness::kStale &&
        EvaluateFreshness(record,t0+60,FreshnessPolicy{60})==MetadataFreshness::kFresh,
        "custom max age");
  record.refresh.refreshed_at=UINT64_MAX;
  Check(EvaluateFreshness(record,t0,week)==MetadataFreshness::kClockRollback &&
        EvaluateFreshness(record,UINT64_MAX,FreshnessPolicy{UINT64_MAX})==MetadataFreshness::kFresh,
        "extreme timestamps do not overflow");

  // Legacy entries (v2 and v3 files) load as never-refreshed and can be refreshed.
  WriteFile(root/"added-games-v2.txt","SLS-ADDED-GAMES 2\n620 \"Portal 2\" \"legacy-provider\" 1\n621 123456 1\n");
  AddedGameRegistry legacy;
  Check(legacy.Load(root)&&legacy.Find(620)&&legacy.Find(620)->refresh.refreshed_at==0&&
        legacy.Find(620)->refresh.last_attempt_at==0&&legacy.Find(620)->refresh.consecutive_failures==0&&
        legacy.Freshness(620,t0)==MetadataFreshness::kNeverRefreshed,"v2 entry is never-refreshed");
  Check(legacy.ApplyRefresh(620,"sushi",Meta(620,777),t0)&&
        legacy.Freshness(620,t0+kDay)==MetadataFreshness::kFresh&&
        legacy.Find(620)->metadata.depots[0].manifest_gid==777,"v2 entry can be refreshed");
  Check(legacy.Save(root)&&Slurp(root/"added-games-v3.txt").rfind("SLS-ADDED-GAMES 3\n",0)==0&&
        Slurp(root/"added-games-refresh-v4.txt").rfind("SLS-ADDED-GAMES-REFRESH 1 ",0)==0,
        "save writes a revision-3 registry file plus a refresh sidecar");
  std::filesystem::remove(root/"added-games-v2.txt",ec);
  for(const std::string eol : {"\n","\r\n"}) {
    WriteFile(root/"added-games-v3.txt","SLS-ADDED-GAMES 3"+eol+"620 \"Portal 2\" \"sushi\" 1"+eol+"621 123456 1 4096"+eol+
              "730 \"Example Game\" \"\" 0"+eol);
    AddedGameRegistry v3;
    Check(v3.Load(root)&&v3.entries().size()==2&&
          v3.Freshness(620,t0)==MetadataFreshness::kNeverRefreshed&&
          v3.Freshness(730,t0)==MetadataFreshness::kNeverRefreshed&&
          v3.AppsNeedingRefresh(t0)==std::vector<std::uint32_t>({620,730}),
          "v3 entries load as never-refreshed (LF/CRLF)");
    Check(v3.RefreshAndCommit(620,"sushi",Meta(620,888),t0,root)==RefreshResult::kRefreshed&&
          v3.Freshness(620,t0)==MetadataFreshness::kFresh&&
          v3.AppsNeedingRefresh(t0)==std::vector<std::uint32_t>({730}),"v3 -> v4 migration by refresh");
    AddedGameRegistry reread;
    Check(reread.Load(root)&&reread.Find(620)->refresh.refreshed_at==t0&&
          reread.Find(730)->refresh.refreshed_at==0&&reread.Find(620)->metadata.depots[0].manifest_gid==888&&
          reread.Find(620)->metadata.depots[0].declared_manifest_bytes==512,"migrated registry survives restart");
  }

  // Round trip of every refresh field across a restart.
  AddedGameRegistry registry;
  Check(registry.Upsert(10,"Synthetic A")&&registry.Upsert(20,"Synthetic B")&&registry.Upsert(30,"Synthetic C"),
        "register synthetic games");
  Check(registry.ApplyRefresh(10,"sushi",Meta(10,1),t0)&&registry.ApplyRefresh(20,"sushi",Meta(20,2),t0-30*kDay),
        "refresh two registrations");
  Check(registry.RecordRefreshFailure(20,t0)&&registry.RecordRefreshFailure(20,t0+5)&&
        registry.Find(20)->refresh.consecutive_failures==2&&registry.Find(20)->refresh.last_attempt_at==t0+5&&
        registry.Find(20)->refresh.refreshed_at==t0-30*kDay,"failures counted, success time kept");
  Check(!registry.RecordRefreshFailure(99,t0)&&!registry.Find(99),"failure for unregistered app creates nothing");
  Check(registry.Save(root),"save refresh state");
  AddedGameRegistry restarted;
  Check(restarted.Load(root)&&restarted.Find(10)->refresh.refreshed_at==t0&&
        restarted.Find(20)->refresh.consecutive_failures==2&&restarted.Find(20)->refresh.last_attempt_at==t0+5&&
        restarted.Find(20)->refresh.refreshed_at==t0-30*kDay&&restarted.Find(30)->refresh.refreshed_at==0,
        "refresh state restored exactly");
  Check(restarted.AppsNeedingRefresh(t0+kDay)==std::vector<std::uint32_t>({20,30}),
        "stale and never-refreshed apps listed in app-id order");
  // Decision: rollback stays "untrusted" (classified, cached data retained) but is not turned
  // into a refresh request on every poll: app 10's last attempt (t0) lies in the future of
  // now=t0-1, and app 20's failed attempt (t0+5) also lies in the future and is backing off,
  // so only the never-refreshed app (30) is due.
  Check(restarted.Freshness(10,t0-1)==MetadataFreshness::kClockRollback&&
        restarted.AppsNeedingRefresh(t0-1)==std::vector<std::uint32_t>({30}),
        "rollback after restart is retained but not re-requested while the clock is unstable");
  Check(!restarted.Freshness(99,t0),"unregistered app has no freshness");
  Check(restarted.RefreshAndCommit(10,"sushi",Meta(10,3),t0-1,root)==RefreshResult::kRefreshed&&
        restarted.Freshness(10,t0-1)==MetadataFreshness::kFresh,"successful refresh repairs rolled-back clock");
  Check(restarted.RefreshAndCommit(99,"sushi",Meta(99,1),t0,root)==RefreshResult::kNotRegistered&&
        !restarted.Find(99),"refresh never registers a game");

  // Failed refresh retains the prior snapshot and its timestamp, and records the failure.
  AddedGameRegistry before;
  Check(before.Load(root),"reload before failed refresh");
  const auto prior=*before.Find(20);
  const auto stored=Slurp(root/"added-games-v3.txt");
  const auto stored_sidecar=Slurp(root/"added-games-refresh-v4.txt");
  ManifestMetadata bad=Meta(20,0);   // no manifest gid: provider returned nothing usable
  Check(before.RefreshAndCommit(20,"other",bad,t0+kDay,root)==RefreshResult::kRejected,"invalid refresh rejected");
  const auto* kept=before.Find(20);
  Check(kept->source_id==prior.source_id&&kept->metadata.depots[0].manifest_gid==2&&
        kept->refresh.refreshed_at==prior.refresh.refreshed_at&&
        kept->refresh.consecutive_failures==3&&kept->refresh.last_attempt_at==t0+kDay,
        "rejected refresh keeps snapshot, counts failure");
  AddedGameRegistry after_failure;
  Check(after_failure.Load(root)&&after_failure.Find(20)->refresh.consecutive_failures==3&&
        after_failure.Find(20)->metadata.depots[0].manifest_gid==2&&
        after_failure.Find(20)->source_id=="sushi"&&after_failure.Find(10)->refresh.refreshed_at==t0-1,
        "failure state persisted, metadata intact after restart");
  AddedGameRegistry pure=before;
  Check(!pure.ApplyRefresh(20,"x",Meta(21,5),t0)&&!pure.ApplyRefresh(20,"",Meta(20,5),t0)&&
        !pure.ApplyRefresh(20,"x",Meta(20,5),0)&&!pure.ApplyRefresh(99,"x",Meta(99,5),t0)&&
        pure.Find(20)->refresh.consecutive_failures==3&&pure.Find(20)->metadata.depots[0].manifest_gid==2,
        "ApplyRefresh validation is all-or-nothing");
  Check(before.RefreshAndCommit(20,"sushi",Meta(20,9),t0+2*kDay,root)==RefreshResult::kRefreshed&&
        before.Find(20)->refresh.consecutive_failures==0&&before.Find(20)->refresh.refreshed_at==t0+2*kDay&&
        before.Find(20)->refresh.last_attempt_at==t0+2*kDay,"success clears failure streak");

  // Untimed discovery (legacy API) discards a now-misleading timestamp.
  AddedGameRegistry untimed=before;
  Check(untimed.ApplyDiscovery(20,"sushi",Meta(20,10))&&
        untimed.Freshness(20,t0)==MetadataFreshness::kNeverRefreshed&&untimed.Find(20)->refresh.consecutive_failures==0,
        "untimed ApplyDiscovery resets refresh state");

  // A failed save leaves the previous file and the in-memory registry intact.
  const auto good_file=Slurp(root/"added-games-v3.txt");
  AddedGameRegistry live;
  Check(live.Load(root),"load before blocked save");
  const auto before_gid=live.Find(20)->metadata.depots[0].manifest_gid;
  std::filesystem::create_directory(root/"added-games-v3.tmp",ec);   // blocks the temp file
  Check(!ec,"block temp path");
  Check(live.RefreshAndCommit(20,"sushi",Meta(20,12345),t0+3*kDay,root)==RefreshResult::kSaveFailed&&
        live.Find(20)->metadata.depots[0].manifest_gid==before_gid&&
        live.Find(20)->refresh.refreshed_at==t0+2*kDay,"save failure leaves memory unchanged");
  Check(Slurp(root/"added-games-v3.txt")==good_file,"save failure leaves stored file byte-identical");
  Check(live.RefreshAndCommit(20,"sushi",bad,t0+3*kDay,root)==RefreshResult::kRejected&&
        Slurp(root/"added-games-v3.txt")==good_file&&live.Find(20)->refresh.consecutive_failures==0,
        "failure-state save error also changes nothing");
  Check(!live.Save(root)&&Slurp(root/"added-games-v3.txt")==good_file,"direct Save failure keeps stored file");
  std::filesystem::remove_all(root/"added-games-v3.tmp",ec);
  Check(live.RefreshAndCommit(20,"sushi",Meta(20,12345),t0+3*kDay,root)==RefreshResult::kRefreshed&&
        !std::filesystem::exists(root/"added-games-v3.tmp"),"save succeeds once unblocked, no temp left");

  // Interrupted replace: only the backup exists, and it is recovered.
  std::filesystem::rename(root/"added-games-v3.txt",root/"added-games-v3.bak",ec);
  Check(!ec,"simulate interrupted replace");
  AddedGameRegistry recovered;
  Check(recovered.Load(root)&&recovered.Find(20)->metadata.depots[0].manifest_gid==12345&&
        recovered.Find(20)->refresh.refreshed_at==t0+3*kDay,"backup recovered with refresh state");
  std::filesystem::remove(root/"added-games-v3.bak",ec);

  // Corrupt revision-4 files are rejected and never partially applied.
  const std::string head="SLS-ADDED-GAMES 4\n";
  const char* corrupt[]={
    "10 \"A\" \"s\" 0\n",                         // refresh fields missing
    "10 \"A\" \"s\" 0 5 5\n",                     // failure count missing
    "10 \"A\" \"s\" 0 -1 5 0\n",                  // negative timestamp must not wrap
    "10 \"A\" \"s\" 0 5 +5 0\n",                  // sign rejected
    "10 \"A\" \"s\" 0 5 5 4294967296\n",          // failure count overflow
    "10 \"A\" \"s\" 0 18446744073709551616 5 0\n",// timestamp overflow
    "10 \"A\" \"s\" 0 5 5 0\n10 \"B\" \"s\" 0 5 5 0\n", // duplicate app
    "10 \"A\" \"s\" 0 0x5 5 0\n"};                // non-decimal
  for(const char* body:corrupt) {
    WriteFile(root/"added-games-v3.txt",head+body);
    AddedGameRegistry keep;
    keep.Upsert(1,"Keep me");
    Check(!keep.Load(root)&&keep.Find(1)&&keep.entries().size()==1,"corrupt refresh state rejected without mutation");
  }
  WriteFile(root/"added-games-v3.txt","SLS-ADDED-GAMES 5\n");
  AddedGameRegistry future;
  Check(!future.Load(root),"unknown future revision rejected");
  WriteFile(root/"added-games-v3.txt",head+"10 \"A\" \"s\" 0 18446744073709551615 0 4294967295\n");
  AddedGameRegistry maxed;
  Check(maxed.Load(root)&&maxed.RecordRefreshFailure(10,t0)&&maxed.Find(10)->refresh.consecutive_failures==UINT32_MAX,
        "failure counter saturates");

  // A registration is not an install or licence: refreshing touches only catalogue metadata.
  AddedGameRegistry only;
  Check(only.Upsert(5,"Catalogue only")&&only.Find(5)->source_id.empty()&&only.Find(5)->metadata.depots.empty()&&
        only.Freshness(5,t0)==MetadataFreshness::kNeverRefreshed,"registration alone carries no metadata");
  std::filesystem::remove_all(root,ec);
  std::cout<<"PASS: metadata freshness, refresh state, migration and failure retention\n";
}
// ---- Downgrade compatibility, migration and interrupted-write recovery ------------------
// A faithful copy of the revision-3 reader shipped before freshness tracking (the grammar
// the previous build used for added-games-v3.txt). It stands in for "the user downgrades".
struct Rev3Depot {std::uint64_t id,gid;int enabled;std::uint64_t bytes;};
struct Rev3Game {std::string title,source;std::vector<Rev3Depot> depots;};
static bool Rev3Read(const std::filesystem::path& root,std::map<std::uint64_t,Rev3Game>* out) {
  std::ifstream in(root/"added-games-v3.txt",std::ios::binary);
  if(!in)return false;
  std::string header;
  if(!std::getline(in,header))return false;
  if(!header.empty()&&header.back()=='\r')header.pop_back();
  if(header!="SLS-ADDED-GAMES 3")return false;   // the old build rejects any other revision
  std::map<std::uint64_t,Rev3Game> parsed;
  while(true) {
    in>>std::ws;
    if(in.eof())break;
    std::uint64_t app=0;std::size_t count=0;Rev3Game game;
    if(!(in>>app>>std::quoted(game.title)>>std::quoted(game.source)>>count)||!app||count>4096||parsed.count(app))return false;
    for(std::size_t i=0;i<count;++i) {
      Rev3Depot depot{};
      if(!(in>>depot.id>>depot.gid>>depot.enabled>>depot.bytes)||!depot.id)return false;
      game.depots.push_back(depot);
    }
    parsed.emplace(app,std::move(game));
  }
  *out=std::move(parsed);
  return true;
}
// What an old build does on its next save: rewrite the registry file in revision 3 and
// delete any leftover backup. It knows nothing about the refresh sidecar.
static void Rev3Write(const std::filesystem::path& root,const std::map<std::uint64_t,Rev3Game>& games) {
  std::ofstream out(root/"added-games-v3.txt",std::ios::binary|std::ios::trunc);
  out<<"SLS-ADDED-GAMES 3\n";
  for(const auto& [app,game]:games) {
    out<<app<<' '<<std::quoted(game.title)<<' '<<std::quoted(game.source)<<' '<<game.depots.size()<<'\n';
    for(const auto& d:game.depots)out<<d.id<<' '<<d.gid<<' '<<d.enabled<<' '<<d.bytes<<'\n';
  }
  std::error_code ignored;
  std::filesystem::remove(root/"added-games-v3.bak",ignored);
}
static bool Exists(const std::filesystem::path& p){std::error_code ec;return std::filesystem::exists(p,ec);}

static void RunDowngradeAndRecoveryTests() {
  constexpr std::uint64_t kDay=24ull*60*60;
  constexpr std::uint64_t t0=1700000000;
  const auto root=std::filesystem::temp_directory_path()/"sls-registry-downgrade-ci";
  std::error_code ec;
  const auto fresh_dir=[&]{std::filesystem::remove_all(root,ec);std::filesystem::create_directories(root,ec);};
  const auto make=[&](AddedGameRegistry* reg) {
    Check(reg->Upsert(10,"Synthetic A")&&reg->Upsert(20,"Synthetic B")&&reg->Upsert(30,"Synthetic C"),"register");
    Check(reg->ApplyRefresh(10,"sushi",Meta(10,1),t0)&&reg->ApplyRefresh(20,"sushi",Meta(20,2),t0-30*kDay),"refresh");
    Check(reg->RecordRefreshFailure(20,t0+5),"failure");
  };

  // 1. Downgrade: a revision-3-only build still sees every registration and depot.
  fresh_dir();
  AddedGameRegistry registry;
  make(&registry);
  Check(registry.Save(root),"save");
  std::map<std::uint64_t,Rev3Game> old_view;
  Check(Rev3Read(root,&old_view)&&old_view.size()==3&&old_view.at(10).title=="Synthetic A"&&
        old_view.at(20).source=="sushi"&&old_view.at(20).depots.size()==1&&old_view.at(20).depots[0].gid==2&&
        old_view.at(20).depots[0].bytes==512&&old_view.at(30).depots.empty(),
        "revision-3 reader sees all registrations and metadata after a revision-4 save");
  AddedGameRegistry back;
  Check(back.Load(root)&&back.last_load_report().source==RegistrySource::kCurrent&&
        back.last_load_report().refresh==RefreshStateRestore::kRestored&&
        back.Find(20)->refresh.consecutive_failures==1&&back.Find(10)->refresh.refreshed_at==t0,
        "revision-4 build restores refresh state next to the revision-3 file");

  // 2. Downgrade, edit, upgrade again: the older build's edits win, nothing is discarded,
  //    refresh state is dropped (never-refreshed) and cached metadata is retained.
  auto edited=old_view;
  edited[40]=Rev3Game{"Added by old build","",{}};
  edited.erase(30);
  Rev3Write(root,edited);
  AddedGameRegistry upgraded;
  Check(upgraded.Load(root)&&upgraded.entries().size()==3&&upgraded.Find(10)&&upgraded.Find(20)&&
        upgraded.Find(40)&&!upgraded.Find(30)&&upgraded.Find(40)->title=="Added by old build",
        "registrations changed by an older build survive the upgrade, removals stay removed");
  Check(upgraded.last_load_report().refresh==RefreshStateRestore::kIgnoredStale&&
        upgraded.Find(20)->metadata.depots[0].manifest_gid==2&&upgraded.Find(20)->source_id=="sushi"&&
        upgraded.Freshness(10,t0)==MetadataFreshness::kNeverRefreshed&&
        upgraded.AppsNeedingRefresh(t0)==std::vector<std::uint32_t>({10,20,40}),
        "stale refresh sidecar ignored, metadata kept, records queued for refresh");
  Check(upgraded.Save(root),"save after upgrade");
  AddedGameRegistry again;
  Check(again.Load(root)&&again.last_load_report().refresh==RefreshStateRestore::kRestored&&again.entries().size()==3,
        "sidecar is consistent again after the next save");

  // 3. In-place revision-4 file written by the first revision-4 layout migrates losslessly,
  //    keeping a one-time byte-identical copy that the earlier build can still read.
  fresh_dir();
  const std::string rev4=
    "SLS-ADDED-GAMES 4\n"
    "10 \"Synthetic A\" \"sushi\" 1 1700000000 1700000000 0\n11 777 1 512\n"
    "20 \"Synthetic B\" \"sushi\" 1 1697408000 1700000005 2\n21 2 1 512\n"
    "30 \"Synthetic C\" \"\" 0 0 0 0\n";
  WriteFile(root/"added-games-v3.txt",rev4);
  AddedGameRegistry migrated;
  Check(migrated.Load(root)&&migrated.last_load_report().refresh==RefreshStateRestore::kInlineRevision4&&
        migrated.Find(20)->refresh.consecutive_failures==2&&migrated.Find(10)->metadata.depots[0].manifest_gid==777,
        "in-place revision 4 loads with its refresh state");
  Check(migrated.Save(root)&&Slurp(root/"added-games-v3.rev4.bak")==rev4&&
        Slurp(root/"added-games-v3.txt").rfind("SLS-ADDED-GAMES 3\n",0)==0,"migration keeps a revision-4 copy and writes revision 3");
  AddedGameRegistry after_migration;
  Check(after_migration.Load(root)&&after_migration.last_load_report().refresh==RefreshStateRestore::kRestored&&
        after_migration.Find(20)->refresh.last_attempt_at==t0+5&&after_migration.Find(20)->refresh.refreshed_at==1697408000&&
        after_migration.Find(10)->refresh.refreshed_at==t0&&after_migration.entries().size()==3,
        "migrated refresh state identical after restart");
  Check(Rev3Read(root,&old_view)&&old_view.size()==3,"older build reads the migrated file");
  WriteFile(root/"added-games-v3.rev4.bak","marker");
  Check(after_migration.Save(root)&&Slurp(root/"added-games-v3.rev4.bak")=="marker","existing revision-4 copy is never overwritten");

  // 4. A file this build cannot parse (future revision or corrupt) is quarantined before
  //    Save replaces it, and Save refuses if the copy cannot be made.
  fresh_dir();
  const std::string future="SLS-ADDED-GAMES 5\n10 \"Future\" \"x\" 0 some new fields\n";
  WriteFile(root/"added-games-v3.txt",future);
  AddedGameRegistry fresh;
  Check(!fresh.Load(root)&&fresh.entries().empty(),"future revision not loaded");
  Check(fresh.Upsert(1,"New game")&&fresh.Save(root)&&Slurp(root/"added-games-v3.unreadable-1")==future&&
        Slurp(root/"added-games-v3.txt").rfind("SLS-ADDED-GAMES 3\n",0)==0,
        "unreadable registry file preserved before it is replaced");
  const std::string corrupt="SLS-ADDED-GAMES 3\n620 \"Portal 2\" \"sushi\" 1\nnot-a-depot\n";
  WriteFile(root/"added-games-v3.txt",corrupt);
  Check(fresh.Save(root)&&Slurp(root/"added-games-v3.unreadable-2")==corrupt&&
        Slurp(root/"added-games-v3.unreadable-1")==future,"second quarantine does not overwrite the first");
  WriteFile(root/"added-games-v3.txt",future);
  for(int n=1;n<=99;++n)std::filesystem::create_directories(root/("added-games-v3.unreadable-"+std::to_string(n)),ec);
  Check(!fresh.Save(root)&&Slurp(root/"added-games-v3.txt")==future&&!Exists(root/"added-games-v3.tmp"),
        "Save refuses to replace an unreadable file it cannot preserve");

  // 5. Interrupted replace (Windows fallback path): file absent, backup holds the previous
  //    complete state, temp holds the unpublished new one. The previous state wins.
  fresh_dir();
  AddedGameRegistry old_state;
  make(&old_state);
  Check(old_state.Save(root),"save previous state");
  std::filesystem::rename(root/"added-games-v3.txt",root/"added-games-v3.bak",ec);
  AddedGameRegistry newer=old_state;
  Check(newer.Upsert(50,"Unpublished")&&!ec,"prepare newer state");
  WriteFile(root/"added-games-v3.tmp","SLS-ADDED-GAMES 3\n(complete but unpublished)\n");
  AddedGameRegistry recovered;
  Check(recovered.Load(root)&&recovered.last_load_report().source==RegistrySource::kBackup&&
        recovered.entries().size()==3&&!recovered.Find(50)&&
        recovered.last_load_report().refresh==RefreshStateRestore::kRestored&&
        recovered.Find(20)->refresh.consecutive_failures==1,
        "interrupted replace recovers the previous registrations and their refresh state");
  Check(recovered.Upsert(60,"After recovery")&&recovered.Save(root)&&!Exists(root/"added-games-v3.bak")&&
        !Exists(root/"added-games-v3.tmp")&&Exists(root/"added-games-v3.txt"),
        "next save publishes the file and removes the obsolete backup and temp");
  AddedGameRegistry final_state;
  Check(final_state.Load(root)&&final_state.last_load_report().source==RegistrySource::kCurrent&&
        final_state.Find(60)&&final_state.entries().size()==4,"recovered state persisted");
  // A stale backup next to a good registry file is never preferred, and Save clears it.
  WriteFile(root/"added-games-v3.bak","SLS-ADDED-GAMES 3\n1 \"Stale\" \"\" 0\n");
  AddedGameRegistry prefer;
  Check(prefer.Load(root)&&!prefer.Find(1)&&prefer.Find(60),"stale backup ignored while the registry file exists");
  Check(prefer.Save(root)&&!Exists(root/"added-games-v3.bak"),"save removes a stale backup even when no rename fallback is needed");

  // 6. Interrupted save between the two files: new registrations, old sidecar.
  fresh_dir();
  AddedGameRegistry a;
  make(&a);
  Check(a.Save(root),"save A");
  const auto sidecar_a=Slurp(root/"added-games-refresh-v4.txt");
  Check(a.Upsert(70,"Added later")&&a.Save(root),"save B");
  WriteFile(root/"added-games-refresh-v4.txt",sidecar_a);   // crash before the sidecar was published
  AddedGameRegistry crashed;
  Check(crashed.Load(root)&&crashed.entries().size()==4&&crashed.Find(70)&&
        crashed.last_load_report().refresh==RefreshStateRestore::kIgnoredStale&&
        crashed.Freshness(10,t0)==MetadataFreshness::kNeverRefreshed,
        "stale sidecar after an interrupted save never hides a registration");
  // Corrupt, truncated or foreign sidecars degrade to never-refreshed, never to data loss.
  const char* bad_sidecars[]={
    "", "garbage\n", "SLS-ADDED-GAMES-REFRESH 1 zzzzzzzzzzzzzzzz\n", "SLS-ADDED-GAMES-REFRESH 2 0000000000000000\n",
    "SLS-ADDED-GAMES-REFRESH 1 0000000000000000\n10 1 2\n",           // truncated record
    "SLS-ADDED-GAMES-REFRESH 1 0000000000000000\n999 1 2 3\n",         // not registered
    "SLS-ADDED-GAMES-REFRESH 1 0000000000000000\n10 -1 2 3\n"};        // negative must not wrap
  for(const char* body:bad_sidecars) {
    WriteFile(root/"added-games-refresh-v4.txt",body);
    AddedGameRegistry degraded;
    Check(degraded.Load(root)&&degraded.entries().size()==4&&degraded.Find(20)->metadata.depots[0].manifest_gid==2&&
          degraded.Freshness(10,t0)==MetadataFreshness::kNeverRefreshed&&
          degraded.last_load_report().refresh!=RefreshStateRestore::kRestored,"bad sidecar degrades safely");
  }
  std::filesystem::remove(root/"added-games-refresh-v4.txt",ec);
  AddedGameRegistry no_sidecar;
  Check(no_sidecar.Load(root)&&no_sidecar.last_load_report().refresh==RefreshStateRestore::kNoSidecar&&no_sidecar.entries().size()==4,
        "missing sidecar is not an error");

  // 7. Failure atomicity of the two-file save.
  fresh_dir();
  AddedGameRegistry live;
  make(&live);
  Check(live.Save(root),"baseline save");
  const auto stored=Slurp(root/"added-games-v3.txt");
  const auto stored_sidecar=Slurp(root/"added-games-refresh-v4.txt");
  AddedGameRegistry changed=live;
  Check(changed.Upsert(80,"Never published")&&changed.RecordRefreshFailure(10,t0+9),"prepare change");
  std::filesystem::create_directory(root/"added-games-refresh-v4.tmp",ec);   // sidecar temp cannot be written
  Check(!changed.Save(root)&&Slurp(root/"added-games-v3.txt")==stored&&Slurp(root/"added-games-refresh-v4.txt")==stored_sidecar&&
        !Exists(root/"added-games-v3.tmp"),"sidecar temp failure publishes nothing");
  std::filesystem::remove_all(root/"added-games-refresh-v4.tmp",ec);
  std::filesystem::create_directory(root/"added-games-v3.tmp",ec);           // registry temp cannot be written
  Check(!changed.Save(root)&&Slurp(root/"added-games-v3.txt")==stored&&Slurp(root/"added-games-refresh-v4.txt")==stored_sidecar&&
        !Exists(root/"added-games-refresh-v4.tmp"),"registry temp failure publishes nothing");
  std::filesystem::remove_all(root/"added-games-v3.tmp",ec);
  // Sidecar publication blocked after the registry file is committed: registrations are
  // saved, refresh state degrades to never-refreshed, temp files are cleaned up.
  std::filesystem::remove(root/"added-games-refresh-v4.txt",ec);
  std::filesystem::create_directories(root/"added-games-refresh-v4.txt"/"blocker",ec);
  Check(changed.Save(root)&&!Exists(root/"added-games-refresh-v4.tmp"),"registrations commit even if the sidecar cannot be published");
  AddedGameRegistry degraded;
  Check(degraded.Load(root)&&degraded.Find(80)&&degraded.entries().size()==4&&
        degraded.last_load_report().refresh==RefreshStateRestore::kIgnoredCorrupt&&
        degraded.Freshness(10,t0)==MetadataFreshness::kNeverRefreshed,"blocked sidecar costs only refresh state");
  std::filesystem::remove_all(root/"added-games-refresh-v4.txt",ec);

  // 8. Clock-rollback policy: classified as untrusted, cached data kept, but no refresh
  //    storm while the clock is unstable.
  AddedGameRecord rec;
  rec.refresh={t0+kDay,t0+kDay,0};
  const FreshnessPolicy policy;   // 7 days, 1 h rollback retry
  Check(EvaluateFreshness(rec,t0,policy)==MetadataFreshness::kClockRollback&&!RefreshDue(rec,t0,policy),
        "attempt in the future of now: rollback is not re-requested");
  rec.refresh.last_attempt_at=0;
  Check(RefreshDue(rec,t0,policy),"rollback with no recorded attempt allows exactly one");
  rec.refresh.last_attempt_at=t0-60;
  Check(!RefreshDue(rec,t0,policy)&&!RefreshDue(rec,t0+3539,policy)&&RefreshDue(rec,t0-60+3600,policy),
        "rollback retries are spaced by rollback_retry_seconds");
  FreshnessPolicy quick;quick.rollback_retry_seconds=10;
  Check(RefreshDue(rec,t0-60+10,quick),"retry interval is injectable");
  rec.refresh={t0-8*kDay,t0-8*kDay,0};
  Check(RefreshDue(rec,t0,policy),"stale data is still due immediately (no grace period)");
  rec.refresh={t0-kDay,t0-kDay,0};
  Check(!RefreshDue(rec,t0,policy),"fresh data is not due");
  Check(policy.max_age_seconds==7*kDay,"default maximum age stays seven days");

  std::filesystem::remove_all(root,ec);
  std::cout<<"PASS: revision-4 downgrade, migration and interrupted-write recovery\n";
}


// Registry recovery edge cases (task 010). Each block reproduces one failure with a synthetic
// local fixture; temp directories only.
static bool Unprivileged() {
#if defined(_WIN32)
  return false;
#else
  return ::geteuid()!=0;
#endif
}
static void RunRecoveryEdgeTests() {
  namespace fs=std::filesystem;
  constexpr std::uint64_t t0=1700000000;
  const auto root=fs::temp_directory_path()/"sls-registry-recovery-edge-ci";
  std::error_code ec;
  const std::string good="SLS-ADDED-GAMES 3\n620 \"Portal 2\" \"sushi\" 1\n621 123456 1 512\n";
  auto fresh=[&]{fs::remove_all(root,ec);fs::create_directories(root,ec);};

  // A. PublishRegistry must never remove a sole recovery backup before the target exists.
  fresh();
  WriteFile(root/"added-games-v3.bak",good);
  Check(!AddedGameRegistry::PublishRegistry(root/"missing.tmp",root/"added-games-v3.txt",
                                            root/"added-games-v3.bak"),"publish with no temp fails");
  Check(Slurp(root/"added-games-v3.bak")==good&&!Exists(root/"added-games-v3.txt"),
        "failed publish keeps the sole backup");
  {AddedGameRegistry recovered;
   Check(recovered.Load(root)&&recovered.Find(620)&&recovered.last_load_report().source==RegistrySource::kBackup,
         "sole backup still recovers after failed publish");}
  // Backup is only dropped after the target is published (target-absent success path).
  WriteFile(root/"added-games-v3.tmp",good);
  Check(AddedGameRegistry::PublishRegistry(root/"added-games-v3.tmp",root/"added-games-v3.txt",
                                           root/"added-games-v3.bak")&&
        Slurp(root/"added-games-v3.txt")==good&&!Exists(root/"added-games-v3.bak"),
        "publish with absent target succeeds and then drops the obsolete backup");

  // B. Repeated recovery: load from backup, fail saves repeatedly, nothing is lost; then succeed.
  fresh();
  WriteFile(root/"added-games-v3.bak",good);
  fs::create_directory(root/"added-games-v3.tmp",ec);   // blocks every temp write
  for(int round=0;round<3;++round) {
    AddedGameRegistry r;
    Check(r.Load(root)&&r.Find(620)&&r.Find(621)==nullptr&&r.last_load_report().source==RegistrySource::kBackup,
          "repeated recovery loads from the backup");
    Check(!r.Save(root)&&Slurp(root/"added-games-v3.bak")==good&&!Exists(root/"added-games-v3.txt"),
          "failed save during recovery keeps the backup");
  }
  fs::remove(root/"added-games-v3.tmp",ec);
  {AddedGameRegistry r;
   Check(r.Load(root)&&r.Save(root)&&Exists(root/"added-games-v3.txt")&&!Exists(root/"added-games-v3.bak"),
         "recovery then save publishes and retires the backup");
   AddedGameRegistry again;
   Check(again.Load(root)&&again.Find(620)&&again.last_load_report().source==RegistrySource::kCurrent&&
         again.Save(root)&&again.Load(root)&&again.Find(620),"recovery is idempotent after publication");}

  // C. A corrupt registry file next to a valid backup: the backup survives the save.
  fresh();
  WriteFile(root/"added-games-v3.bak",good);
  WriteFile(root/"added-games-v3.txt","SLS-ADDED-GAMES 3\ngarbage\n");
  {AddedGameRegistry r;
   Check(r.Upsert(900,"Fixture")&&r.Save(root),"save over corrupt target");
   bool backup_kept=false;
   for(const auto& entry:fs::directory_iterator(root))
     if(entry.is_regular_file()&&entry.path().filename().string().find("added-games-v3.")==0&&
        Slurp(entry.path())==good)backup_kept=true;
   Check(backup_kept,"valid backup bytes are still on disk after replacing a corrupt registry");}

  // D. PreserveExisting must report failure of the revision-4 backup copy.
  fresh();
  const std::string rev4="SLS-ADDED-GAMES 4\n620 \"Portal 2\" \"sushi\" 1 1700000000 1700000000 0\n621 123456 1 512\n";
  WriteFile(root/"added-games-v3.txt",rev4);
  fs::create_directory(root/"added-games-v3.rev4.bak",ec);   // not a usable copy destination
  Check(!AddedGameRegistry::PreserveExisting(root,root/"added-games-v3.txt"),
        "rev4 copy that cannot be made is a failure");
  {AddedGameRegistry r;
   Check(r.Load(root)&&r.Upsert(901,"X")&&!r.Save(root)&&Slurp(root/"added-games-v3.txt")==rev4,
         "save refuses to replace an unpreserved rev4 file");}
  fs::remove_all(root/"added-games-v3.rev4.bak",ec);
  Check(AddedGameRegistry::PreserveExisting(root,root/"added-games-v3.txt")&&
        Slurp(root/"added-games-v3.rev4.bak")==rev4,"rev4 copy is made when possible");
  WriteFile(root/"added-games-v3.rev4.bak","something else\n");   // one-time copy is never overwritten
  Check(AddedGameRegistry::PreserveExisting(root,root/"added-games-v3.txt")&&
        Slurp(root/"added-games-v3.rev4.bak")=="something else\n","existing rev4 copy is kept");

  // E. Probe errors: an unprobeable registry directory must fail, not look like "missing".
  fresh();
  if(Unprivileged()) {
    fs::create_directory(root/"locked",ec);
    WriteFile(root/"locked"/"added-games-v3.txt",good);
    fs::permissions(root/"locked",fs::perms::none,fs::perm_options::replace,ec);
    AddedGameRegistry r;
    Check(!r.Load(root/"locked")&&!r.Find(620),"load fails when the registry cannot be probed");
    Check(!AddedGameRegistry::PreserveExisting(root/"locked",root/"locked"/"added-games-v3.txt"),
          "preserve fails on a probe error");
    Check(!AddedGameRegistry::PublishRegistry(root/"a.tmp",root/"locked"/"added-games-v3.txt",
                                              root/"locked"/"added-games-v3.bak"),
          "publish fails on a probe error");
    fs::permissions(root/"locked",fs::perms::owner_all,fs::perm_options::replace,ec);
    Check(Slurp(root/"locked"/"added-games-v3.txt")==good,"probe-error cases left the file untouched");
  }

  // F. Write failure (device full) is reported and leaves no temp behind.
  fresh();
  if(fs::exists("/dev/full",ec)) {
    fs::create_symlink("/dev/full",root/"full.tmp",ec);
    if(!ec)Check(!AddedGameRegistry::WriteTemp(root/"full.tmp",good),"write to a full device fails");
  }
  Check(!AddedGameRegistry::WriteTemp(root/"no-such-dir"/"x.tmp",good),"unopenable temp fails");
  Check(AddedGameRegistry::WriteTemp(root/"ok.tmp",good)&&Slurp(root/"ok.tmp")==good,"normal write succeeds");

  // G. Bounded backoff after failed attempts on stale / never-refreshed data.
  FreshnessPolicy pol;   // base 15 min, max 24 h
  AddedGameRecord never;never.app_id=1;
  Check(RefreshDue(never,t0,pol),"never refreshed with no attempt is due");
  never.refresh.last_attempt_at=t0;never.refresh.consecutive_failures=1;
  Check(!RefreshDue(never,t0,pol)&&!RefreshDue(never,t0+899,pol)&&RefreshDue(never,t0+900,pol),
        "first failure waits the base interval");
  never.refresh.consecutive_failures=2;
  Check(!RefreshDue(never,t0+1799,pol)&&RefreshDue(never,t0+1800,pol),"backoff doubles");
  never.refresh.consecutive_failures=5;
  Check(!RefreshDue(never,t0+14399,pol)&&RefreshDue(never,t0+14400,pol),"fifth failure waits 4 h");
  for(std::uint32_t n : {20u,64u,65u,1000u,UINT32_MAX}) {
    never.refresh.consecutive_failures=n;
    Check(!RefreshDue(never,t0+86399,pol)&&RefreshDue(never,t0+86400,pol),"backoff is capped without overflow");
  }
  AddedGameRecord stale;stale.app_id=2;
  stale.refresh={t0-30ull*86400,t0,3};
  Check(!RefreshDue(stale,t0+3599,pol)&&RefreshDue(stale,t0+3600,pol),"stale data backs off too");
  stale.refresh.consecutive_failures=0;
  Check(RefreshDue(stale,t0,pol),"stale without failures stays due immediately");
  FreshnessPolicy tiny;tiny.failure_retry_base_seconds=1;tiny.failure_retry_max_seconds=4;
  never.refresh.consecutive_failures=4;
  Check(!RefreshDue(never,t0+3,tiny)&&RefreshDue(never,t0+4,tiny),"policy is injectable");
  // Attempt in the future of `now` (clock moved back after a failure): wait, but only boundedly.
  never.refresh={0,t0+600,2};
  Check(!RefreshDue(never,t0,pol),"small future attempt is not re-requested");
  never.refresh.last_attempt_at=t0+10*86400;
  Check(RefreshDue(never,t0,pol),"implausibly distant future attempt cannot block refresh forever");
  // Rollback classification combines with failures.
  AddedGameRecord rb;rb.app_id=3;rb.refresh={t0+30*86400ull,t0-7200,6};
  Check(EvaluateFreshness(rb,t0,pol)==MetadataFreshness::kClockRollback&&
        !RefreshDue(rb,t0-7200+8*3600-1,pol)&&RefreshDue(rb,t0-7200+8*3600,pol),
        "rollback after failures uses the longer failure backoff");
  // Through the registry API.
  AddedGameRegistry reg;
  Check(reg.Upsert(5,"Five"),"fixture registration");
  Check(reg.RecordRefreshFailure(5,t0)&&reg.AppsNeedingRefresh(t0+10).empty()&&
        reg.AppsNeedingRefresh(t0+900)==std::vector<std::uint32_t>({5}),"registry honours backoff");
  fs::remove_all(root,ec);
}

// External-review findings on 68cf2c8 (sole unparseable backup; Save/Load size cap).
static void RunReviewFindingTests() {
  namespace fs=std::filesystem;
  const auto root=fs::temp_directory_path()/"sls-registry-review-ci";
  std::error_code ec;
  fs::remove_all(root,ec);fs::create_directories(root,ec);
  // 1. Registry file absent, backup from a newer revision: it must outlive Upsert+Save.
  const std::string newer="SLS-ADDED-GAMES 5\n620 \"Portal 2\" \"sushi\" 1\n621 123456 1 512\n";
  WriteFile(root/"added-games-v3.bak",newer);
  AddedGameRegistry fresh;
  Check(!fresh.Load(root),"newer-revision sole backup does not load");
  Check(fresh.Upsert(900,"Fixture")&&fresh.Save(root),"caller saves a fresh registry");
  int copies=0;
  for(const auto& entry:fs::directory_iterator(root))
    if(entry.is_regular_file()&&Slurp(entry.path())==newer)++copies;
  Check(copies>=1,"unparseable sole backup is quarantined before it is retired");
  // Same for a corrupt backup, and a failed quarantine must fail the save (backup kept).
  fs::remove_all(root,ec);fs::create_directories(root,ec);
  WriteFile(root/"added-games-v3.bak","garbage\n");
  for(int n=1;n<=99;++n)fs::create_directory(root/("added-games-v3.unreadable-"+std::to_string(n)),ec);
  AddedGameRegistry blocked;
  Check(blocked.Upsert(1,"A")&&!blocked.Save(root)&&Slurp(root/"added-games-v3.bak")=="garbage\n"&&
        !Exists(root/"added-games-v3.txt"),"failed quarantine fails Save and keeps the backup");
  // A valid backup stays retirable (no quarantine litter).
  fs::remove_all(root,ec);fs::create_directories(root,ec);
  WriteFile(root/"added-games-v3.bak","SLS-ADDED-GAMES 3\n620 \"Portal 2\" \"sushi\" 1\n621 123456 1 512\n");
  AddedGameRegistry ok;
  Check(ok.Load(root)&&ok.Save(root)&&!Exists(root/"added-games-v3.bak")&&
        !Exists(root/"added-games-v3.unreadable-1"),"valid backup is retired without quarantine");

  // 2. Save must refuse what Load would refuse, without touching the disk.
  fs::remove_all(root,ec);fs::create_directories(root,ec);
  AddedGameRegistry small;
  Check(small.Upsert(1,"Small")&&small.Save(root),"small registry saves");
  const auto stored=Slurp(root/"added-games-v3.txt");
  const auto stored_sidecar=Slurp(root/"added-games-refresh-v4.txt");
  AddedGameRegistry big;
  for(std::uint32_t app=1;app<=120;++app) {
    ManifestMetadata m;m.app_id=app;
    for(std::uint32_t d=1;d<=4096;++d)m.depots.push_back({4000000000u+d,UINT64_MAX,true,1024*1024});
    Check(big.Upsert(app,"Big")&&big.ApplyRefresh(app,"sushi",m,1700000000),"build oversize registry");
  }
  Check(!big.Save(root),"oversize registry is refused");
  Check(Slurp(root/"added-games-v3.txt")==stored&&!Exists(root/"added-games-v3.tmp")&&
        !Exists(root/"added-games-refresh-v4.tmp")&&Slurp(root/"added-games-refresh-v4.txt")==stored_sidecar,
        "refused save leaves the stored registry and directory untouched");
  AddedGameRegistry still;
  Check(still.Load(root)&&still.Find(1)&&!big.Commit(big,root)&&big.entries().size()==120,
        "stored registry still loads; Commit of oversize snapshot fails");
  fs::remove_all(root,ec);
}

int main(){
  const auto root=std::filesystem::temp_directory_path()/"sls-registry-v2-ci";
  std::error_code ec;
  std::filesystem::remove_all(root,ec);
  std::filesystem::create_directories(root,ec);
  Check(!ec,"temp directory");
  {std::ofstream legacy(root/"added-games.txt");
   legacy<<"620 \"Portal 2\"\n730 \"Example Game\"\n";}
  AddedGameRegistry registry;
  Check(registry.Load(root)&&registry.entries().size()==2&&
        registry.Find(620)->title=="Portal 2","legacy game migration");
  Check(registry.Upsert(620,"Portal 2")&&registry.Upsert(700,"Other Title"),
        "upsert without creating steam license");
  ManifestMetadata metadata;
  metadata.app_id=620;
  metadata.depots={{621,123456,true,4096},{622,0,false,0}};
  Check(registry.ApplyDiscovery(620,"sushi",metadata),"provider metadata registration");
  Check(registry.Save(root),"atomic versioned persistence");
  AddedGameRegistry restored;
  Check(restored.Load(root)&&restored.entries().size()==3&&restored.Find(620) &&
        restored.Find(620)->source_id=="sushi" &&
        restored.Find(620)->metadata.depots.size()==2 &&
        restored.Find(620)->metadata.depots[0].manifest_gid==123456 &&
        restored.Find(620)->metadata.depots[1].manifest_gid==0 &&
        restored.Find(620)->metadata.depots[0].declared_manifest_bytes==4096,
        "restart restores exact discovery provenance and depot IDs");
  Check(!restored.ApplyDiscovery(620,"spoof",ManifestMetadata{999,{{621,7,true}}}),
        "cross-app metadata rejected");
  auto invalid=metadata;
  invalid.depots.push_back(metadata.depots.front());
  Check(!restored.ApplyDiscovery(620,"duplicate",invalid) &&
        restored.Find(620)->source_id=="sushi","duplicate metadata rejected without mutation");
  auto replacement=restored;
  Check(replacement.Upsert(800,"Synthetic extra"),"prepare registry change");
  const auto blocked=root/"not-a-directory";
  {std::ofstream file(blocked);file<<"blocked";}
  Check(!restored.Commit(replacement,blocked) && !restored.Find(800),
        "failed snapshot save leaves active registry unchanged");
  Check(restored.Commit(replacement,root) && restored.Find(800),
        "successful snapshot save publishes active registry");
  Check(restored.Erase(620)&&restored.Save(root),"unregister game");
  AddedGameRegistry after_removal;
  Check(after_removal.Load(root)&&!after_removal.Find(620)&&after_removal.Find(730),
        "unregistered game does not reappear from legacy file");
  {std::ofstream corrupt(root/"added-games-v3.txt",std::ios::trunc);
   corrupt<<"SLS-ADDED-GAMES 3\n620 \"Portal 2\" \"sushi\" 1\nnot-a-depot\n";}
  Check(!after_removal.Load(root)&&!after_removal.Find(620)&&after_removal.Find(730),
        "malformed registry refuses partial mutation");
  // Existing version-2 records remain readable and upgrade on next save.
  std::filesystem::remove(root/"added-games-v3.txt",ec);
  {std::ofstream old(root/"added-games-v2.txt");
   old<<R"(SLS-ADDED-GAMES 2
620 "Portal 2" "legacy-provider" 1
621 123456 1
)";}
  AddedGameRegistry migrated;
  Check(migrated.Load(root) && migrated.Find(620) &&
        migrated.Find(620)->metadata.depots[0].declared_manifest_bytes==0 &&
        migrated.Save(root) &&
        std::filesystem::exists(root/"added-games-v3.txt"),
        "version-2 registry upgrades without losing depot metadata");
  // Explicit binary fixtures reproduce Windows CRLF on every platform.
  for(const std::string eol : {"\n", "\r\n"}) {
    std::filesystem::remove(root/"added-games-v3.txt",ec);
    {std::ofstream old(root/"added-games-v2.txt",std::ios::binary|std::ios::trunc);
     old<<"SLS-ADDED-GAMES 2"<<eol<<"620 \"Portal 2\" \"legacy-provider\" 1"<<eol<<"621 123456 1"<<eol;}
    AddedGameRegistry v2;
    Check(v2.Load(root)&&v2.Find(620)&&v2.Find(620)->metadata.depots.size()==1&&
          v2.Find(620)->metadata.depots[0].manifest_gid==123456&&
          v2.Find(620)->metadata.depots[0].declared_manifest_bytes==0&&v2.Save(root),
          "explicit LF/CRLF V2 migration");
    {std::ofstream current(root/"added-games-v3.txt",std::ios::binary|std::ios::trunc);
     current<<"SLS-ADDED-GAMES 3"<<eol<<"620 \"Portal 2\" \"legacy-provider\" 1"<<eol<<"621 123456 1 4096"<<eol;}
    AddedGameRegistry v3;
    Check(v3.Load(root)&&v3.Find(620)&&v3.Find(620)->metadata.depots.size()==1&&
          v3.Find(620)->metadata.depots[0].declared_manifest_bytes==4096,
          "explicit LF/CRLF V3 load");
  }
  RunFreshnessTests();
  RunDowngradeAndRecoveryTests();
  RunRecoveryEdgeTests();
  RunReviewFindingTests();
  std::filesystem::remove_all(root,ec);
  std::cout<<"PASS: added-game migration, provenance, persistence and isolation\n";
}
