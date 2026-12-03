#include "sls/config_fix.h"
#include <fstream>
#include <iterator>
#include <algorithm>
#include <system_error>
namespace playden::sls {
namespace {
namespace fs=std::filesystem;
constexpr std::uintmax_t kMaxBytes=1024*1024;
// Per-call fault plan. It lives on the caller's stack, so there is no shared
// mutable state: concurrent calls (and production calls, which always pass
// ConfigFixFault::None) can never observe or consume each other's faults.
class FaultPlan {
 public:
  explicit FaultPlan(const testing::ConfigFixTestHooks& hooks):armed_(hooks.faults),hook_(hooks.after_directory_step) {}
  bool Take(testing::ConfigFixFault fault) {
    for(auto it=armed_.begin();it!=armed_.end();++it)
      if(*it==fault&&fault!=testing::ConfigFixFault::None){armed_.erase(it);return true;}
    return false;
  }
  void AfterDirectoryStep() const {if(hook_)hook_();}
 private:
  std::vector<testing::ConfigFixFault> armed_;
  std::function<void()> hook_;
};
// Writes `text` and closes the file before returning. With `inject_failure` only half is
// written and the write is reported as failed (disk-full model).
bool WriteSidecar(const fs::path& path,std::string_view text,bool inject_failure) {
  std::ofstream out(path,std::ios::binary|std::ios::trunc);
  if(!out)return false;
  const auto size=inject_failure?text.size()/2:text.size();
  out.write(text.data(),static_cast<std::streamsize>(size));
  out.flush();
  return out&&!inject_failure;
}
bool SafePath(const fs::path& root,const fs::path& relative,fs::path* target) {
  if(root.empty()||relative.empty()||relative.is_absolute()||relative.has_root_name())return false;
  for(const auto& piece:relative)if(piece==".."||piece=="."||piece.empty())return false;
  std::error_code ec;
  const auto base=fs::weakly_canonical(root,ec);
  if(ec||!fs::is_directory(base,ec)||ec)return false;
  const auto candidate=(base/relative).lexically_normal();
  const auto parent=fs::weakly_canonical(candidate.parent_path(),ec);
  if(ec)return false;
  auto a=parent.begin(),b=base.begin();
  for(;b!=base.end();++a,++b)if(a==parent.end()||*a!=*b)return false;
  ec.clear();
  if(fs::is_symlink(candidate,ec))return false;
  // Missing targets are valid for file-creation fixes.
  if(ec && ec!=std::errc::no_such_file_or_directory)return false;
  *target=candidate;
  return true;
}
struct Sidecars {
  fs::path backup,created,applied,temp,replace_staging,restore_staging;
};
Sidecars MakeSidecars(const fs::path& target) {
  const auto s=target.string();
  return {fs::path(s+".lua-den-original"),
          fs::path(s+".lua-den-created"),
          fs::path(s+".lua-den-applied"),
          fs::path(s+".lua-den-temp"),
          fs::path(s+".lua-den-replace-staging"),
          fs::path(s+".lua-den-restore-staging")};
}
void RemoveQuietly(const fs::path& path) {
  std::error_code ignore;
  fs::remove(path,ignore);
}
// Drop artifacts created by a failed Apply. Never deletes the live target.
void RollbackApply(const Sidecars& sc,bool remove_backup,bool remove_created,
                   bool remove_applied,bool remove_temp) {
  if(remove_temp)RemoveQuietly(sc.temp);
  if(remove_applied)RemoveQuietly(sc.applied);
  if(remove_created)RemoveQuietly(sc.created);
  if(remove_backup)RemoveQuietly(sc.backup);
}
bool RegularNoSymlink(const fs::path& path) {
  std::error_code ec;
  return fs::is_regular_file(path,ec)&&!ec&&!fs::is_symlink(path,ec)&&!ec;
}
// True only if both files are readable, bounded and byte-identical.
bool SameBytes(const fs::path& a,const fs::path& b) {
  std::error_code ec;
  if(!RegularNoSymlink(a)||!RegularNoSymlink(b))return false;
  const auto size=fs::file_size(a,ec);
  if(ec||size>kMaxBytes||fs::file_size(b,ec)!=size||ec)return false;
  std::ifstream x(a,std::ios::binary),y(b,std::ios::binary);
  if(!x||!y)return false;
  return std::equal(std::istreambuf_iterator<char>(x),std::istreambuf_iterator<char>(),
                    std::istreambuf_iterator<char>(y),std::istreambuf_iterator<char>());
}
// A previous Apply or Restore may have been interrupted after moving a file into a staging
// sidecar. Put staged data back when that is safe, so later calls are not stuck on it.
// Nothing is deleted unless the target is verifiably back in its prior state; anything
// ambiguous is reported as Conflict and left untouched. Returns true when state is usable.
bool RecoverInterrupted(const Sidecars& sc,const fs::path& target,FixResult* result) {
  std::error_code ec;
  const auto fail=[&](FixResult r){*result=r;return false;};
  // Restore moved the applied file aside and could not install the backup: put it back.
  if(fs::exists(sc.restore_staging,ec)||ec) {
    if(ec)return fail(FixResult::IoError);
    if(fs::is_symlink(sc.restore_staging,ec)||ec)return fail(FixResult::UnsafePath);
    if(fs::exists(target,ec)||ec)return fail(ec?FixResult::IoError:FixResult::Conflict);
    fs::rename(sc.restore_staging,target,ec);
    if(ec)return fail(FixResult::IoError);
  }
  if(fs::exists(sc.replace_staging,ec)||ec) {
    if(ec)return fail(FixResult::IoError);
    if(fs::is_symlink(sc.replace_staging,ec)||ec)return fail(FixResult::UnsafePath);
    const bool target_exists=fs::exists(target,ec);
    if(ec)return fail(FixResult::IoError);
    if(target_exists) {
      // An Apply that finished but could not delete the staged original: the staged copy
      // is redundant only if everything matches what Apply recorded.
      const bool finished=!fs::exists(sc.temp,ec)&&!ec&&SameBytes(target,sc.applied)&&
                          SameBytes(sc.replace_staging,sc.backup);
      if(!finished)return fail(FixResult::Conflict);
      fs::remove(sc.replace_staging,ec);
      if(ec)return fail(FixResult::IoError);
      return true;
    }
    fs::rename(sc.replace_staging,target,ec);
    if(ec)return fail(FixResult::IoError);
    // An Apply that never finished leaves its temp file, snapshot and backup. Drop them
    // only once the restored target is byte-identical to the backup.
    if(fs::exists(sc.temp,ec)&&!ec) {
      if(!SameBytes(target,sc.backup))return fail(FixResult::Conflict);
      RemoveQuietly(sc.temp);
      RemoveQuietly(sc.applied);
      RemoveQuietly(sc.backup);
    }
  }
  return true;
}
}
static FixResult ApplyImpl(const fs::path& root,const fs::path& relative,std::string_view text,
                           const testing::ConfigFixTestHooks& hooks){
  FaultPlan faults(hooks);
  if(text.size()>kMaxBytes)return FixResult::TooLarge;
  fs::path target;
  if(!SafePath(root,relative,&target))return FixResult::UnsafePath;
  std::error_code ec;
  const bool target_exists=fs::exists(target,ec);
  if(ec)return FixResult::IoError;
  if(target_exists && fs::is_directory(target,ec))return FixResult::UnsafePath;
  if(ec)return FixResult::IoError;
  const auto sc=MakeSidecars(target);
  {
    FixResult recovery=FixResult::IoError;
    if(!RecoverInterrupted(sc,target,&recovery))return recovery;
  }
  // Check for interrupted transactions BEFORE producing a backup or marker.
  // Refuse to overwrite any sidecar that might contain recovery data.
  for(const auto& sidecar : {sc.temp,sc.replace_staging,sc.restore_staging}) {
    if(fs::exists(sidecar,ec))return FixResult::Conflict;
    if(ec)return FixResult::IoError;
    if(fs::is_symlink(sidecar,ec))return FixResult::UnsafePath;
    if(ec && ec!=std::errc::no_such_file_or_directory)return FixResult::IoError;
    ec.clear();
  }
  for(const auto& sidecar : {sc.backup,sc.created,sc.applied}) {
    if(fs::is_symlink(sidecar,ec))return FixResult::UnsafePath;
    if(ec && ec!=std::errc::no_such_file_or_directory)return FixResult::IoError;
    ec.clear();
  }
  const bool has_backup=fs::exists(sc.backup,ec);
  if(ec)return FixResult::IoError;
  const bool has_created=fs::exists(sc.created,ec);
  if(ec)return FixResult::IoError;
  const bool has_applied=fs::exists(sc.applied,ec);
  if(ec)return FixResult::IoError;
  if(has_applied && !has_backup && !has_created)return FixResult::Conflict;
  if(has_backup||has_created||has_applied)return FixResult::AlreadyApplied;
  const bool existed=fs::exists(target,ec);
  if(ec)return FixResult::IoError;
  bool made_backup=false,made_created=false,made_applied=false,made_temp=false;
  auto fail=[&](){
    RollbackApply(sc,made_backup,made_created,made_applied,made_temp);
    return FixResult::IoError;
  };
  if(existed) {
    if(!fs::is_regular_file(target,ec)||ec||fs::file_size(target,ec)>kMaxBytes||ec)return FixResult::UnsafePath;
    fs::copy_file(target,sc.backup,fs::copy_options::none,ec);
    if(ec) {
      RemoveQuietly(sc.backup);   // a failed copy (disk full) may leave a partial file; none existed before
      return FixResult::IoError;
    }
    made_backup=true;
    if(faults.Take(testing::ConfigFixFault::AfterOriginalBackup))return fail();
  } else {
    fs::create_directories(target.parent_path(),ec);
    if(ec)return FixResult::IoError;
    if(!SafePath(root,relative,&target))return FixResult::UnsafePath;
    {
      // Close the marker before any rollback can remove it: Windows refuses to
      // delete a file that is still open.
      std::ofstream marker(sc.created,std::ios::binary);
      if(!marker)return FixResult::IoError;
      marker.close();
      if(marker.fail()) {
        RemoveQuietly(sc.created);
        return FixResult::IoError;
      }
    }
    made_created=true;
    if(faults.Take(testing::ConfigFixFault::AfterCreatedMarker))return fail();
  }
  // Snapshot exactly what was applied, so Unfix refuses to overwrite changes.
  // Refuse stale/foreign sidecars rather than truncating them.
  if(fs::exists(sc.temp,ec)||fs::exists(sc.applied,ec)) {
    fail();
    return ec?FixResult::IoError:FixResult::Conflict;
  }
  if(ec)return fail();
  // Mark before writing: a failed write may leave a partial file, and no such file existed
  // before (checked above), so rollback owns it.
  made_applied=true;
  if(!WriteSidecar(sc.applied,text,faults.Take(testing::ConfigFixFault::SnapshotWriteFailure)))return fail();
  if(faults.Take(testing::ConfigFixFault::AfterAppliedSnapshot))return fail();
  made_temp=true;
  if(!WriteSidecar(sc.temp,text,faults.Take(testing::ConfigFixFault::TempWriteFailure)))return fail();
  if(faults.Take(testing::ConfigFixFault::AfterTempWrite))return fail();
  // Existing file remains protected in the backup until restore.
  const bool fail_all=faults.Take(testing::ConfigFixFault::AllReplaceRenames);
  const bool fail_first=fail_all||faults.Take(testing::ConfigFixFault::FirstReplaceRename);
  if(!fail_first) {
    fs::rename(sc.temp,target,ec);
  }
  if(fail_first || ec) {
    // Never remove an existing user file before a replacement is safely staged.
    const auto& staging=sc.replace_staging;
    std::error_code staging_error;
    if(!fs::exists(target,staging_error) || staging_error ||
       fs::exists(staging,staging_error) || staging_error)return fail();
    fs::rename(target,staging,staging_error);
    if(staging_error)return fail();
    // Returns true only if the original is back at the target. If it is not, nothing is
    // deleted: the original stays in the staging file and in the backup, and the next
    // Apply/Restore moves it back (RecoverInterrupted).
    auto recover_target=[&](){
      if(faults.Take(testing::ConfigFixFault::RecoveryRename))return false;
      std::error_code recovery;
      fs::rename(staging,target,recovery);
      return !recovery;
    };
    if(fail_all) {
      if(!recover_target())return FixResult::IoError;
      return fail();
    }
    ec.clear();
    if(faults.Take(testing::ConfigFixFault::ReplaceRetryRename))ec=std::make_error_code(std::errc::io_error);
    else fs::rename(sc.temp,target,ec);
    if(ec) {
      if(!recover_target())return FixResult::IoError;
      return fail();
    }
    fs::remove(staging,staging_error);
    if(staging_error)return FixResult::IoError;
  }
  return FixResult::Applied;
}
FixResult InspectConfigFix(const fs::path& root,const fs::path& relative) {
  fs::path target;
  if(!SafePath(root,relative,&target))return FixResult::UnsafePath;
  const auto sc=MakeSidecars(target);
  std::error_code ec;
  const bool has_backup=fs::exists(sc.backup,ec);
  if(ec)return FixResult::IoError;
  const bool has_created=fs::exists(sc.created,ec);
  if(ec)return FixResult::IoError;
  if(!has_backup && !has_created) {
    const bool has_applied=fs::exists(sc.applied,ec);
    if(ec)return FixResult::IoError;
    return has_applied?FixResult::Conflict:FixResult::NotApplied;
  }
  if(!fs::is_regular_file(sc.applied,ec)||ec||fs::is_symlink(sc.applied,ec)||ec)
     return FixResult::Conflict;
  if(!fs::is_regular_file(target,ec)||ec||fs::is_symlink(target,ec)||ec)
     return FixResult::Conflict;
  const auto actual_size=fs::file_size(target,ec);
  if(ec)return FixResult::IoError;
  const auto expected_size=fs::file_size(sc.applied,ec);
  if(ec)return FixResult::IoError;
  if(actual_size>kMaxBytes||expected_size>kMaxBytes)return FixResult::Conflict;
  std::ifstream actual(target,std::ios::binary),expected(sc.applied,std::ios::binary);
  if(!actual||!expected)return FixResult::IoError;
  return std::equal(std::istreambuf_iterator<char>(actual),std::istreambuf_iterator<char>(),
                    std::istreambuf_iterator<char>(expected),std::istreambuf_iterator<char>())
         ? FixResult::Applied : FixResult::Conflict;
}
static FixResult RestoreImpl(const fs::path& root,const fs::path& relative,
                             const testing::ConfigFixTestHooks& hooks){
  FaultPlan faults(hooks);
  fs::path target;
  if(!SafePath(root,relative,&target))return FixResult::UnsafePath;
  const auto sc=MakeSidecars(target);
  {
    FixResult recovery=FixResult::IoError;
    if(!RecoverInterrupted(sc,target,&recovery))return recovery;
  }
  std::error_code ec;
  const bool has_backup=fs::exists(sc.backup,ec);
  if(ec)return FixResult::IoError;
  const bool has_created=fs::exists(sc.created,ec);
  if(ec)return FixResult::IoError;
  if(!has_backup && !has_created) {
    const bool has_applied=fs::exists(sc.applied,ec);
    if(ec)return FixResult::IoError;
    return has_applied?FixResult::Conflict:FixResult::NotApplied;
  }
  const bool target_exists=fs::exists(target,ec);
  if(ec)return FixResult::IoError;
  if(target_exists) {
    if(!fs::is_regular_file(sc.applied,ec)||ec||fs::is_symlink(sc.applied,ec)||ec)return FixResult::Conflict;
    if(!fs::is_regular_file(target,ec)||ec||fs::is_symlink(target,ec)||ec)return FixResult::Conflict;
    if(fs::file_size(target,ec)>kMaxBytes||ec||fs::file_size(sc.applied,ec)>kMaxBytes||ec)return FixResult::Conflict;
    // Windows refuses deletion of an applied snapshot still held open here.
    // Scope input streams so they close before restoration modifies these paths.
    {
      std::ifstream actual(target,std::ios::binary),expected(sc.applied,std::ios::binary);
      if(!actual||!expected)return FixResult::IoError;
      if(!std::equal(std::istreambuf_iterator<char>(actual),std::istreambuf_iterator<char>(),
                     std::istreambuf_iterator<char>(expected),std::istreambuf_iterator<char>()))
         return FixResult::Conflict;
    }
  } else if(!has_backup) {
    // A created file was already removed. Drop leftover markers only.
    fs::remove(sc.created,ec);
    if(ec)return FixResult::IoError;
    fs::remove(sc.applied,ec);
    return ec?FixResult::IoError:FixResult::Restored;
  }
  if(has_backup) {
    if(fs::is_symlink(sc.backup,ec)||ec||!fs::is_regular_file(sc.backup,ec)||ec)return FixResult::UnsafePath;
    if(fs::file_size(sc.backup,ec)>kMaxBytes||ec)return FixResult::Conflict;
    if(target_exists) {
      // Windows cannot replace an open destination with rename. Stage the
      // applied target first, then roll back if installing the backup fails.
      if(fs::exists(sc.restore_staging,ec))return FixResult::Conflict;
      if(ec)return FixResult::IoError;
      fs::rename(target,sc.restore_staging,ec);
      if(ec)return FixResult::IoError;
      const bool fail_restore=faults.Take(testing::ConfigFixFault::RestoreBackupRename);
      if(!fail_restore)fs::rename(sc.backup,target,ec);
      if(fail_restore || ec) {
        std::error_code recovery;
        if(!faults.Take(testing::ConfigFixFault::RecoveryRename))
          fs::rename(sc.restore_staging,target,recovery);
        return FixResult::IoError;
      }
      fs::remove(sc.restore_staging,ec);
      if(ec)return FixResult::IoError;
    } else {
      fs::create_directories(target.parent_path(),ec);
      if(ec)return FixResult::IoError;
      faults.AfterDirectoryStep();
      // Re-validate containment after the directory step, as Apply does. This narrows but
      // cannot close the check-then-rename window: without handle-based filesystem calls
      // a parent swapped after this point is still followed by the rename.
      if(!SafePath(root,relative,&target))return FixResult::UnsafePath;
      fs::rename(sc.backup,target,ec);
      if(ec)return FixResult::IoError;
    }
    fs::remove(sc.applied,ec);
    if(ec)return FixResult::IoError;
    fs::remove(sc.created,ec);
    return ec?FixResult::IoError:FixResult::Restored;
  }
  if(has_created) {
    if(target_exists) {
      fs::remove(target,ec);if(ec)return FixResult::IoError;
    }
    fs::remove(sc.created,ec);
    if(ec)return FixResult::IoError;
    fs::remove(sc.applied,ec);
    return ec?FixResult::IoError:FixResult::Restored;
  }
  return FixResult::NotApplied;
}
FixResult ApplyConfigFix(const fs::path& root,const fs::path& relative,std::string_view text){
  return ApplyImpl(root,relative,text,testing::ConfigFixTestHooks{});
}
FixResult RestoreConfigFix(const fs::path& root,const fs::path& relative){
  return RestoreImpl(root,relative,testing::ConfigFixTestHooks{});
}
FixResult testing::ApplyConfigFixWithFault(const fs::path& root,const fs::path& relative,
                                           std::string_view text,ConfigFixFault fault){
  return ApplyImpl(root,relative,text,ConfigFixTestHooks{{fault},{}});
}
FixResult testing::RestoreConfigFixWithFault(const fs::path& root,const fs::path& relative,
                                             ConfigFixFault fault){
  return RestoreImpl(root,relative,ConfigFixTestHooks{{fault},{}});
}
FixResult testing::ApplyConfigFixWithHooks(const fs::path& root,const fs::path& relative,
                                           std::string_view text,const ConfigFixTestHooks& hooks){
  return ApplyImpl(root,relative,text,hooks);
}
FixResult testing::RestoreConfigFixWithHooks(const fs::path& root,const fs::path& relative,
                                             const ConfigFixTestHooks& hooks){
  return RestoreImpl(root,relative,hooks);
}
}
