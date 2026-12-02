#include "sls/added_game_registry.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <iterator>
#include <sstream>
#include <string>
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
  Check(legacy.Save(root)&&Slurp(root/"added-games-v3.txt").rfind("SLS-ADDED-GAMES 4\n",0)==0,
        "save writes revision 4");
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
  Check(restarted.Freshness(10,t0-1)==MetadataFreshness::kClockRollback&&
        restarted.AppsNeedingRefresh(t0-1).size()==3,"rollback after restart asks for refresh");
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
  std::filesystem::remove_all(root,ec);
  std::cout<<"PASS: added-game migration, provenance, persistence and isolation\n";
}
