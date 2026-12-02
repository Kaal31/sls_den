#pragma once
// Account-only renewal state machine, with injectable clock, account refresh,
// and protected storage. The simulation uses synthetic callbacks. No network
// endpoints, content access or installation decisions belong in this class.
#include "sls/luatools_session_record.h"
#include "sls/account_http_status.h"
#include <functional>
#include <limits>
namespace playden::sls {
enum class AccountRenewalStatus {
  NoSession, Fresh, UnknownExpiry, ReauthenticationRequired, Deferred,
  RefreshFailed, InvalidResponse, SaveFailed, Renewed, RateLimited, Canceled
};
using AccountRenewalFetch=std::function<bool(const LuatoolsSession&,LuatoolsSession*)>;
using AccountRenewalDetailedFetch=std::function<AccountHttpStatus(const LuatoolsSession&,LuatoolsSession*)>;
using AccountRenewalSave=std::function<bool(const LuatoolsSessionRecord&)>;
class AccountRenewal {
public:
  AccountRenewal()=default;
  AccountRenewal(const AccountRenewal&)=delete;
  AccountRenewal& operator=(const AccountRenewal&)=delete;
  ~AccountRenewal(){Reset();}
  void Reset() {
    Wipe(current_);Wipe(pending_);
    next_attempt_.reset();last_tick_.reset();reauth_required_=false;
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
    AccountRenewalDetailedFetch detailed;
    if(refresh)detailed=[&](const LuatoolsSession& prior,LuatoolsSession* next){
      return refresh(prior,next)?AccountHttpStatus::Accepted:AccountHttpStatus::Unavailable;
    };
    return TickDetailed(now,detailed,save);
  }
  AccountRenewalStatus TickDetailed(std::uint64_t now,const AccountRenewalDetailedFetch& refresh,
                                    const AccountRenewalSave& save) {
    if(reauth_required_)return AccountRenewalStatus::ReauthenticationRequired;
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
    const auto outcome=refresh(current_->session,&renewed);
    if(outcome!=AccountHttpStatus::Accepted){
      steam::ZeroizeSecret(renewed.access_token);steam::ZeroizeSecret(renewed.refresh_token);
      switch(outcome){
        case AccountHttpStatus::Rejected:
          Wipe(current_);reauth_required_=true;
          return AccountRenewalStatus::ReauthenticationRequired;
        case AccountHttpStatus::InvalidResponse:
          // The server may have accepted and rotated a token before sending
          // an unusable response. Avoid an automatic replay.
          Wipe(current_);reauth_required_=true;
          return AccountRenewalStatus::InvalidResponse;
        case AccountHttpStatus::RateLimited:
          Backoff(now,300);return AccountRenewalStatus::RateLimited;
        case AccountHttpStatus::Canceled:
          // Cancellation does not establish rejection or a new valid session.
          Backoff(now);return AccountRenewalStatus::Canceled;
        default:
          Backoff(now);return AccountRenewalStatus::RefreshFailed;
      }
    }
    if(renewed.refresh_token.empty())renewed.refresh_token=current_->session.refresh_token;
    pending_=LuatoolsSessionRecord{std::move(renewed),now};
    std::string encoded;
    if(pending_->session.expires_in<=0 || !EncodeLuatoolsSessionRecord(*pending_,&encoded)){
      // A successful refresh may have rotated the old token. Do not retry it
      // automatically after an unusable response; require explicit re-login.
      Wipe(pending_);Wipe(current_);reauth_required_=true;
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
  void Backoff(std::uint64_t now,std::uint64_t seconds=60){
    next_attempt_=now>std::numeric_limits<std::uint64_t>::max()-seconds?
      std::numeric_limits<std::uint64_t>::max():now+seconds;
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
  bool reauth_required_=false;
};
}
