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
#include <limits>
#include <map>
#include <optional>
#include <set>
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
  std::uint64_t max_age_seconds=7ull*24*60*60;
};
// Everything except kFresh asks the caller to refresh. Cached data stays usable meanwhile.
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
      if(MetadataNeedsRefresh(EvaluateFreshness(record,now,policy)))due.push_back(app);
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
  // Storage slot "added-games-v3.txt" is kept for every format revision >= 3 so existing
  // readers and fixtures find it; the header line ("SLS-ADDED-GAMES 3|4") is authoritative.
  // Revision 4 adds per-record refresh state. Writes go to a temp file first and the
  // previous file is only replaced once the new one is completely written.
  bool Save(const std::filesystem::path& root) const {
    if(root.empty())return false;
    std::error_code ec;
    std::filesystem::create_directories(root,ec);
    if(ec)return false;
    const auto target=root/"added-games-v3.txt";
    const auto temp=root/"added-games-v3.tmp";
    {
      std::ofstream out(temp,std::ios::binary|std::ios::trunc);
      if(!out)return false;
      out<<"SLS-ADDED-GAMES 4\n";
      for(const auto& [app,record]:entries_){
        out<<app<<' '<<std::quoted(record.title)<<' '
           <<std::quoted(record.source_id)<<' '
           <<record.metadata.depots.size()<<' '
           <<record.refresh.refreshed_at<<' '<<record.refresh.last_attempt_at<<' '
           <<record.refresh.consecutive_failures<<'\n';
        for(const auto& depot:record.metadata.depots)
          out<<depot.depot_id<<' '<<depot.manifest_gid<<' '
             <<(depot.enabled?1:0)<<' '<<depot.declared_manifest_bytes<<'\n';
      }
      out.flush();
      if(!out) {
        out.close();
        std::error_code ignored;
        std::filesystem::remove(temp,ignored);
        return false;
      }
    }
    std::filesystem::rename(temp,target,ec);
    if(!ec)return true;
    // Windows may refuse replacement. Preserve the original if publication fails.
    const auto backup=root/"added-games-v3.bak";
    std::error_code ignored;
    std::filesystem::remove(backup,ignored);
    ec.clear();
    if(std::filesystem::exists(target,ignored))std::filesystem::rename(target,backup,ec);
    if(!ec)std::filesystem::rename(temp,target,ec);
    if(ec && std::filesystem::exists(backup,ignored))
      std::filesystem::rename(backup,target,ignored);
    if(!ec)std::filesystem::remove(backup,ignored);
    else std::filesystem::remove(temp,ignored);
    return !ec;
  }
  // Load order: v3/v4 file, its backup (interrupted replace), v2 file, legacy catalog list.
  // A failed Load leaves the in-memory registry untouched.
  bool Load(const std::filesystem::path& root) {
    if(root.empty())return false;
    std::map<std::uint32_t,AddedGameRecord> parsed;
    std::ifstream in(root/"added-games-v3.txt",std::ios::binary);
    bool current=static_cast<bool>(in);
    if(!in) { in.close(); in.clear(); in.open(root/"added-games-v3.bak",std::ios::binary); current=static_cast<bool>(in); }
    if(!in) { in.close(); in.clear(); in.open(root/"added-games-v2.txt",std::ios::binary); }
    if(!in) {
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
      return true;
    }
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
    entries_=std::move(parsed);
    return true;
  }
private:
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
};
} // namespace playden::sls
