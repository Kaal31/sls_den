#include "sls/luatools_http.h"
#include <algorithm>
namespace playden::sls {
namespace {
// Public Supabase anonymous key from lua.tools client (not an account secret).
constexpr const char* kSupabaseAnon=
  "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9."
  "eyJpYXQiOjE3NzYwMzkzNzYsImV4cCI6MTg5MzQ1NjAwMCwicm9sZSI6ImFub24iLCJpc3MiOiJzdXBhYmFzZSJ9."
  "f_-K38u3odjltP-g_67FVmG32Vg-_-k-lNBvIaVUVBM";
LuatoolsPost MakeAuthenticatedPost(steam::HttpClient& http,const std::atomic<bool>& cancel,
                                  AccountHttpStatus& status) {
  return [&http,&cancel,&status](std::string_view url,std::string_view body,std::string* response) {
      if(cancel.load()){status=AccountHttpStatus::Canceled;return false;}
      if(!response || (url!=kLuatoolsRedeemUrl && url!=kLuatoolsRefreshUrl)){
        status=AccountHttpStatus::InvalidResponse;return false;
      }
      steam::HttpRequest request;
      request.method=steam::HttpMethod::kPost;
      request.url=std::string(url);
      request.timeout_ms=30000;
      request.max_response_bytes=64*1024;
      request.allow_plain_http=false;
      request.headers={{"Content-Type","application/json"},
                       {"Accept","application/json"},
                       {"apikey",kSupabaseAnon},
                       {"User-Agent","LuaDen/1.0"}};
      request.body.assign(body.begin(),body.end());
      auto result=http.Perform(request,cancel);
      std::fill(request.body.begin(),request.body.end(),0);
      status=ClassifyAccountResponse(result,cancel.load(),request.max_response_bytes);
      if(status==AccountHttpStatus::Accepted)
        response->assign(reinterpret_cast<const char*>(result.body.data()),result.body.size());
      std::fill(result.body.begin(),result.body.end(),0);
      return status==AccountHttpStatus::Accepted;
    };
}
} // namespace
AccountHttpStatus RedeemLuatoolsAccountViaHttp(steam::HttpClient& http,const std::atomic<bool>& cancel,
                                               std::string_view bot_code,LuatoolsSession* session) {
  if(cancel.load())return AccountHttpStatus::Canceled;
  if(!session || !ValidBotCode(bot_code))return AccountHttpStatus::InvalidResponse;
  auto status=AccountHttpStatus::Unavailable;
  if(RedeemLuatoolsCode(bot_code,MakeAuthenticatedPost(http,cancel,status),session))
    return AccountHttpStatus::Accepted;
  return status==AccountHttpStatus::Accepted?AccountHttpStatus::InvalidResponse:status;
}
AccountHttpStatus RefreshLuatoolsAccountViaHttp(steam::HttpClient& http,const std::atomic<bool>& cancel,
                                                const LuatoolsSession& prior,LuatoolsSession* renewed) {
  if(cancel.load())return AccountHttpStatus::Canceled;
  if(!renewed || !ValidLuatoolsToken(prior.refresh_token))return AccountHttpStatus::InvalidResponse;
  auto status=AccountHttpStatus::Unavailable;
  if(RefreshLuatoolsSession(prior,MakeAuthenticatedPost(http,cancel,status),renewed))
    return AccountHttpStatus::Accepted;
  return status==AccountHttpStatus::Accepted?AccountHttpStatus::InvalidResponse:status;
}
bool RedeemLuatoolsViaHttp(steam::HttpClient& http,const std::atomic<bool>& cancel,
                            std::string_view bot_code,LuatoolsSession* session) {
  return RedeemLuatoolsAccountViaHttp(http,cancel,bot_code,session)==AccountHttpStatus::Accepted;
}
bool RefreshLuatoolsViaHttp(steam::HttpClient& http,const std::atomic<bool>& cancel,
                           const LuatoolsSession& prior,LuatoolsSession* renewed) {
  return RefreshLuatoolsAccountViaHttp(http,cancel,prior,renewed)==AccountHttpStatus::Accepted;
}
}
