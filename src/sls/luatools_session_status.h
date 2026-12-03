#pragma once
// Local account status only. Neither token presence nor time-to-expiry verifies
// an account, its permissions, or content entitlement.
#include "sls/luatools_session_record.h"
namespace playden::sls {
enum class LocalSessionStatus {
  Unavailable, NoReadableSession, ManualCredential, UnknownExpiry,
  InvalidClock, StoredFresh, RenewalDue, Expired
};
inline LocalSessionStatus DescribeLocalSession(const LuatoolsSessionRecord& record,
                                               std::uint64_t now) {
  switch(AssessLuatoolsSessionTiming(record.session,record.received_at,now)) {
    case LuatoolsSessionTiming::Missing:return LocalSessionStatus::NoReadableSession;
    case LuatoolsSessionTiming::UnknownExpiry:return LocalSessionStatus::UnknownExpiry;
    case LuatoolsSessionTiming::InvalidClock:return LocalSessionStatus::InvalidClock;
    case LuatoolsSessionTiming::Fresh:return LocalSessionStatus::StoredFresh;
    case LuatoolsSessionTiming::RenewalDue:return LocalSessionStatus::RenewalDue;
    case LuatoolsSessionTiming::Expired:return LocalSessionStatus::Expired;
  }
  return LocalSessionStatus::Unavailable;
}
inline const char* LocalSessionStatusLabel(LocalSessionStatus status) {
  switch(status) {
    case LocalSessionStatus::Unavailable:return "Local session storage unavailable";
    case LocalSessionStatus::NoReadableSession:return "No readable saved session";
    case LocalSessionStatus::ManualCredential:return "Manual credential stored; not verified";
    case LocalSessionStatus::UnknownExpiry:return "Saved session; expiry unknown";
    case LocalSessionStatus::InvalidClock:return "Clock inconsistent; expiry unknown";
    case LocalSessionStatus::StoredFresh:return "Saved session; expiry not reached";
    case LocalSessionStatus::RenewalDue:return "Saved session; renewal due";
    case LocalSessionStatus::Expired:return "Saved session expired";
  }
  return "Local session storage unavailable";
}
} // namespace playden::sls
