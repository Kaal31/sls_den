#pragma once
#include "sls/luatools_auth.h"
#include "sls/account_http_status.h"
#include "steam/backend/http_client.h"
#include <atomic>
namespace playden::sls {
// Real HTTPS adapter, shared by Windows and PS5 builds. The host owns HttpClient.
// Detailed outcomes are for account status only and carry no response bodies or secrets.
AccountHttpStatus RefreshLuatoolsAccountViaHttp(steam::HttpClient& http,const std::atomic<bool>& cancel,
                                                const LuatoolsSession& prior,LuatoolsSession* renewed);
AccountHttpStatus RedeemLuatoolsAccountViaHttp(steam::HttpClient& http,const std::atomic<bool>& cancel,
                                               std::string_view bot_code,LuatoolsSession* session);
bool RefreshLuatoolsViaHttp(steam::HttpClient& http,const std::atomic<bool>& cancel,
                           const LuatoolsSession& prior,LuatoolsSession* renewed);
bool RedeemLuatoolsViaHttp(steam::HttpClient& http,const std::atomic<bool>& cancel,
                            std::string_view bot_code,LuatoolsSession* session);
}
