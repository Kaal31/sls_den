#pragma once
// Account-session record codec. No networking or content access.
// Encoded records contain secrets: use protected credential storage only.
#include "sls/luatools_auth.h"
#include <charconv>
#include <system_error>

namespace playden::sls {
struct LuatoolsSessionRecord {
  LuatoolsSession session;
  std::optional<std::uint64_t> received_at;
};
// Windows Credential Manager limits generic credential blobs to 2560 bytes.
inline constexpr std::size_t kLuatoolsSessionRecordLimit=2560;
inline bool EncodeLuatoolsSessionRecord(const LuatoolsSessionRecord& record,std::string* output) {
  if(!output || !ValidLuatoolsToken(record.session.access_token) ||
     (!record.session.refresh_token.empty() && !ValidLuatoolsToken(record.session.refresh_token)) ||
     record.session.expires_in<0 || record.session.expires_in>86400)return false;
  std::string encoded="LDS1\n";
  encoded+=record.received_at?std::to_string(*record.received_at):"-";
  encoded+='\n';
  encoded+=std::to_string(record.session.expires_in);
  encoded+='\n';
  encoded+=record.session.access_token;
  encoded+='\n';
  encoded+=record.session.refresh_token;
  if(encoded.size()>kLuatoolsSessionRecordLimit){steam::ZeroizeSecret(encoded);return false;}
  steam::ZeroizeSecret(*output);
  *output=std::move(encoded);
  return true;
}
inline bool DecodeLuatoolsSessionRecord(std::string_view encoded,LuatoolsSessionRecord* output) {
  if(!output || encoded.size()>kLuatoolsSessionRecordLimit || encoded.substr(0,5)!="LDS1\n")return false;
  encoded.remove_prefix(5);
  auto line=[&](std::string_view* field){
    auto end=encoded.find('\n');
    if(end==std::string_view::npos)return false;
    *field=encoded.substr(0,end);encoded.remove_prefix(end+1);return true;
  };
  std::string_view received,expiry,access;
  if(!line(&received)||!line(&expiry)||!line(&access))return false;
  auto number=[](std::string_view field,std::uint64_t* value){
    if(field.empty())return false;
    auto result=std::from_chars(field.data(),field.data()+field.size(),*value);
    return result.ec==std::errc{} && result.ptr==field.data()+field.size();
  };
  std::optional<std::uint64_t> received_at;
  std::uint64_t n=0;
  if(received!="-"){if(!number(received,&n))return false;received_at=n;}
  if(!number(expiry,&n)||n>86400||!ValidLuatoolsToken(access)||
     (!encoded.empty()&&!ValidLuatoolsToken(encoded)))return false;
  LuatoolsSessionRecord record{{std::string(access),std::string(encoded),static_cast<int>(n)},received_at};
  steam::ZeroizeSecret(output->session.access_token);
  steam::ZeroizeSecret(output->session.refresh_token);
  *output=std::move(record);
  return true;
}
} // namespace playden::sls
