#pragma once
// Read-only account status. This adapter never requests game content or manifests.
#include "steam/backend/http_client.h"
#include "steam/backend/json.h"
#include <algorithm>
#include <functional>
#include <string_view>

namespace playden::sls {
enum class HubcapStatus { MissingCredential, InvalidCredential, Rejected, RateLimited,
                          Unavailable, InvalidResponse, Canceled, Ready };
struct HubcapAccountStatus {
  HubcapStatus status = HubcapStatus::Unavailable;
  bool can_make_requests = false;
};
using HubcapAccountFetch = std::function<steam::HttpResponse(
    const steam::HttpRequest&, const std::atomic<bool>&)>;

inline HubcapAccountStatus CheckHubcapAccount(std::string_view key,
    const std::atomic<bool>& cancel, const HubcapAccountFetch& fetch) {
  if (cancel.load()) return {HubcapStatus::Canceled};
  if (key.empty()) return {HubcapStatus::MissingCredential};
  if (key.size() > 2048) return {HubcapStatus::InvalidCredential};
  for (unsigned char c : key)
    if (c < 33 || c > 126) return {HubcapStatus::InvalidCredential};
  if (!fetch) return {HubcapStatus::Unavailable};
  steam::HttpRequest request;
  request.url = "https://hubcapmanifest.com/api/v1/user/stats?api_key=";
  static constexpr char hex[] = "0123456789ABCDEF";
  for (unsigned char c : key) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
      request.url += static_cast<char>(c);
    else {
      request.url += '%';
      request.url += hex[c >> 4];
      request.url += hex[c & 15];
    }
  }
  request.timeout_ms = 15000;
  request.max_response_bytes = 65536;
  request.allow_plain_http = false;
  request.headers = {{"Accept","application/json"}};
  auto response = fetch(request, cancel);
  std::fill(request.url.begin(), request.url.end(), '\0');
  if (cancel.load() || response.error == steam::HttpError::kCanceled)
    return {HubcapStatus::Canceled};
  if (!response.ok()) return {HubcapStatus::Unavailable};
  if (response.status_code == 401 || response.status_code == 403)
    return {HubcapStatus::Rejected};
  if (response.status_code == 429) return {HubcapStatus::RateLimited};
  if (response.status_code != 200) return {HubcapStatus::Unavailable};
  if (response.body.empty() || response.body.size() > request.max_response_bytes)
    return {HubcapStatus::InvalidResponse};
  const std::string_view body(reinterpret_cast<const char*>(response.body.data()), response.body.size());
  const auto parsed = steam::json::Parse(body, {65536,16,4096,16384});
  const auto* allowed = parsed && parsed->is_object() ? parsed->Find("can_make_requests") : nullptr;
  std::fill(response.body.begin(), response.body.end(), 0);
  if (!allowed || !allowed->is_bool()) return {HubcapStatus::InvalidResponse};
  return {HubcapStatus::Ready, allowed->boolean()};
}
} // namespace playden::sls
