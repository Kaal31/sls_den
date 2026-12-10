#pragma once
// Playden-native registry for public Steam catalog registrations.
// No record in this registry is evidence of Steam ownership, an install, or a license.
#include "sls/manifest_metadata.h"
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <istream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace playden::sls {
// Refresh bookkeeping for the cached catalogue metadata of one registration.
// Times are caller-supplied Unix seconds (UTC); the registry never reads a clock.
// Zero means "unknown": legacy (pre-version-4) records and metadata applied through
// the timestamp-less ApplyDiscovery overload carry no refresh time.
struct MetadataRefreshState {
  std::uint64_t refreshed_at=0;          // last successful refresh
  std::uint64_t last_attempt_at=0;       // last refresh attempt, successful or not
  std::uint32_t consecutive_failures=0;  // failed attempts since the last success (saturating)
};
struct AddedGameRecord {
  std::uint32_t app_id=0;
  std::string title;
  std::string source_id;
  ManifestMetadata metadata;
  MetadataRefreshState refresh;
};
enum class MetadataFreshness {
  kNeverRefreshed, // no refresh time on record (legacy entry or untimed discovery)
  kFresh,          // refreshed no more than max_age_seconds ago
  kStale,          // refreshed more than max_age_seconds ago
  kClockRollback   // refresh time lies in the future of `now`; age cannot be trusted
};
struct FreshnessPolicy {
  // Initial global default (seven days). Injectable so a later, evidence-based
  // per-source override is possible without changing the registry.
  std::uint64_t max_age_seconds=7ull*24*60*60;
  // While the clock is classified kClockRollback, do not re-request a refresh more often
  // than this after the last attempt (see RefreshDue).
  std::uint64_t rollback_retry_seconds=60*60;
  // After consecutive failed attempts on stale or never-refreshed data, wait
  // min(failure_retry_base_seconds << (failures-1), failure_retry_max_seconds) after the
  // last attempt before requesting again.
  std::uint64_t failure_retry_base_seconds=15*60;
  std::uint64_t failure_retry_max_seconds=24ull*60*60;
};
// Everything except kFresh is not known-fresh. Cached data stays usable meanwhile.
// Schedulers should use RefreshDue()/AppsNeedingRefresh(), which also throttle the
// kClockRollback case; this predicate is only the plain classification.
inline bool MetadataNeedsRefresh(MetadataFreshness freshness){
  return freshness!=MetadataFreshness::kFresh;
}
inline MetadataFreshness EvaluateFreshness(const AddedGameRecord& record,std::uint64_t now,
                                           const FreshnessPolicy& policy={}) {
  const auto refreshed=record.refresh.refreshed_at;
  if(refreshed==0)return MetadataFreshness::kNeverRefreshed;
  if(now<refreshed)return MetadataFreshness::kClockRollback;
  return now-refreshed<=policy.max_age_seconds?MetadataFreshness::kFresh
                                               :MetadataFreshness::kStale;
}
// Whether a refresh request should be scheduled now. Clock rollback stays classified as
// untrusted freshness and cached metadata is retained, but it must not turn into a refresh
// request on every poll while the clock is unstable: at most one attempt per
// policy.rollback_retry_seconds, and none while the last attempt itself lies in the future
// of `now`. No grace period is applied to the classification itself.
inline std::uint64_t FailureBackoffSeconds(std::uint32_t failures,const FreshnessPolicy& policy) {
  if(failures==0)return 0;
  std::uint64_t wait=policy.failure_retry_base_seconds;
  for(std::uint32_t n=1;n<failures && wait<policy.failure_retry_max_seconds;++n)
    wait=wait>UINT64_MAX/2?UINT64_MAX:wait*2;
  return wait<policy.failure_retry_max_seconds?wait:policy.failure_retry_max_seconds;
}
// Failed attempts on stale or never-refreshed data back off exponentially (bounded by
// policy.failure_retry_max_seconds); an attempt that lies in the future of `now` is waited out
// only while the skew is plausible (no more than the longest wait), so a bogus timestamp can
// never block refresh forever. Only caller-supplied time is used.
inline bool RefreshDue(const AddedGameRecord& record,std::uint64_t now,
                       const FreshnessPolicy& policy={}) {
  const auto freshness=EvaluateFreshness(record,now,policy);
  if(freshness==MetadataFreshness::kFresh)return false;
  const auto attempt=record.refresh.last_attempt_at;
  const auto failures=record.refresh.consecutive_failures;
  const bool rollback=freshness==MetadataFreshness::kClockRollback;
  if(!rollback && (failures==0 || attempt==0))return true;
  if(rollback && attempt==0)return true;
  auto wait=FailureBackoffSeconds(failures,policy);
  if(rollback && wait<policy.rollback_retry_seconds)wait=policy.rollback_retry_seconds;
  if(attempt>now) {
    const auto longest=policy.failure_retry_max_seconds>policy.rollback_retry_seconds
                           ?policy.failure_retry_max_seconds:policy.rollback_retry_seconds;
    return attempt-now>longest;
  }
  return now-attempt>=wait;
}
// Where Load() found the registry, and what became of the separately stored refresh state.
enum class RegistrySource { kNone, kCurrent, kBackup, kRevision2, kLegacyCatalog };
enum class RefreshStateRestore {
  kNotApplicable,    // source carries no refresh state (v2, legacy catalog)
  kNoSidecar,        // rev-3 file without a refresh sidecar: every record never-refreshed
  kRestored,         // sidecar matched the registry file and was applied
  kIgnoredStale,     // sidecar belongs to a different registry file (e.g. edited by an older build)
  kIgnoredCorrupt,   // sidecar unreadable; registrations unaffected
  kInlineRevision4   // read from an in-place revision-4 registry file (earlier layout)
};
struct LoadReport {
  RegistrySource source=RegistrySource::kNone;
  RefreshStateRestore refresh=RefreshStateRestore::kNotApplicable;
};
enum class RefreshResult {
  kRefreshed,      // new metadata applied and persisted
  kNotRegistered,  // no such registration; nothing changed
  kRejected,       // provider data failed validation; prior snapshot retained, failure recorded
  kSaveFailed      // persistence failed; in-memory registry and stored file unchanged
};
class AddedGameRegistry {
public:
  const std::map<std::uint32_t,AddedGameRecord>& entries() const {return entries_;}
  const AddedGameRecord* Find(std::uint32_t app) const {
    auto found=entries_.find(app);
    return found==entries_.end()?nullptr:&found->second;
  }
  bool Upsert(std::uint32_t app,std::string title) {
    if(!app || title.empty() || title.size()>256 || (entries_.size()>=10000 && !entries_.count(app)))
      return false;
    auto& record=entries_[app];
    record.app_id=app;
    record.title=std::move(title);
    record.metadata.app_id=app;
    return true;
  }
  // Applies provider metadata without a refresh time. The record becomes kNeverRefreshed.
  // Kept for callers that predate freshness tracking.
  bool ApplyDiscovery(std::uint32_t app,std::string source,const ManifestMetadata& metadata) {
    if(!ValidDiscovery(app,source,metadata))return false;
    auto& writable=entries_.at(app);
    writable.source_id=std::move(source);
    writable.metadata=metadata;
    writable.refresh=MetadataRefreshState{};
    return true;
  }
  // Successful refresh at `now` (Unix seconds, must be non-zero). All-or-nothing: on any
  // validation failure the prior snapshot and its timestamps are untouched.
  bool ApplyRefresh(std::uint32_t app,std::string source,const ManifestMetadata& metadata,
                    std::uint64_t now) {
    if(!now || !ValidDiscovery(app,source,metadata))return false;
    auto& writable=entries_.at(app);
    writable.source_id=std::move(source);
    writable.metadata=metadata;
    writable.refresh={now,now,0};
    return true;
  }
  // Records a failed refresh attempt. Cached metadata, source and refreshed_at are retained,
  // so a later freshness evaluation still reports the age of the data actually held.
  bool RecordRefreshFailure(std::uint32_t app,std::uint64_t now) {
    auto found=entries_.find(app);
    if(found==entries_.end())return false;
    auto& state=found->second.refresh;
    state.last_attempt_at=now;
    if(state.consecutive_failures<UINT32_MAX)++state.consecutive_failures;
    return true;
  }
  std::optional<MetadataFreshness> Freshness(std::uint32_t app,std::uint64_t now,
                                             const FreshnessPolicy& policy={}) const {
    const auto* record=Find(app);
    if(!record)return std::nullopt;
    return EvaluateFreshness(*record,now,policy);
  }
  // Registered apps whose cached metadata should be refreshed, in app-id order.
  std::vector<std::uint32_t> AppsNeedingRefresh(std::uint64_t now,
                                                const FreshnessPolicy& policy={}) const {
    std::vector<std::uint32_t> due;
    for(const auto& [app,record]:entries_)
      if(RefreshDue(record,now,policy))due.push_back(app);
    return due;
  }
  // Applies a refresh result to a copy and publishes it through Commit(). A rejected
  // refresh records the failed attempt (persisted best-effort); in every non-kRefreshed
  // outcome the previously stored metadata is intact.
  RefreshResult RefreshAndCommit(std::uint32_t app,std::string source,
                                 const ManifestMetadata& metadata,std::uint64_t now,
                                 const std::filesystem::path& root) {
    if(!Find(app))return RefreshResult::kNotRegistered;
    auto next=*this;
    if(!next.ApplyRefresh(app,std::move(source),metadata,now)) {
      auto failed=*this;
      failed.RecordRefreshFailure(app,now);
      Commit(std::move(failed),root);
      return RefreshResult::kRejected;
    }
    return Commit(std::move(next),root)?RefreshResult::kRefreshed:RefreshResult::kSaveFailed;
  }
  bool Erase(std::uint32_t app){return entries_.erase(app)>0;}
  // Publish a proposed snapshot before replacing the active in-memory registry.
  // Empty storage path is reserved for ephemeral fixture use.
  bool Commit(AddedGameRegistry next,const std::filesystem::path& root) {
    if(!root.empty() && !next.Save(root))return false;
    entries_=std::move(next.entries_);
    return true;
  }
  const LoadReport& last_load_report() const {return load_report_;}
  // Storage layout and downgrade/rollback strategy
  // ----------------------------------------------
  //  added-games-v3.txt       Registrations and metadata in the revision-3 format, exactly
  //                           what the previous build wrote and reads. This file is the
  //                           source of truth for WHICH games are registered, so an older
  //                           build that only understands revision 3 keeps seeing every
  //                           registration after a downgrade (it just does not see refresh
  //                           times).
  //  added-games-refresh-v4.txt  Refresh bookkeeping only, tagged with a fingerprint of the
  //                           exact bytes of added-games-v3.txt it describes. If an older
  //                           build rewrites the registry file, or a write is interrupted
  //                           between the two files, the fingerprint no longer matches and
  //                           the sidecar is ignored: every record becomes never-refreshed
  //                           and is refreshed again. Refresh state is therefore advisory
  //                           and can never hide, drop or resurrect a registration.
  //  added-games-v3.bak       Previous registry file while a replace is in flight (only the
  //                           Windows fallback path); Load() recovers from it.
  //  added-games-v3.rev4.bak  One-time copy of an in-place revision-4 registry file written
  //                           by the first revision-4 layout, kept before it is migrated.
  //  added-games-v3.unreadable-N  Copy of an existing registry file that this build cannot
  //                           parse (corrupt or a newer revision), made before Save()
  //                           replaces it. If the copy cannot be made, Save() fails.
  // Writes go to temp files first; nothing is published unless both temp files are complete.
  // Registration publication is a single rename (the commit point); the sidecar is
  // published after it. There is no fsync: like before, power loss may lose the latest
  // commit, but not corrupt a previously published file.
  bool Save(const std::filesystem::path& root) const {
    if(root.empty())return false;
    std::error_code ec;
    std::filesystem::create_directories(root,ec);
    if(ec)return false;
    const auto target=root/"added-games-v3.txt";
    const auto temp=root/"added-games-v3.tmp";
    const auto sidecar=root/"added-games-refresh-v4.txt";
    const auto sidecar_temp=root/"added-games-refresh-v4.tmp";
    const auto mirror=SerializeRevision3();
    // Never write what Load() would refuse to read back (ReadWhole's cap). Nothing on disk
    // has been touched yet at this point.
    if(mirror.size()>kMaxFileBytes)return false;
    if(!PreserveExisting(root,target))return false;
    if(!WriteTemp(temp,mirror))return false;
    if(!WriteTemp(sidecar_temp,SerializeRefreshSidecar(Fingerprint(mirror)))) {
      std::filesystem::remove(temp,ec);
      return false;
    }
    if(!PublishRegistry(temp,target,root/"added-games-v3.bak")) {
      std::filesystem::remove(temp,ec);
      std::filesystem::remove(sidecar_temp,ec);
      return false;
    }
    // Registrations are committed. A failure below only costs refresh bookkeeping.
    std::filesystem::rename(sidecar_temp,sidecar,ec);
    if(ec) {
      std::error_code ignored;
      std::filesystem::remove(sidecar,ignored);
      ec.clear();
      std::filesystem::rename(sidecar_temp,sidecar,ec);
      if(ec)std::filesystem::remove(sidecar_temp,ignored);
    }
    return true;
  }
  // Load order: registry file, its backup (interrupted replace), v2 file, legacy catalog
  // list. A file that exists but cannot be parsed fails the load (no silent fallback to
  // older data). A failed Load leaves the in-memory registry untouched.
  bool Load(const std::filesystem::path& root) {
    if(root.empty())return false;
    LoadReport report;
    std::map<std::uint32_t,AddedGameRecord> parsed;
    std::string bytes;
    bool current=true;
    // A file that exists but cannot be read (permissions, over the size cap, not a regular
    // file) fails the load instead of silently falling back to older data.
    int found=0;
    const struct {const char* name;RegistrySource source;bool current;} candidates[]={
      {"added-games-v3.txt",RegistrySource::kCurrent,true},
      {"added-games-v3.bak",RegistrySource::kBackup,true},
      {"added-games-v2.txt",RegistrySource::kRevision2,false}};
    for(const auto& candidate:candidates) {
      bool present=false;
      if(!Probe(root/candidate.name,&present))return false;   // cannot tell: never fall back
      if(!present)continue;
      if(!ReadWhole(root/candidate.name,&bytes))return false;
      report.source=candidate.source;
      current=candidate.current;
      found=1;
      break;
    }
    if(!found) {
      // One-time migration of the old catalog-only registration format.
      std::ifstream legacy(root/"added-games.txt",std::ios::binary);
      if(!legacy)return false;
      std::uint64_t app=0;
      std::string title;
      while(legacy>>app>>std::quoted(title)) {
        if(app==0 || app>UINT32_MAX || title.empty() || title.size()>256 ||
           parsed.size()>=10000 || parsed.count(static_cast<std::uint32_t>(app)))
          return false;
        AddedGameRecord entry;
        entry.app_id=static_cast<std::uint32_t>(app);
        entry.title=std::move(title);
        entry.metadata.app_id=entry.app_id;
        parsed.emplace(entry.app_id,std::move(entry));
      }
      if(!legacy.eof())return false;
      entries_=std::move(parsed);
      report.source=RegistrySource::kLegacyCatalog;
      load_report_=report;
      return true;
    }
    int version=0;
    if(!Parse(bytes,current,&parsed,&version))return false;
    if(!current)report.refresh=RefreshStateRestore::kNotApplicable;
    else if(version>=4)report.refresh=RefreshStateRestore::kInlineRevision4;
    else report.refresh=ApplyRefreshSidecar(root/"added-games-refresh-v4.txt",Fingerprint(bytes),&parsed);
    entries_=std::move(parsed);
    load_report_=report;
    return true;
  }
private:
  static constexpr std::uintmax_t kMaxFileBytes=16u*1024*1024;
  static bool ReadWhole(const std::filesystem::path& file,std::string* out) {
    std::error_code ec;
    if(!std::filesystem::is_regular_file(file,ec) || ec)return false;
    const auto size=std::filesystem::file_size(file,ec);
    if(ec || size>kMaxFileBytes)return false;
    std::ifstream in(file,std::ios::binary);
    if(!in)return false;
    std::string data((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    if(in.bad())return false;
    *out=std::move(data);
    return true;
  }
public:
  // exists() that distinguishes "absent" from "cannot tell" (permissions, I/O error).
  static bool Probe(const std::filesystem::path& file,bool* exists) {
    std::error_code ec;
    const auto status=std::filesystem::symlink_status(file,ec);
    if(status.type()==std::filesystem::file_type::not_found){*exists=false;return true;}
    if(ec || status.type()==std::filesystem::file_type::none)return false;
    *exists=true;
    return true;
  }
  static bool WriteTemp(const std::filesystem::path& temp,const std::string& body) {
    {
      std::ofstream out(temp,std::ios::binary|std::ios::trunc);
      if(!out)return false;
      out.write(body.data(),static_cast<std::streamsize>(body.size()));
      out.flush();
      out.close();   // a failed close is a failed write
      if(out && !out.fail())return true;
    }
    std::error_code ignored;
    std::filesystem::remove(temp,ignored);
    return false;
  }
private:
  // FNV-1a 64: detects "different file", not tampering.
  static std::uint64_t Fingerprint(const std::string& bytes) {
    std::uint64_t hash=1469598103934665603ull;
    for(const unsigned char c:bytes){hash^=c;hash*=1099511628211ull;}
    return hash;
  }
  std::string SerializeRevision3() const {
    std::ostringstream out;
    out<<"SLS-ADDED-GAMES 3\n";
    for(const auto& [app,record]:entries_){
      out<<app<<' '<<std::quoted(record.title)<<' '
         <<std::quoted(record.source_id)<<' '
         <<record.metadata.depots.size()<<'\n';
      for(const auto& depot:record.metadata.depots)
        out<<depot.depot_id<<' '<<depot.manifest_gid<<' '
           <<(depot.enabled?1:0)<<' '<<depot.declared_manifest_bytes<<'\n';
    }
    return out.str();
  }
  std::string SerializeRefreshSidecar(std::uint64_t fingerprint) const {
    std::ostringstream out;
    out<<"SLS-ADDED-GAMES-REFRESH 1 "<<std::hex<<std::setfill('0')<<std::setw(16)<<fingerprint
       <<std::dec<<'\n';
    for(const auto& [app,record]:entries_) {
      const auto& state=record.refresh;
      if(!state.refreshed_at && !state.last_attempt_at && !state.consecutive_failures)continue;
      out<<app<<' '<<state.refreshed_at<<' '<<state.last_attempt_at<<' '
         <<state.consecutive_failures<<'\n';
    }
    return out.str();
  }
  // Applies the sidecar to `entries` only when it describes exactly these registry bytes.
  // Any problem leaves the records never-refreshed; registrations are never touched.
  static RefreshStateRestore ApplyRefreshSidecar(const std::filesystem::path& file,
                                                 std::uint64_t fingerprint,
                                                 std::map<std::uint32_t,AddedGameRecord>* entries) {
    std::string bytes;
    std::error_code ec;
    if(!std::filesystem::exists(file,ec))return RefreshStateRestore::kNoSidecar;
    if(!ReadWhole(file,&bytes))return RefreshStateRestore::kIgnoredCorrupt;
    std::istringstream in(bytes);
    std::string header;
    if(!std::getline(in,header))return RefreshStateRestore::kIgnoredCorrupt;
    if(!header.empty() && header.back()=='\r')header.pop_back();
    const std::string prefix="SLS-ADDED-GAMES-REFRESH 1 ";
    if(header.size()!=prefix.size()+16 || header.compare(0,prefix.size(),prefix)!=0)
      return RefreshStateRestore::kIgnoredCorrupt;
    std::uint64_t stored=0;
    for(std::size_t i=prefix.size();i<header.size();++i) {
      const char c=header[i];
      int digit=-1;
      if(c>='0'&&c<='9')digit=c-'0';
      else if(c>='a'&&c<='f')digit=10+c-'a';
      if(digit<0)return RefreshStateRestore::kIgnoredCorrupt;
      stored=(stored<<4)|static_cast<std::uint64_t>(digit);
    }
    std::map<std::uint32_t,MetadataRefreshState> states;
    while(true) {
      in>>std::ws;
      if(in.eof())break;
      std::uint64_t app=0,refreshed=0,attempt=0,failures=0;
      if(!ReadUnsigned(in,UINT32_MAX,&app) || !app || !ReadUnsigned(in,UINT64_MAX,&refreshed) ||
         !ReadUnsigned(in,UINT64_MAX,&attempt) || !ReadUnsigned(in,UINT32_MAX,&failures) ||
         !entries->count(static_cast<std::uint32_t>(app)) ||
         !states.emplace(static_cast<std::uint32_t>(app),
                         MetadataRefreshState{refreshed,attempt,static_cast<std::uint32_t>(failures)}).second)
        return RefreshStateRestore::kIgnoredCorrupt;
    }
    if(stored!=fingerprint)return RefreshStateRestore::kIgnoredStale;
    for(const auto& [app,state]:states)entries->at(app).refresh=state;
    return RefreshStateRestore::kRestored;
  }
public:
  // Before the registry file is replaced, keep a copy of anything this build would otherwise
  // destroy: an unparseable or newer-revision file (quarantined, together with a recovery
  // backup it would otherwise make obsolete), or an in-place revision-4 file from the earlier
  // layout (one-time copy). Returns false if the registry cannot be probed or a needed copy
  // cannot be made; the caller must then not replace the file.
  static bool PreserveExisting(const std::filesystem::path& root,const std::filesystem::path& target) {
    namespace fs=std::filesystem;
    bool present=false;
    if(!Probe(target,&present))return false;
    if(!present)return PreserveUnreadableBackup(root);   // sole recovery copy may be unknown
    std::string bytes;
    if(!ReadWhole(target,&bytes))return false;   // exists but cannot be read: do not replace
    std::map<std::uint32_t,AddedGameRecord> scratch;
    int version=0;
    if(Parse(bytes,true,&scratch,&version)) {
      if(version>=4)return CopyOnce(target,root/"added-games-v3.rev4.bak");
      return true;
    }
    if(!QuarantineCopy(root,target))return false;
    // The registry file is unusable, so a coexisting backup is the best remaining copy
    // whatever its state: keep it even if it parses.
    return PreserveUnreadableBackup(root,true);
  }
  // Replaces `target` with `temp`. `backup` holds the previous file only while a replace is in
  // flight on platforms that refuse to rename over an existing file. A backup is never removed
  // until a published target exists, so a sole recovery copy always survives a failure.
  static bool PublishRegistry(const std::filesystem::path& temp,const std::filesystem::path& target,
                              const std::filesystem::path& backup) {
    namespace fs=std::filesystem;
    std::error_code ec,ignored;
    bool target_present=false;
    if(!Probe(target,&target_present))return false;   // cannot tell: change nothing
    fs::rename(temp,target,ec);
    if(!ec) {
      fs::remove(backup,ignored);   // target now exists; the backup is obsolete
      return true;
    }
    if(!target_present)return false;   // any backup may be the only copy: leave it alone
    // Windows may refuse replacement. The target exists, so an older backup is obsolete.
    ec.clear();
    fs::remove(backup,ignored);
    fs::rename(target,backup,ec);
    if(!ec)fs::rename(temp,target,ec);
    if(ec) {
      bool restored_needed=false;
      if(Probe(target,&restored_needed) && !restored_needed)
        fs::rename(backup,target,ignored);
      return false;
    }
    fs::remove(backup,ignored);
    return true;
  }
private:
  // A recovery backup this build cannot parse (corrupt or newer revision) is quarantined
  // before a publish could retire it. A parseable backup stays retirable.
  static bool PreserveUnreadableBackup(const std::filesystem::path& root,bool always=false) {
    const auto backup=root/"added-games-v3.bak";
    bool present=false;
    if(!Probe(backup,&present))return false;
    if(!present)return true;
    std::string bytes;
    if(!ReadWhole(backup,&bytes))return false;
    std::map<std::uint32_t,AddedGameRecord> scratch;
    int version=0;
    if(!always && Parse(bytes,true,&scratch,&version))return true;
    return QuarantineCopy(root,backup);
  }
  static bool CopyOnce(const std::filesystem::path& from,const std::filesystem::path& copy) {
    namespace fs=std::filesystem;
    bool present=false;
    if(!Probe(copy,&present))return false;
    if(present) {
      std::error_code ec;
      return fs::is_regular_file(copy,ec) && !ec;   // an earlier copy is kept as is
    }
    std::string bytes;
    if(!ReadWhole(from,&bytes))return false;
    const auto partial=copy.string()+".part";
    if(!WriteTemp(partial,bytes))return false;
    std::error_code ec;
    fs::rename(partial,copy,ec);
    if(ec){fs::remove(partial,ec);return false;}
    return true;
  }
  static bool QuarantineCopy(const std::filesystem::path& root,const std::filesystem::path& from) {
    std::string bytes;
    if(!ReadWhole(from,&bytes))return false;
    for(int n=1;n<=99;++n) {
      const auto copy=root/("added-games-v3.unreadable-"+std::to_string(n));
      bool present=false;
      if(!Probe(copy,&present))return false;
      if(present)continue;
      return WriteTemp(copy,bytes);
    }
    return false;
  }
  // Parses a registry file. `current` selects revisions 3/4 (registry file or its backup)
  // versus revision 2. Never mutates anything but *out, and only on success.
  static bool Parse(const std::string& bytes,bool current,
                    std::map<std::uint32_t,AddedGameRecord>* out,int* version_out) {
    std::map<std::uint32_t,AddedGameRecord> parsed;
    std::istringstream in(bytes);
    std::string header;
    if(!std::getline(in,header))return false;
    // Binary input preserves the CR in Windows CRLF line endings.
    if(!header.empty() && header.back()=='\r')header.pop_back();
    int version=0;
    if(current) {
      if(header=="SLS-ADDED-GAMES 3")version=3;
      else if(header=="SLS-ADDED-GAMES 4")version=4;
    } else if(header=="SLS-ADDED-GAMES 2")version=2;
    if(!version)return false;
    while(true) {
      in>>std::ws;
      if(in.eof())break;
      std::uint64_t app=0;
      AddedGameRecord entry;
      std::size_t count=0;
      if(!(in>>app>>std::quoted(entry.title)>>std::quoted(entry.source_id)>>count) ||
         !app || app>UINT32_MAX || entry.title.empty() ||
         entry.title.size()>256 || entry.source_id.size()>128 ||
         count>4096 || parsed.size()>=10000 ||
         parsed.count(static_cast<std::uint32_t>(app)))return false;
      entry.app_id=static_cast<std::uint32_t>(app);
      entry.metadata.app_id=entry.app_id;
      if(version>=4) {
        std::uint64_t refreshed=0,attempt=0,failures=0;
        if(!ReadUnsigned(in,UINT64_MAX,&refreshed) || !ReadUnsigned(in,UINT64_MAX,&attempt) ||
           !ReadUnsigned(in,UINT32_MAX,&failures))return false;
        entry.refresh={refreshed,attempt,static_cast<std::uint32_t>(failures)};
      }
      for(std::size_t i=0;i<count;++i){
        std::uint64_t depot_id=0,gid=0;
        int enabled=0;
        std::uint64_t declared_bytes=0;
        if(!(in>>depot_id>>gid>>enabled) || !depot_id || depot_id>UINT32_MAX ||
           (enabled!=0 && enabled!=1) ||
           (version>=3 && (!(in>>declared_bytes) || declared_bytes>1024*1024)))return false;
        for(const auto& prior:entry.metadata.depots)
          if(prior.depot_id==depot_id)return false;
        entry.metadata.depots.push_back({static_cast<std::uint32_t>(depot_id),gid,
                                         enabled!=0,declared_bytes});
      }
      parsed.emplace(entry.app_id,std::move(entry));
    }
    *out=std::move(parsed);
    if(version_out)*version_out=version;
    return true;
  }
  // Strict decimal token: rejects signs, whitespace-embedded values and overflow
  // (operator>> would silently wrap "-1" to UINT64_MAX).
  static bool ReadUnsigned(std::istream& in,std::uint64_t max,std::uint64_t* value) {
    std::string token;
    if(!(in>>token) || token.empty() || token.size()>20)return false;
    for(const char c:token)if(!std::isdigit(static_cast<unsigned char>(c)))return false;
    errno=0;
    char* end=nullptr;
    const auto parsed=std::strtoull(token.c_str(),&end,10);
    if(errno!=0 || *end!='\0' || parsed>max)return false;
    *value=parsed;
    return true;
  }
  bool ValidDiscovery(std::uint32_t app,const std::string& source,
                      const ManifestMetadata& metadata) const {
    if(!Find(app) || source.empty() || source.size()>128 || metadata.app_id!=app ||
       metadata.depots.size()>4096)return false;
    bool has_manifest=false;
    std::set<std::uint32_t> seen;
    for(const auto& depot:metadata.depots) {
      if(!depot.depot_id || !seen.insert(depot.depot_id).second ||
         depot.declared_manifest_bytes>1024*1024)return false;
      has_manifest |= depot.manifest_gid!=0;
    }
    return has_manifest;
  }
  std::map<std::uint32_t,AddedGameRecord> entries_;
  LoadReport load_report_;
};
} // namespace playden::sls
