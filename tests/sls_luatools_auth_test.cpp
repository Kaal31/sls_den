#include "sls/luatools_auth.h"
#include "sls/luatools_session_record.h"
#include "sls/luatools_session_status.h"
#include "sls/account_renewal.h"
#include "sls/hubcap_account_status.h"
#include <cassert>
#include <string>
int main() {
  using namespace playden::sls;
  assert(ValidBotCode("abc-123"));
  assert(!ValidBotCode(""));
  assert(!ValidBotCode("abc\nsecret"));
  assert(!ValidBotCode(std::string(129,'X')));
  LuatoolsSession session;
  int called=0;
  const bool accepted=RedeemLuatoolsCode("ABCD-1234",
    [&](std::string_view url,std::string_view body,std::string* result) {
      ++called;
      assert(url==kLuatoolsRedeemUrl);
      assert(body.find("ABCD-1234")!=std::string_view::npos);
      *result=R"({"session":{"access_token":"test-access","refresh_token":"test-refresh","expires_in":3600}})";
      return true;
    },&session);
  assert(accepted && called==1);
  assert(session.access_token=="test-access" && session.refresh_token=="test-refresh");
  assert(session.expires_in==3600);
  assert(!RedeemLuatoolsCode("x\"y",
    [&](std::string_view,std::string_view,std::string*){++called;return true;},&session));
  assert(called==1);
  assert(!ParseLuatoolsSession(R"({"session":{"access_token":""}})",&session));
  assert(!ParseLuatoolsSession(R"({"error":"invalid"})",&session));
  assert(!ParseLuatoolsSession(R"({"session":{"access_token":"a","refresh_token":42}})",&session));
  assert(ParseLuatoolsSession(R"({"access_token":"a"})",&session));
  LuatoolsSession prior{"previous-access","previous-refresh",100};
  int refresh_calls=0;
  LuatoolsSession renewed;
  assert(RefreshLuatoolsSession(prior,
    [&](std::string_view url,std::string_view body,std::string* response) {
      ++refresh_calls;
      assert(url==kLuatoolsRefreshUrl);
      assert(body==R"({"refresh_token":"previous-refresh"})");
      *response=R"({"access_token":"next-access","refresh_token":"rotated-refresh","expires_in":3600})";
      return true;
    },&renewed));
  assert(refresh_calls==1 && renewed.access_token=="next-access");
  assert(renewed.refresh_token=="rotated-refresh" && renewed.expires_in==3600);
  assert(RefreshLuatoolsSession(prior,
    [&](std::string_view,std::string_view,std::string* response) {
      *response=R"({"access_token":"new-access"})";
      return true;
    },&renewed));
  assert(renewed.refresh_token=="previous-refresh");
  assert(!RefreshLuatoolsSession(LuatoolsSession{"access","",100},
    [&](std::string_view,std::string_view,std::string*){++refresh_calls;return true;},&renewed));
  assert(refresh_calls==1);
  assert(!RefreshLuatoolsSession(prior,
    [&](std::string_view,std::string_view,std::string* response) {
      *response=R"({"error":"expired refresh token"})";
      return true;
    },&renewed));
  assert(renewed.access_token=="new-access");
  // Deterministic account timing: unknown expiry is never treated as fresh.
  using Timing=LuatoolsSessionTiming;
  const LuatoolsSession timed{"synthetic-access","synthetic-refresh",100};
  assert(AssessLuatoolsSessionTiming({},1000,1000)==Timing::Missing);
  assert(AssessLuatoolsSessionTiming(timed,std::nullopt,1000)==Timing::UnknownExpiry);
  assert(AssessLuatoolsSessionTiming({"synthetic","",0},1000,1000)==Timing::UnknownExpiry);
  assert(AssessLuatoolsSessionTiming({"synthetic","",86401},1000,1000)==Timing::UnknownExpiry);
  assert(AssessLuatoolsSessionTiming(timed,1000,999)==Timing::InvalidClock);
  assert(AssessLuatoolsSessionTiming(timed,1000,1039)==Timing::Fresh);
  assert(AssessLuatoolsSessionTiming(timed,1000,1040)==Timing::RenewalDue);
  assert(AssessLuatoolsSessionTiming(timed,1000,1099)==Timing::RenewalDue);
  assert(AssessLuatoolsSessionTiming(timed,1000,1100)==Timing::Expired);
  assert(AssessLuatoolsSessionTiming(timed,1000,1101)==Timing::Expired);
  assert(AssessLuatoolsSessionTiming(timed,1000,1099,0)==Timing::Fresh);
  assert(!ParseLuatoolsSession(R"({"access_token":"abc\r\ndef"})",&renewed));
  assert(!ParseLuatoolsSession(R"({"access_token":"valid","refresh_token":"bad token"})",&renewed));
  assert(renewed.access_token=="new-access");
  int invalid_refresh_calls=0;
  assert(!RefreshLuatoolsSession({"access","bad\nrefresh",100},
    [&](std::string_view,std::string_view,std::string*) {
      ++invalid_refresh_calls;return true;
    },&renewed));
  assert(invalid_refresh_calls==0);
  assert(!RefreshLuatoolsSession(prior,
    [](std::string_view,std::string_view,std::string* response) {
      *response=R"({"access_token":"discarded"})";return false;
    },&renewed));
  assert(renewed.access_token=="new-access" && renewed.refresh_token=="previous-refresh");
  auto in_place=timed;
  assert(RefreshLuatoolsSession(in_place,
    [](std::string_view,std::string_view,std::string* response) {
      *response=R"({"access_token":"rotated-access","expires_in":300})";return true;
    },&in_place));
  assert(in_place.access_token=="rotated-access" && in_place.refresh_token=="synthetic-refresh");
  assert(AssessLuatoolsSessionTiming(in_place,2000,2000)==Timing::Fresh);
  // Protected record codec: no real credential storage or network is used.
  LuatoolsSessionRecord original{{"fixture-access","fixture-refresh",100},1000};
  std::string encoded;
  assert(EncodeLuatoolsSessionRecord(original,&encoded));
  LuatoolsSessionRecord restored;
  assert(DecodeLuatoolsSessionRecord(encoded,&restored));
  assert(restored.session.access_token=="fixture-access" && restored.session.refresh_token=="fixture-refresh");
  assert(restored.received_at==1000 && restored.session.expires_in==100);
  assert(AssessLuatoolsSessionTiming(restored.session,restored.received_at,1100)==Timing::Expired);
  for(auto bad:{"LDS2\n1000\n100\na\nb","LDS1\n-\n-1\na\nb","LDS1\n1\n86401\na\nb",
                "LDS1\n18446744073709551616\n100\na\nb","LDS1\n1\n10\na\nb\nc",
                "LDS1\n1\n10\n\nb","LDS1\n1\n10\na"}){
    assert(!DecodeLuatoolsSessionRecord(bad,&restored));
    assert(restored.session.access_token=="fixture-access");
  }
  auto previous=encoded;
  assert(!EncodeLuatoolsSessionRecord({{std::string(2560,'a'),"",1},1},&encoded));
  assert(encoded==previous);
  assert(EncodeLuatoolsSessionRecord({{"manual-fixture","",0},std::nullopt},&encoded));
  assert(DecodeLuatoolsSessionRecord(encoded,&restored));
  assert(restored.session.refresh_token.empty()&&!restored.received_at);
  assert(AssessLuatoolsSessionTiming(restored.session,restored.received_at,1100)==Timing::UnknownExpiry);
  // Larger protected-record codecs are opt-in; the legacy adapter retains its
  // original capacity and field validation. All records here are dummy strings.
  LuatoolsSessionRecord large_fixture{{std::string(8192,'a'),std::string(8192,'r'),3600},1000};
  std::string large_encoded;
  assert(!EncodeLuatoolsSessionRecord(large_fixture,&large_encoded));
  assert(EncodeLuatoolsSessionRecord(large_fixture,&large_encoded,kProtectedSessionEnvelopeLimit));
  assert(!DecodeLuatoolsSessionRecord(large_encoded,&restored));
  assert(DecodeLuatoolsSessionRecord(large_encoded,&restored,kProtectedSessionEnvelopeLimit));
  assert(restored.session.access_token==large_fixture.session.access_token);
  assert(restored.session.refresh_token==large_fixture.session.refresh_token);
  assert(restored.received_at==1000 && restored.session.expires_in==3600);
  const auto exact_limit=large_encoded.size();
  assert(EncodeLuatoolsSessionRecord(large_fixture,&large_encoded,exact_limit));
  assert(!EncodeLuatoolsSessionRecord(large_fixture,&large_encoded,exact_limit-1));
  assert(!DecodeLuatoolsSessionRecord(large_encoded,&restored,exact_limit-1));
  assert(!EncodeLuatoolsSessionRecord(original,&large_encoded,0));
  assert(!DecodeLuatoolsSessionRecord(large_encoded,&restored,kProtectedSessionEnvelopeLimit+1));
  assert(!EncodeLuatoolsSessionRecord({{std::string(8193,'a'),"",1},1},
                                      &large_encoded,kProtectedSessionEnvelopeLimit));
  assert(restored.session.access_token==large_fixture.session.access_token);
  // Account renewal scheduling uses an explicit fake clock and callbacks.
  // It is not connected to live provider transport or the installer.
  using Renewal=AccountRenewalStatus;
  AccountRenewal lifecycle;
  unsigned renew_count=0,save_count=0;
  bool save_ok=false,renew_ok=true;
  auto renew=[&](const LuatoolsSession& prior,LuatoolsSession* out){
    ++renew_count;
    assert(prior.refresh_token=="fixture-refresh");
    if(!renew_ok)return false;
    *out={"fixture-rotated-access","fixture-rotated-refresh",3600};
    return true;
  };
  auto save=[&](const LuatoolsSessionRecord& record){
    ++save_count;
    assert(record.session.refresh_token=="fixture-rotated-refresh");
    assert(record.received_at==1040);
    return save_ok;
  };
  assert(lifecycle.Tick(1000,renew,save)==Renewal::NoSession);
  lifecycle.Load({{"manual","",0},std::nullopt});
  assert(lifecycle.Tick(1000,renew,save)==Renewal::UnknownExpiry);
  lifecycle.Load({{"manual","",100},1000});
  assert(lifecycle.Tick(1100,renew,save)==Renewal::ReauthenticationRequired);
  lifecycle.Load(original);
  assert(lifecycle.Tick(1039,renew,save)==Renewal::Fresh);
  assert(lifecycle.Tick(1040,renew,save)==Renewal::SaveFailed);
  assert(lifecycle.HasPendingSave()&&renew_count==1&&save_count==1);
  assert(lifecycle.Tick(1041,renew,save)==Renewal::Deferred);
  save_ok=true;
  assert(lifecycle.Tick(1100,renew,save)==Renewal::Renewed);
  assert(!lifecycle.HasPendingSave()&&renew_count==1&&save_count==2);
  assert(lifecycle.Tick(1101,renew,save)==Renewal::Fresh);
  assert(lifecycle.Tick(1000,renew,save)==Renewal::Deferred);
  lifecycle.Load(original);
  renew_ok=false;
  assert(lifecycle.Tick(1040,renew,save)==Renewal::RefreshFailed);
  assert(lifecycle.Tick(1041,renew,save)==Renewal::Deferred);
  assert(renew_count==2&&save_count==2);
  lifecycle.Reset();
  assert(lifecycle.Tick(1100,renew,save)==Renewal::NoSession);
  // Classify real transport outcomes using synthetic HTTP responses.
  using AH=AccountHttpStatus;
  playden::steam::HttpResponse http_response;
  http_response.status_code=401;
  assert(ClassifyAccountResponse(http_response,false)==AH::Rejected);
  http_response.status_code=403;
  assert(ClassifyAccountResponse(http_response,false)==AH::Rejected);
  http_response.status_code=429;
  assert(ClassifyAccountResponse(http_response,false)==AH::RateLimited);
  http_response.status_code=503;
  assert(ClassifyAccountResponse(http_response,false)==AH::Unavailable);
  http_response.status_code=200;
  assert(ClassifyAccountResponse(http_response,false)==AH::InvalidResponse);
  http_response.body={1,2,3};
  assert(ClassifyAccountResponse(http_response,false)==AH::Accepted);
  assert(ClassifyAccountResponse(http_response,false,2)==AH::InvalidResponse);
  assert(ClassifyAccountResponse(http_response,true)==AH::Canceled);
  http_response.error=playden::steam::HttpError::kTimeout;
  assert(ClassifyAccountResponse(http_response,false)==AH::Unavailable);
  http_response.error=playden::steam::HttpError::kResponseTooLarge;
  assert(ClassifyAccountResponse(http_response,false)==AH::InvalidResponse);
  // Explicit rejection is terminal until a new account session is loaded.
  unsigned detailed_calls=0;
  auto detailed_status=AH::Rejected;
  auto detailed=[&](const LuatoolsSession&,LuatoolsSession*){
    ++detailed_calls;return detailed_status;
  };
  lifecycle.Load(original);
  assert(lifecycle.TickDetailed(1040,detailed,save)==Renewal::ReauthenticationRequired);
  assert(lifecycle.TickDetailed(1400,detailed,save)==Renewal::ReauthenticationRequired);
  assert(detailed_calls==1);
  lifecycle.Load(original);
  detailed_status=AH::RateLimited;
  assert(lifecycle.TickDetailed(1040,detailed,save)==Renewal::RateLimited);
  assert(lifecycle.TickDetailed(1339,detailed,save)==Renewal::Deferred);
  assert(detailed_calls==2);
  detailed_status=AH::Canceled;
  assert(lifecycle.TickDetailed(1340,detailed,save)==Renewal::Canceled);
  assert(lifecycle.TickDetailed(1341,detailed,save)==Renewal::Deferred);
  assert(detailed_calls==3);
  detailed_status=AH::InvalidResponse;
  assert(lifecycle.TickDetailed(1400,detailed,save)==Renewal::InvalidResponse);
  assert(lifecycle.TickDetailed(1500,detailed,save)==Renewal::ReauthenticationRequired);
  assert(detailed_calls==4);
  using LS=LocalSessionStatus;
  assert(DescribeLocalSession(original,1039)==LS::StoredFresh);
  assert(DescribeLocalSession(original,1040)==LS::RenewalDue);
  assert(DescribeLocalSession(original,1100)==LS::Expired);
  assert(DescribeLocalSession(original,999)==LS::InvalidClock);
  assert(DescribeLocalSession({{"manual","",0},std::nullopt},1000)==LS::UnknownExpiry);
  assert(DescribeLocalSession({},1000)==LS::NoReadableSession);
  assert(std::string(LocalSessionStatusLabel(LS::StoredFresh))=="Saved session; expiry not reached");
  assert(std::string(LocalSessionStatusLabel(LS::ManualCredential))=="Manual credential stored; not verified");
  std::atomic<bool> cancel{false};
  int account_calls=0;
  long status=200;
  std::string body=R"({"can_make_requests":true,"daily_limit":100,"daily_usage":23,"api_key_usage_count":42})";
  auto fetch=[&](const playden::steam::HttpRequest& request,const std::atomic<bool>&) {
    ++account_calls;
    assert(request.url=="https://hubcapmanifest.com/api/v1/user/stats?api_key=test%26key");
    assert(!request.allow_plain_http && request.max_response_bytes==65536);
    playden::steam::HttpResponse response;
    response.status_code=status;
    response.body.assign(body.begin(),body.end());
    return response;
  };
  assert(CheckHubcapAccount("",cancel,fetch).status==HubcapStatus::MissingCredential);
  assert(CheckHubcapAccount("bad\nkey",cancel,fetch).status==HubcapStatus::InvalidCredential);
  assert(account_calls==0);
  auto checked=CheckHubcapAccount("test&key",cancel,fetch);
  assert(checked.status==HubcapStatus::Ready && checked.can_make_requests);
  assert(checked.Remaining()==77 && checked.total_calls==42);
  body=R"({"can_make_requests":false})";
  checked=CheckHubcapAccount("test&key",cancel,fetch);
  assert(checked.status==HubcapStatus::Ready && !checked.can_make_requests);
  assert(!checked.Remaining());
  HubcapAccountStatus exhausted{HubcapStatus::Ready,false,10,12,12};
  assert(exhausted.Remaining()==0);
  body=R"({"can_make_requests":"true"})";
  assert(CheckHubcapAccount("test&key",cancel,fetch).status==HubcapStatus::InvalidResponse);
  status=401;
  assert(CheckHubcapAccount("test&key",cancel,fetch).status==HubcapStatus::Rejected);
  status=429;
  assert(CheckHubcapAccount("test&key",cancel,fetch).status==HubcapStatus::RateLimited);
  status=302;
  assert(CheckHubcapAccount("test&key",cancel,fetch).status==HubcapStatus::Unavailable);
  status=503;
  assert(CheckHubcapAccount("test&key",cancel,fetch).status==HubcapStatus::Unavailable);
  cancel=true;
  assert(CheckHubcapAccount("test&key",cancel,fetch).status==HubcapStatus::Canceled);
  assert(account_calls==7);
}
