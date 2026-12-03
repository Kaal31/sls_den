#include "sls/config_fix.h"
#include "sls/game_fix_service.h"
#include "sls/fix_source_discovery.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <cstdlib>
#include <stdexcept>
#include <atomic>
#include <thread>
#include <vector>
namespace fs=std::filesystem;
using playden::sls::ApplyConfigFix;
using playden::sls::RestoreConfigFix;
using playden::sls::FixResult;
static void check(bool ok,const char* message){
  if(!ok){std::cerr<<"FAIL: "<<message<<"\n";std::exit(1);}
}
static std::string read(const fs::path& p){
  std::ifstream f(p,std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>());
}
// Symlink creation needs a privilege on Windows (Developer Mode or admin) that
// unprivileged CI runners often lack. Where creation fails on Windows the
// dependent assertions are skipped AND reported (SKIP lines plus the final
// summary); they are never silently counted as passed. On other platforms, or
// when SLS_REQUIRE_SYMLINKS=1, a creation failure is a hard test failure.
static int g_skipped_fixtures=0;
static bool symlinks_required(){
#if defined(SLS_TEST_SIMULATE_NO_SYMLINKS)
  return false;  // exercise the skip-and-report path on any platform
#elif defined(_WIN32)
  const char* v=std::getenv("SLS_REQUIRE_SYMLINKS");
  return v&&*v&&std::string(v)!="0";
#else
  return true;
#endif
}
static bool make_symlink(const fs::path& target,const fs::path& link,bool directory,const char* what){
  std::error_code e;
#ifdef SLS_TEST_SIMULATE_NO_SYMLINKS
  e=std::make_error_code(std::errc::operation_not_permitted);
#else
  if(directory)fs::create_directory_symlink(target,link,e);else fs::create_symlink(target,link,e);
#endif
  if(!e)return true;
  if(symlinks_required()){std::cerr<<"FAIL: "<<what<<" fixture created ("<<e.message()<<")\n";std::exit(1);}
  std::cout<<"SKIP: "<<what<<" fixture unavailable ("<<e.message()<<"); dependent assertions not run\n";
  ++g_skipped_fixtures;
  return false;
}
int main(){
 const auto root=fs::temp_directory_path()/"lua-den-config-fix-test";
 std::error_code ec;
 fs::remove_all(root,ec);
 fs::create_directories(root/"drive_c"/"game",ec);
 check(!ec,"fixture directory created");
 const auto file=root/"drive_c"/"game"/"settings.ini";
 {std::ofstream o(file,std::ios::binary);o<<"original=1\n";}
 check(ApplyConfigFix(root,"drive_c/game/settings.ini","original=2\n")==FixResult::Applied,"apply replacement");
 check(read(file)=="original=2\n","replacement written");
 check(playden::sls::InspectConfigFix(root,"drive_c/game/settings.ini")==FixResult::Applied,"applied-state probe verifies exact contents");
 check(ApplyConfigFix(root,"drive_c/game/settings.ini","bad")==FixResult::AlreadyApplied,"no double backup");
 check(RestoreConfigFix(root,"drive_c/game/settings.ini")==FixResult::Restored,"unfix succeeds");
 check(read(file)=="original=1\n","original restored byte-for-byte");
 check(playden::sls::InspectConfigFix(root,"drive_c/game/settings.ini")==FixResult::NotApplied,"probe reports restored fix as inactive");
 check(ApplyConfigFix(root,"drive_c/game/new.ini","created=true\n")==FixResult::Applied,"create file");
 check(RestoreConfigFix(root,"drive_c/game/new.ini")==FixResult::Restored && !fs::exists(root/"drive_c"/"game"/"new.ini"),"remove created file");
 check(ApplyConfigFix(root,"drive_c/game/settings.ini","patched=1\n")==FixResult::Applied,"apply conflict fixture");
 {std::ofstream o(file,std::ios::binary|std::ios::trunc);o<<"user-change=1\n";}
 check(RestoreConfigFix(root,"drive_c/game/settings.ini")==FixResult::Conflict,"preserve user modifications");
 check(read(file)=="user-change=1\n","modified content retained");
 check(playden::sls::InspectConfigFix(root,"drive_c/game/settings.ini")==FixResult::Conflict,"probe detects modified fix");
 {std::ofstream o(file,std::ios::binary|std::ios::trunc);o<<"patched=1\n";}
 check(RestoreConfigFix(root,"drive_c/game/settings.ini")==FixResult::Restored,"restore after resolving conflict");
 // A created file changed by the user must never be deleted by Unfix.
 check(ApplyConfigFix(root,"drive_c/game/new.ini","managed=true\n")==FixResult::Applied,"recreate new file");
 {std::ofstream o(root/"drive_c"/"game"/"new.ini",std::ios::binary|std::ios::trunc);o<<"user-owned=true\n";}
 check(RestoreConfigFix(root,"drive_c/game/new.ini")==FixResult::Conflict,"created file changes protected");
 check(read(root/"drive_c"/"game"/"new.ini")=="user-owned=true\n","modified new file kept");
 {std::ofstream o(root/"drive_c"/"game"/"new.ini",std::ios::binary|std::ios::trunc);o<<"managed=true\n";}
 check(RestoreConfigFix(root,"drive_c/game/new.ini")==FixResult::Restored,"recovered after created file conflict");
 check(RestoreConfigFix(root,"drive_c/game/new.ini")==FixResult::NotApplied,"idempotent Unfix");
 check(ApplyConfigFix(root,"drive_c/game/settings.ini","original=3\n")==FixResult::Applied,"apply replacement after successful restore");
 check(read(file)=="original=3\n","replacement after restore");
 check(RestoreConfigFix(root,"drive_c/game/settings.ini")==FixResult::Restored,"restore repeated replacement");
 check(read(file)=="original=1\n","repeated replacement restored original");
 // A stale transaction file must not lead to a new backup, marker, or
 // destructive replacement. Recovery remains explicit until verified.
 const auto blocked=root/"drive_c"/"game"/"blocked.ini";
 {std::ofstream out(blocked,std::ios::binary);out<<"user-value=1\n";}
 const auto stale=fs::path(blocked.string()+".lua-den-restore-staging");
 {std::ofstream out(stale,std::ios::binary);out<<"recovery-bytes\n";}
 check(ApplyConfigFix(root,"drive_c/game/blocked.ini","patched\n")==FixResult::Conflict,
       "stale restore transaction blocks Apply");
 check(read(blocked)=="user-value=1\n","stale restore leaves user file unchanged");
 check(read(stale)=="recovery-bytes\n","stale transaction retained");
 check(!fs::exists(blocked.string()+".lua-den-original"),"stale transaction cannot create backup");
 fs::remove(stale,ec);
 check(ApplyConfigFix(root,"drive_c/game/blocked.ini","patched\n")==FixResult::Applied,
       "Apply works after stale transaction is resolved");
 check(RestoreConfigFix(root,"drive_c/game/blocked.ini")==FixResult::Restored,
       "recovered Apply can be undone");
 check(ApplyConfigFix(root,"../escape.ini","bad")==FixResult::UnsafePath,"reject traversal");
 check(ApplyConfigFix(root,fs::absolute(root/"escape.ini"),"bad")==FixResult::UnsafePath,"reject absolute path");
 check(ApplyConfigFix(root,"drive_c/game/settings.ini",std::string(1024*1024+1,'x'))==FixResult::TooLarge,"reject oversized payload");
 static auto no_sidecars=[](const fs::path& file){
  const auto s=file.string();
  for(const char* suffix:{".lua-den-original",".lua-den-created",".lua-den-applied",
      ".lua-den-temp",".lua-den-replace-staging",".lua-den-restore-staging"})
    if(fs::exists(fs::path(s+suffix)))return false;
  return true;
 };
 // Additional reversible-lifecycle regressions: repeated apply/restore, missing
 // originals, persistence failures, post-apply user edits, and invalid paths.
 const auto regress=root/"drive_c"/"regress";
 fs::create_directories(regress,ec);
 check(!ec,"regression fixture directory created");
 const auto main=regress/"graphics.ini";
 const auto sibling=regress/"audio.ini";
 {std::ofstream o(main,std::ios::binary);o<<"aa=1\r\nbb=2\n";}
 {std::ofstream o(sibling,std::ios::binary);o<<"volume=11\n";}
 const auto original=read(main);
 const auto sibling_original=read(sibling);
 check(ApplyConfigFix(root,"drive_c/regress/graphics.ini","aa=9\r\nbb=2\n")==FixResult::Applied,
       "apply first replacement");
 check(read(sibling)==sibling_original,"unrelated sibling settings preserved on apply");
 check(ApplyConfigFix(root,"drive_c/regress/graphics.ini","aa=9\r\nbb=2\n")==FixResult::AlreadyApplied,
       "repeated apply is refused");
 check(read(main)=="aa=9\r\nbb=2\n","repeated apply leaves the replacement in place");
 check(read(fs::path(main.string()+".lua-den-original"))==original,
       "repeated apply keeps the first original backup");
 check(RestoreConfigFix(root,"drive_c/regress/graphics.ini")==FixResult::Restored,"restore first cycle");
 check(read(main)==original,"original bytes restored exactly, including CR");
 check(read(sibling)==sibling_original,"unrelated sibling settings preserved on restore");
 check(ApplyConfigFix(root,"drive_c/regress/graphics.ini","aa=3\n")==FixResult::Applied,
       "re-apply after a complete restore cycle");
 check(RestoreConfigFix(root,"drive_c/regress/graphics.ini")==FixResult::Restored,"restore second cycle");
 check(read(main)==original,"second restore still returns the first original bytes");
 check(ApplyConfigFix(root,"drive_c/regress/graphics.ini","aa=4\n")==FixResult::Applied,"apply before user edit");
 {std::ofstream o(main,std::ios::binary|std::ios::trunc);o<<"user-tweaked=1\n";}
 {std::ofstream o(sibling,std::ios::binary|std::ios::trunc);o<<"volume=99\n";}
 check(RestoreConfigFix(root,"drive_c/regress/graphics.ini")==FixResult::Conflict,
       "user edits to the managed file are not overwritten");
 check(read(main)=="user-tweaked=1\n","managed file retains the user edit");
 check(read(sibling)=="volume=99\n","sibling user edit retained during conflict");
 {std::ofstream o(main,std::ios::binary|std::ios::trunc);o<<"aa=4\n";}
 check(RestoreConfigFix(root,"drive_c/regress/graphics.ini")==FixResult::Restored,
       "restore proceeds after the managed file is returned to the applied bytes");
 check(read(main)==original,"exact original restored after resolving the user edit");
 check(read(sibling)=="volume=99\n","sibling remains as the user left it");
 check(ApplyConfigFix(root,"drive_c/regress/graphics.ini","missing-target=1\n")==FixResult::Applied,
       "apply before deleting the managed file");
 fs::remove(main,ec);
 check(playden::sls::InspectConfigFix(root,"drive_c/regress/graphics.ini")==FixResult::Conflict,
       "inspect reports a missing managed file as an inconsistent fix");
 check(RestoreConfigFix(root,"drive_c/regress/graphics.ini")==FixResult::Restored,
       "restore recovers original bytes when the applied file is gone");
 check(read(main)==original,"missing applied file is replaced with the original bytes");
 check(no_sidecars(main),"restore of a missing file clears sidecars");
 check(ApplyConfigFix(root,"drive_c/regress/brand-new.ini","fresh=1\n")==FixResult::Applied,
       "create a file that had no original");
 fs::remove(regress/"brand-new.ini",ec);
 check(RestoreConfigFix(root,"drive_c/regress/brand-new.ini")==FixResult::Restored,
       "restore of a missing created file is a no-op cleanup");
 check(!fs::exists(regress/"brand-new.ini"),"created file remains absent");
 check(no_sidecars(regress/"brand-new.ini"),"created-file markers are removed");
 check(ApplyConfigFix(root,"drive_c/regress/graphics.ini","patched=1\n")==FixResult::Applied,
       "apply before deleting the backup sidecar");
 fs::remove(fs::path(main.string()+".lua-den-original"),ec);
 check(playden::sls::InspectConfigFix(root,"drive_c/regress/graphics.ini")==FixResult::Conflict,
       "inspect reports a leftover applied marker without a backup as a conflict");
 check(RestoreConfigFix(root,"drive_c/regress/graphics.ini")==FixResult::Conflict,
       "missing original backup cannot be invented or ignored");
 check(ApplyConfigFix(root,"drive_c/regress/graphics.ini","other=1\n")==FixResult::Conflict,
       "a leftover applied marker without a backup is a conflict, not a new apply");
 check(read(main)=="patched=1\n","file left unchanged when the original backup is missing");
 fs::remove(fs::path(main.string()+".lua-den-applied"),ec);
 {std::ofstream o(main,std::ios::binary|std::ios::trunc);o<<original;}
 check(ApplyConfigFix(root,"drive_c/regress/nested/dir/new.ini","created-deep=1\n")==FixResult::Applied,
       "apply creates missing parent directories for a new file");
 check(RestoreConfigFix(root,"drive_c/regress/nested/dir/new.ini")==FixResult::Restored,
       "restore removes the created nested file");
 check(!fs::exists(regress/"nested"/"dir"/"new.ini"),"nested created file removed");
 check(ApplyConfigFix(root,"","x")==FixResult::UnsafePath,"reject empty relative path");
 check(ApplyConfigFix({},"drive_c/regress/graphics.ini","x")==FixResult::UnsafePath,"reject empty root");
 check(ApplyConfigFix(root,".","x")==FixResult::UnsafePath,"reject dot path");
 check(ApplyConfigFix(root,"drive_c/regress/./graphics.ini","x")==FixResult::UnsafePath,"reject embedded dot");
 check(ApplyConfigFix(root,"drive_c/regress/../regress/graphics.ini","x")==FixResult::UnsafePath,"reject embedded traversal");
 check(RestoreConfigFix(root,"../escape.ini")==FixResult::UnsafePath,"restore rejects traversal");
 check(playden::sls::InspectConfigFix(root,"../escape.ini")==FixResult::UnsafePath,"inspect rejects traversal");
 check(ApplyConfigFix(root,"drive_c/regress","x")==FixResult::UnsafePath,"reject a directory target");
 check(ApplyConfigFix(root/"no-such-root","a.ini","x")==FixResult::UnsafePath,"missing root is unsafe to apply");
 check(RestoreConfigFix(root/"no-such-root","a.ini")==FixResult::UnsafePath,"missing root is unsafe to restore");
 const auto link=regress/"link.ini";
 if(make_symlink(main,link,false,"file symlink")) {
 check(ApplyConfigFix(root,"drive_c/regress/link.ini","owned=1\n")==FixResult::UnsafePath,
       "reject a symlink target");
 check(read(main)==original,"symlink apply does not follow or mutate the real file");
 check(no_sidecars(link),"symlink apply leaves no sidecars");
 fs::remove(link,ec);
 }
 const auto outside=fs::temp_directory_path()/"lua-den-config-fix-outside";
 fs::remove_all(outside,ec);
 fs::create_directories(outside,ec);
 {std::ofstream o(outside/"secret.ini",std::ios::binary);o<<"secret=1\n";}
 if(make_symlink(outside,regress/"escaped",true,"directory symlink")) {
 check(ApplyConfigFix(root,"drive_c/regress/escaped/secret.ini","pwned=1\n")==FixResult::UnsafePath,
       "reject a path that escapes through a directory symlink");
 check(read(outside/"secret.ini")=="secret=1\n","escaped file is unchanged");
 check(no_sidecars(outside/"secret.ini"),"escaped file has no sidecars");
 }
 if(make_symlink(sibling,fs::path(main.string()+".lua-den-original"),false,"symlink backup sidecar")) {
 check(ApplyConfigFix(root,"drive_c/regress/graphics.ini","x")==FixResult::UnsafePath,
       "reject a symlink backup sidecar");
 check(read(main)==original,"symlink sidecar does not change the config");
 check(read(sibling)=="volume=99\n","symlink sidecar target is not overwritten");
 fs::remove(fs::path(main.string()+".lua-den-original"),ec);
 }
 using playden::sls::testing::ConfigFixFault;
 using playden::sls::testing::ApplyConfigFixWithFault;
 using playden::sls::testing::RestoreConfigFixWithFault;
 const auto persist=regress/"persist.ini";
 {std::ofstream o(persist,std::ios::binary);o<<"keep=1\n";}
 const auto persist_original=read(persist);
 check(ApplyConfigFixWithFault(root,"drive_c/regress/persist.ini","new=1\n",ConfigFixFault::AfterOriginalBackup)==FixResult::IoError,
       "injected failure after backup");
 check(read(persist)==persist_original,"original preserved after backup-stage failure");
 check(no_sidecars(persist),"backup-stage failure rolls back sidecars");
 check(read(sibling)=="volume=99\n","sibling untouched after persistence failure");
 check(ApplyConfigFix(root,"drive_c/regress/persist.ini","new=1\n")==FixResult::Applied,
       "apply can be retried after a rolled-back backup failure");
 check(RestoreConfigFix(root,"drive_c/regress/persist.ini")==FixResult::Restored,
       "retry after backup failure can be undone");
 check(read(persist)==persist_original,"retry after backup failure restores original bytes");
 check(ApplyConfigFixWithFault(root,"drive_c/regress/created-fail.ini","x=1\n",ConfigFixFault::AfterCreatedMarker)==FixResult::IoError,
       "injected failure after the created-file marker");
 check(!fs::exists(regress/"created-fail.ini"),"failed create leaves no new file");
 check(no_sidecars(regress/"created-fail.ini"),"created-marker failure rolls back sidecars");
 check(ApplyConfigFix(root,"drive_c/regress/created-fail.ini","x=1\n")==FixResult::Applied,
       "create can be retried after a rolled-back failure");
 check(RestoreConfigFix(root,"drive_c/regress/created-fail.ini")==FixResult::Restored,
       "retried create can be undone");
 check(ApplyConfigFixWithFault(root,"drive_c/regress/persist.ini","new=1\n",ConfigFixFault::AfterAppliedSnapshot)==FixResult::IoError,
       "injected failure after the applied snapshot");
 check(read(persist)==persist_original,"original preserved after snapshot failure");
 check(no_sidecars(persist),"snapshot failure rolls back sidecars");
 check(ApplyConfigFixWithFault(root,"drive_c/regress/persist.ini","new=1\n",ConfigFixFault::AfterTempWrite)==FixResult::IoError,
       "injected failure after writing the temp replacement");
 check(read(persist)==persist_original,"original preserved after temp-write failure");
 check(no_sidecars(persist),"temp-write failure rolls back sidecars");
 check(ApplyConfigFixWithFault(root,"drive_c/regress/persist.ini","new=1\n",ConfigFixFault::FirstReplaceRename)==FixResult::Applied,
       "forced first-rename failure still applies via staging fallback");
 check(read(persist)=="new=1\n","fallback replacement wrote the new bytes");
 check(!fs::exists(fs::path(persist.string()+".lua-den-replace-staging")),
       "successful fallback removes the staging file");
 check(read(sibling)=="volume=99\n","fallback apply leaves sibling settings alone");
 check(RestoreConfigFix(root,"drive_c/regress/persist.ini")==FixResult::Restored,
       "fallback apply can be undone");
 check(read(persist)==persist_original,"fallback apply restores original bytes");
 check(ApplyConfigFixWithFault(root,"drive_c/regress/persist.ini","new=1\n",ConfigFixFault::AllReplaceRenames)==FixResult::IoError,
       "both replacement renames fail");
 check(read(persist)==persist_original,"original recovered after failed replacement");
 check(no_sidecars(persist),"failed replacement rolls back sidecars");
 check(ApplyConfigFix(root,"drive_c/regress/persist.ini","new=1\n")==FixResult::Applied,
       "apply can be retried after a failed replacement");
 check(RestoreConfigFixWithFault(root,"drive_c/regress/persist.ini",ConfigFixFault::RestoreBackupRename)==FixResult::IoError,
       "restore reports failure when installing the backup fails");
 check(read(persist)=="new=1\n","applied file recovered when backup install fails");
 check(fs::exists(fs::path(persist.string()+".lua-den-original")),
       "backup retained after failed restore");
 check(RestoreConfigFix(root,"drive_c/regress/persist.ini")==FixResult::Restored,
       "restore can be retried after a failed backup install");
 check(read(persist)==persist_original,"retried restore returns the original bytes");
 // Fault injection is per call: concurrent faulted and ordinary calls on
 // different files must never see each other's faults (race-free by design;
 // also run under ThreadSanitizer on Linux).
 {
  const int kThreads=8;
  std::atomic<int> thread_failures{0};
  std::vector<std::thread> pool;
  for(int i=0;i<kThreads;++i) {
   pool.emplace_back([&,i]{
    const std::string rel="drive_c/regress/concurrent-"+std::to_string(i)+".ini";
    const auto file=root/rel;
    const std::string before="keep="+std::to_string(i)+"\n";
    {std::ofstream o(file,std::ios::binary);o<<before;}
    for(int round=0;round<25;++round) {
     const auto fault=(i%2==0)?ConfigFixFault::AfterTempWrite:ConfigFixFault::AllReplaceRenames;
     if(ApplyConfigFixWithFault(root,rel,"new\n",fault)!=FixResult::IoError)++thread_failures;
     if(read(file)!=before)++thread_failures;
     if(ApplyConfigFix(root,rel,"new\n")!=FixResult::Applied)++thread_failures;
     if(RestoreConfigFixWithFault(root,rel,ConfigFixFault::RestoreBackupRename)!=FixResult::IoError)++thread_failures;
     if(read(file)!="new\n")++thread_failures;
     if(RestoreConfigFix(root,rel)!=FixResult::Restored)++thread_failures;
     if(read(file)!=before)++thread_failures;
    }
   });
  }
  for(auto& t:pool)t.join();
  check(thread_failures==0,"concurrent per-call fault injection is isolated between threads");
 }
 // ---- Regressions from the external review of this PR (recovery, partial sidecars, restore path re-check) ----
 {
  using namespace playden::sls::testing;
  const auto side=[](const fs::path& f,const char* suffix){return fs::path(f.string()+suffix);};
  const auto put=[](const fs::path& f,const std::string& body){std::ofstream o(f,std::ios::binary|std::ios::trunc);o<<body;};
  // Claim 1: the replacement rename fails AND moving the staged original back fails. The
  // original bytes must survive in more than one place, and later calls must not be stuck.
  for(int variant=0;variant<2;++variant) {
   const std::string name="review-recover"+std::to_string(variant)+".ini";
   const std::string rel="drive_c/regress/"+name;
   const auto f=regress/name;
   put(f,"keep=1\n");
   ConfigFixTestHooks h;
   h.faults=variant==0?std::vector<ConfigFixFault>{ConfigFixFault::AllReplaceRenames,ConfigFixFault::RecoveryRename}
                      :std::vector<ConfigFixFault>{ConfigFixFault::FirstReplaceRename,ConfigFixFault::ReplaceRetryRename,ConfigFixFault::RecoveryRename};
   check(ApplyConfigFixWithHooks(root,rel,"new=1\n",h)==FixResult::IoError,"claim1: apply reports failure when recovery also fails");
   check(!fs::exists(f)&&read(side(f,".lua-den-replace-staging"))=="keep=1\n","claim1: original bytes stay in staging");
   check(fs::exists(side(f,".lua-den-original"))&&read(side(f,".lua-den-original"))=="keep=1\n",
         "claim1: backup is not deleted while the target is not restored");
   if(variant==0) {
    check(ApplyConfigFix(root,rel,"new=1\n")==FixResult::Applied,"claim1: a later apply recovers the original and applies");
    check(read(f)=="new=1\n"&&!fs::exists(side(f,".lua-den-replace-staging")),"claim1: applied after recovery, staging gone");
    check(RestoreConfigFix(root,rel)==FixResult::Restored&&read(f)=="keep=1\n"&&no_sidecars(f),"claim1: undo returns the original bytes");
   } else {
    check(RestoreConfigFix(root,rel)==FixResult::NotApplied,"claim1: restore after an incomplete apply reports nothing applied");
    check(read(f)=="keep=1\n"&&no_sidecars(f),"claim1: restore recovers the original and clears leftovers");
    check(ApplyConfigFix(root,rel,"new=1\n")==FixResult::Applied&&RestoreConfigFix(root,rel)==FixResult::Restored&&
          read(f)=="keep=1\n"&&no_sidecars(f),"claim1: normal apply/undo works afterwards");
   }
  }
  // Same class, restore side: installing the backup fails and the staged applied file cannot be moved back.
  for(int variant=0;variant<2;++variant) {
   const std::string name="review-restore"+std::to_string(variant)+".ini";
   const std::string rel="drive_c/regress/"+name;
   const auto f=regress/name;
   put(f,"keep=1\n");
   check(ApplyConfigFix(root,rel,"new=1\n")==FixResult::Applied,"claim1b: apply");
   ConfigFixTestHooks h;
   h.faults={ConfigFixFault::RestoreBackupRename,ConfigFixFault::RecoveryRename};
   check(RestoreConfigFixWithHooks(root,rel,h)==FixResult::IoError,"claim1b: restore fails");
   check(!fs::exists(f)&&read(side(f,".lua-den-restore-staging"))=="new=1\n"&&fs::exists(side(f,".lua-den-original")),
         "claim1b: applied bytes staged, backup kept");
   if(variant==0) {
    check(ApplyConfigFix(root,rel,"other\n")==FixResult::AlreadyApplied&&read(f)=="new=1\n"&&!fs::exists(side(f,".lua-den-restore-staging")),
          "claim1b: a later apply first recovers the applied file");
   }
   check(RestoreConfigFix(root,rel)==FixResult::Restored&&read(f)=="keep=1\n"&&no_sidecars(f),"claim1b: a later restore completes");
  }
  // Claim 2: a failed (disk-full style) snapshot or temp write leaves no partial sidecar behind.
  for(const auto fault:{ConfigFixFault::SnapshotWriteFailure,ConfigFixFault::TempWriteFailure}) {
   for(int existing=0;existing<2;++existing) {
    const std::string name=std::string("review-partial-")+(fault==ConfigFixFault::SnapshotWriteFailure?"snap":"temp")+(existing?"-old":"-new")+".ini";
    const std::string rel="drive_c/regress/"+name;
    const auto f=regress/name;
    if(existing)put(f,"keep=1\n");
    check(ApplyConfigFixWithFault(root,rel,"new=1\n",fault)==FixResult::IoError,"claim2: partial sidecar write reports failure");
    check(no_sidecars(f),"claim2: no partial sidecar remains");
    check(existing?read(f)=="keep=1\n":!fs::exists(f),"claim2: target untouched");
    check(ApplyConfigFix(root,rel,"new=1\n")==FixResult::Applied,"claim2: apply works again");
    check(RestoreConfigFix(root,rel)==FixResult::Restored&&no_sidecars(f)&&(existing?read(f)=="keep=1\n":!fs::exists(f)),"claim2: undo works again");
   }
  }
  // Claim 3: restore re-checks containment after the directory step (race modelled by a hook).
  {
   const auto dir=regress/"swap";
   const auto real=regress/"swap-real";
   const auto elsewhere=fs::temp_directory_path()/"lua-den-config-fix-swap-outside";
   fs::remove_all(elsewhere,ec);fs::remove_all(dir,ec);fs::remove_all(real,ec);
   fs::create_directories(dir,ec);fs::create_directories(elsewhere,ec);
   const auto f=dir/"settings.ini";
   put(f,"keep=1\n");
   check(ApplyConfigFix(root,"drive_c/regress/swap/settings.ini","new=1\n")==FixResult::Applied,"claim3: apply");
   fs::remove(f,ec);                                                       // target gone, backup still present
   put(elsewhere/"settings.ini.lua-den-original","evil=1\n");              // attacker-prepared copy
   ConfigFixTestHooks h;
   bool swapped=false;
   h.after_directory_step=[&]{
    std::error_code e;
    fs::rename(dir,real,e);
    std::error_code l;
    fs::create_directory_symlink(elsewhere,dir,l);
    swapped=!e&&!l;
   };
   // Symlink creation may be unavailable on Windows; then the scenario cannot be built.
   if(make_symlink(elsewhere,regress/"swap-probe",true,"restore re-check directory symlink")) {
    fs::remove(regress/"swap-probe",ec);
    const auto result=RestoreConfigFixWithHooks(root,"drive_c/regress/swap/settings.ini",h);
    check(swapped,"claim3: fixture swapped the parent directory");
    check(result==FixResult::UnsafePath,"claim3: restore rejects a parent swapped to an escaping symlink");
    check(!fs::exists(elsewhere/"settings.ini"),"claim3: nothing was installed outside the root");
    fs::remove(dir,ec);fs::rename(real,dir,ec);
    check(RestoreConfigFix(root,"drive_c/regress/swap/settings.ini")==FixResult::Restored&&read(f)=="keep=1\n",
          "claim3: the original backup is still restorable afterwards");
   }
   fs::remove_all(elsewhere,ec);
  }
 }
 const auto ro=regress/"readonly";
 fs::create_directories(ro,ec);
 const auto rofile=ro/"settings.ini";
 {std::ofstream o(rofile,std::ios::binary);o<<"lock=1\n";}
 fs::permissions(ro,fs::perms::owner_read|fs::perms::owner_exec|
                 fs::perms::group_read|fs::perms::group_exec|
                 fs::perms::others_read|fs::perms::others_exec);
 // Permission bits do not block writes on Windows or for a privileged Linux
 // user. Probe the restriction first; skip and report if it is not enforced.
 bool ro_enforced=true;
 {std::ofstream probe(ro/"probe.tmp",std::ios::binary);
  if(probe){ro_enforced=false;probe.close();fs::remove(ro/"probe.tmp",ec);}}
 if(ro_enforced) {
 const auto ro_result=ApplyConfigFix(root,"drive_c/regress/readonly/settings.ini","lock=2\n");
 fs::permissions(ro,fs::perms::owner_all);
 check(ro_result==FixResult::IoError,"unwritable directory surfaces as a persistence failure");
 check(read(rofile)=="lock=1\n","read-only directory leaves the original intact");
 check(no_sidecars(rofile),"read-only directory leaves no sidecars");
 } else {
 fs::permissions(ro,fs::perms::owner_all);
 std::cout<<"SKIP: read-only directory fixture not enforced on this platform/user; unwritable-directory assertions not run\n";
 ++g_skipped_fixtures;
 }
 playden::sls::CuratedConfigFix vetted{12345,"local-config","Trusted local test fix","drive_c/game/curated.ini","enabled=1\n","1.0"};
 playden::sls::VerifiedGameRoot authorized{12345,root,"1.0",true,true,true};
 check(playden::sls::CheckGameFixAvailability(authorized,{vetted})==playden::sls::GameFixAvailability::Available,"curated fix is available");
 auto guarded=vetted;
 guarded.relative_path="drive_c/game/settings.ini";
 guarded.expected_original="incorrect-original\\n";
 check(playden::sls::ApplyCuratedGameFix(authorized,guarded)==FixResult::Conflict,
       "vetted fix rejects unexpected original content");
 check(playden::sls::InspectConfigFix(root,guarded.relative_path)!=FixResult::Applied,
       "rejected guarded fix leaves no applied marker");
 guarded.expected_original=read(root/guarded.relative_path);
 check(playden::sls::ApplyCuratedGameFix(authorized,guarded)==FixResult::Applied,
       "vetted fix accepts matching original contents");
 check(playden::sls::RemoveCuratedGameFix(authorized,guarded)==FixResult::Restored,
       "guarded fix can be reversed");
 {
   using namespace playden::sls;
   auto denied=LocalConfigFileFixAdapter();
   denied.capabilities.config_files=false;
   int called=0;
   denied.apply_config=[&](const fs::path&,const fs::path&,std::string_view) {
     ++called; return FixResult::Applied;
   };
   check(ApplyCuratedGameFixWithAdapter(authorized,vetted,denied)==FixResult::UnsafePath &&
         called==0,"unsupported host capability blocks fix before callbacks");
   auto allowed=LocalConfigFileFixAdapter();
   allowed.apply_config=[&](const fs::path& base,const fs::path& path,std::string_view bytes) {
     ++called; return ApplyConfigFix(base,path,bytes);
   };
   check(ApplyCuratedGameFixWithAdapter(authorized,vetted,allowed)==FixResult::Applied &&
         called==1,"platform adapter applies vetted config fix");
   check(RemoveCuratedGameFixWithAdapter(authorized,vetted,denied)==FixResult::UnsafePath,
         "capability also blocks Unfix");
   check(RemoveCuratedGameFixWithAdapter(authorized,vetted,allowed)==FixResult::Restored,
         "platform adapter reverses change");
   auto unsupported_operation=vetted;
   unsupported_operation.operation=FixOperation::Proton;
   check(!ValidCuratedDefinition(unsupported_operation) &&
         ApplyCuratedGameFixWithAdapter(authorized,unsupported_operation,allowed)==FixResult::UnsafePath,
         "unsupported fix operations cannot be silently treated as config edits");
 }
 check(playden::sls::ApplyCuratedGameFix(authorized,vetted)==FixResult::Applied,"curated fix applies to verified game");
 auto upgraded=authorized;upgraded.version="2.0";
 check(playden::sls::InspectConfigFix(root,vetted.relative_path)==FixResult::Applied,"fix remains present after version changes");
 check(playden::sls::RemoveCuratedGameFix(upgraded,vetted)==FixResult::Restored,"Unfix remains available after game update");
 {
   using namespace playden::sls;
   int lookups=0;
   const auto listings=DiscoverFixListings(12345,"Fixture Game",
       {"perondepot"},{"luatools-catalog"},{"ryuu"},
       [&](std::string_view id,std::uint32_t app,std::string_view name,std::vector<std::string>* labels) {
         ++lookups;
         check(id=="ryuu" && app==12345 && name=="Fixture Game","bounded lookup uses selected provider");
         labels->push_back("Example listing");
         return true;
       });
   check(lookups==1 && listings.matches.size()==1 && listings.matches[0].source_id=="ryuu",
         "only enabled and configured source queried");
   check(listings.attempts.size()==kFixSources.size() &&
         listings.attempts[1].status==FixSourceStatus::Disabled &&
         listings.attempts[2].status==FixSourceStatus::AdapterUnavailable &&
         listings.attempts[4].status==FixSourceStatus::AdapterUnavailable,
         "disabled and unsupported adapters never queried");
   const auto independent=DiscoverFixListingsHttp(12345,"Fixture Game",{}, {},
       {"ryuu","perondepot","luatools-direct","nerai"},
       [](std::string_view id,std::uint32_t,std::string_view) -> FixLookupResponse {
         if(id=="ryuu") return {404,{"Not actually available"}};
         if(id=="perondepot") throw std::runtime_error("connection timed out");
         if(id=="luatools-direct") return {503,{"Service unavailable"}};
         if(id=="nerai") return {200,{"Verified listing"}};
         return {0,{}};
       });
   check(independent.matches.size()==1 && independent.matches[0].source_id=="nerai",
         "404 timeout and 503 do not display phantom fixes or suppress good provider");
   check(independent.attempts[0].status==FixSourceStatus::NoMatch &&
         independent.attempts[1].status==FixSourceStatus::LookupFailed &&
         independent.attempts[2].status==FixSourceStatus::LookupFailed &&
         independent.attempts[3].status==FixSourceStatus::Found,
         "provider errors are reported independently");
   const auto missing=DiscoverFixListings(12345,"Fixture Game",{}, {}, {"luatools-catalog"},
       [](std::string_view,std::uint32_t,std::string_view,std::vector<std::string>*) { return true; });
   check(missing.attempts[4].status==FixSourceStatus::MissingAccount,
         "account-gated source refuses unauthenticated discovery");
 }
 check(playden::sls::kFixSources.size()==7, "SLSDeck fix provider registry contains seven source families");
 for (const auto& source : playden::sls::kFixSources) {
   auto sourced=vetted;
   sourced.source_id=std::string(source.id);
   check(playden::sls::ValidCuratedDefinition(sourced), "recognized SLSDeck fix source is valid metadata");
 }
 auto unknown_source=vetted;
 unknown_source.source_id="unknown-provider";
 check(!playden::sls::ValidCuratedDefinition(unknown_source), "unknown fix source metadata rejected");
 auto malformed=vetted;
 malformed.id="../cross-game";
 check(!playden::sls::ValidCuratedDefinition(malformed),"reject action-key injection");
 check(playden::sls::ApplyCuratedGameFix(authorized,malformed)==FixResult::UnsafePath,"invalid fix id cannot apply");
 malformed=vetted;
 malformed.relative_path="../escape.ini";
 check(!playden::sls::ValidCuratedDefinition(malformed),"reject traversal metadata");
 check(playden::sls::CheckGameFixAvailability(authorized,{malformed})==playden::sls::GameFixAvailability::NoDefinitions,
       "unsafe fix definition not listed");
 malformed=vetted;
 malformed.replacement.assign(1024*1024+1,'x');
 check(!playden::sls::ValidCuratedDefinition(malformed),"reject oversized curated payload");
 malformed=vetted;
 malformed.steam_app_id=0;
 check(!playden::sls::ValidCuratedDefinition(malformed),"reject missing AppID");
 auto no_install=authorized; no_install.installed=false;
 check(playden::sls::ApplyCuratedGameFix(no_install,vetted)==FixResult::UnsafePath,"no catalog-only fix application");
 auto disappeared=authorized; disappeared.root=root/"disconnected-drive";
 check(playden::sls::CheckGameFixAvailability(disappeared,{vetted})==playden::sls::GameFixAvailability::StorageUnavailable,
       "deleted or disconnected game directory not fix eligible");
 check(playden::sls::ApplyCuratedGameFix(disappeared,vetted)==FixResult::UnsafePath,
       "reject applying to missing installation directory");
 check(playden::sls::RemoveCuratedGameFix(disappeared,vetted)==FixResult::UnsafePath,
       "reject restoring through missing installation directory");
 auto other=authorized; other.app_id=12346;
 check(playden::sls::ApplyCuratedGameFix(other,vetted)==FixResult::UnsafePath,"no cross-game fix");
 auto unsupported=authorized; unsupported.runtime_supported=false;
 check(playden::sls::ApplyCuratedGameFix(unsupported,vetted)==FixResult::UnsafePath,"no unsupported-runtime fix");
 auto mismatch=authorized; mismatch.version="2.0";
 check(playden::sls::CheckGameFixAvailability(mismatch,{vetted})==playden::sls::GameFixAvailability::VersionMismatch,"version mismatch surfaced");
 fs::remove_all(root,ec);
 fs::remove_all(fs::temp_directory_path()/"lua-den-config-fix-outside",ec);
 if(g_skipped_fixtures)std::cout<<"PASS (with "<<g_skipped_fixtures<<" skipped fixture group(s), see SKIP lines): reversible config fixes and path safety\n";
 else std::cout<<"PASS: reversible config fixes and path safety\n";
}
