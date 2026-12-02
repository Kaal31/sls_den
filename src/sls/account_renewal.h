#pragma once
// Account-only renewal state machine, with injectable clock, account refresh,
// and protected storage. The simulation uses synthetic callbacks. No network
// endpoints, content access or installation decisions belong in this class.
#include "sls/luatools_session_record.h"
#include <functional>
#include <limits>
namespace playden::sls {
enum class AccountRenewalStatus {
  NoSession, Fresh, UnknownExpiry, ReauthenticationRequired, Deferred,
  RefreshFailed, InvalidResponse, SaveFailed, Renewed
};
using AccountRenewalFetch=std::function<bool(const LuatoolsSession&,LuatoolsSession*)>;
using AccountRenewalSave=std::function<bool(const LuatoolsSessionRecord&)>;
class AccountRenewal {
public:
  AccountRenewal()=default;
  AccountRenewal(const AccountRenewal&)=delete;
  AccountRenewal& operator=(const AccountRenewal&)=delete;
  ~AccountRenewal(){Reset();}
  void Reset() {
    Wipe(current_);Wipe(pending_);
    next_attempt_.reset();last_tick_.reset();
  }
  void Load(LuatoolsSessionRecord record) {
    Reset();
    current_=std::move(record);
  }
  LuatoolsSessionTiming Timing(std::uint64_t now) const {
    if(!current_)return LuatoolsSessionTiming::Missing;
    return AssessLuatoolsSessionTiming(current_->session,current_->received_at,now);
  }
  bool HasPendingSave() const {return pending_.has_value();}
  AccountRenewalStatus Tick(std::uint64_t now,const AccountRenewalFetch& refresh,
                            const AccountRenewalSave& save) {
    // A rollback must not trigger another network attempt or extend a lifetime.
    if(last_tick_ && now<*last_tick_)return AccountRenewalStatus::Deferred;
    last_tick_=now;
    if(!current_)return AccountRenewalStatus::NoSession;
    if(next_attempt_ && now<*next_attempt_)return AccountRenewalStatus::Deferred;
    if(pending_)return Persist(now,save);
    switch(Timing(now)) {
      case LuatoolsSessionTiming::Missing:return AccountRenewalStatus::NoSession;
      case LuatoolsSessionTiming::Fresh:return AccountRenewalStatus::Fresh;
      case LuatoolsSessionTiming::UnknownExpiry:return AccountRenewalStatus::UnknownExpiry;
      case LuatoolsSessionTiming::InvalidClock:return AccountRenewalStatus::Deferred;
      default:break;
    }
    if(!ValidLuatoolsToken(current_->session.refresh_token))return AccountRenewalStatus::ReauthenticationRequired;
    if(!refresh)return AccountRenewalStatus::RefreshFailed;
    LuatoolsSession renewed;
    if(!refresh(current_->session,&renewed)){
      steam::ZeroizeSecret(renewed.access_token);steam::ZeroizeSecret(renewed.refresh_token);
      Backoff(now);return AccountRenewalStatus::RefreshFailed;
    }
    if(renewed.refresh_token.empty())renewed.refresh_token=current_->session.refresh_token;
    pending_=LuatoolsSessionRecord{std::move(renewed),now};
    std::string encoded;
    if(pending_->session.expires_in<=0 || !EncodeLuatoolsSessionRecord(*pending_,&encoded)){
      // A successful refresh may have rotated the old token. Do not retry it
      // automatically after an unusable response; require explicit re-login.
      Wipe(pending_);Wipe(current_);
      return AccountRenewalStatus::InvalidResponse;
    }
    steam::ZeroizeSecret(encoded);
    return Persist(now,save);
  }
private:
  static void Wipe(std::optional<LuatoolsSessionRecord>& record){
    if(record){steam::ZeroizeSecret(record->session.access_token);steam::ZeroizeSecret(record->session.refresh_token);}
    record.reset();
  }
  void Backoff(std::uint64_t now){
    next_attempt_=now>std::numeric_limits<std::uint64_t>::max()-60?
      std::numeric_limits<std::uint64_t>::max():now+60;
  }
  AccountRenewalStatus Persist(std::uint64_t now,const AccountRenewalSave& save){
    // Keep the rotated response staged if storage is temporarily unavailable.
    // Retry the write, not the refresh request, to avoid replaying old tokens.
    if(!save || !save(*pending_)){Backoff(now);return AccountRenewalStatus::SaveFailed;}
    Wipe(current_);
    current_=std::move(pending_);Wipe(pending_);
    next_attempt_.reset();
    return AccountRenewalStatus::Renewed;
  }
  std::optional<LuatoolsSessionRecord> current_,pending_;
  std::optional<std::uint64_t> next_attempt_,last_tick_;
};
}
