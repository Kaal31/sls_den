#pragma once
// Account operation outcomes only. No manifest or content endpoints are involved.
#include "steam/backend/http_client.h"
namespace playden::sls {
enum class AccountHttpStatus {
  Accepted, Rejected, RateLimited, Unavailable, Canceled, InvalidResponse
};
inline AccountHttpStatus ClassifyAccountResponse(const steam::HttpResponse& response,
                                                bool canceled,
                                                std::size_t response_limit=64*1024) {
  if(canceled || response.error==steam::HttpError::kCanceled)return AccountHttpStatus::Canceled;
  if(response.error==steam::HttpError::kResponseTooLarge ||
     response.error==steam::HttpError::kResponseHeadersTooLarge)
    return AccountHttpStatus::InvalidResponse;
  if(!response.ok())return AccountHttpStatus::Unavailable;
  if(response.status_code==401 || response.status_code==403)return AccountHttpStatus::Rejected;
  if(response.status_code==429)return AccountHttpStatus::RateLimited;
  if(response.status_code==200 || response.status_code==201) {
    return response.body.empty() || response.body.size()>response_limit?
      AccountHttpStatus::InvalidResponse:AccountHttpStatus::Accepted;
  }
  if(response.status_code>=400 && response.status_code<500)
    return AccountHttpStatus::InvalidResponse;
  return AccountHttpStatus::Unavailable;
}
} // namespace playden::sls
