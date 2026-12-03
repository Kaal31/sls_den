#pragma once
// Windows host adapter. No Windows APIs are used by provider_registry.h or source_resolver.
#include "sls/provider_registry.h"
#include "sls/luatools_session_record.h"
#include "sls/luatools_session_status.h"
#include <ctime>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincred.h>
#pragma comment(lib, "Advapi32.lib")
#endif

namespace playden::sls {
#ifdef _WIN32
inline std::wstring CredentialTarget(const std::string& id) {
    return L"SLS Den/SourceKey/" + std::wstring(id.begin(),id.end());
}
inline bool HasStoredKey(const std::string& id) {
    if(!ValidKeyId(id)) return false;
    PCREDENTIALW credential=nullptr;
    const auto target=CredentialTarget(id);
    const bool found=CredReadW(target.c_str(),CRED_TYPE_GENERIC,0,&credential)!=FALSE;
    const bool present=found && credential && credential->CredentialBlobSize>0;
    if(credential) CredFree(credential);
    return present;
}
inline bool ReadStoredKey(const std::string& id,std::string* value) {
    if(!value || !ValidKeyId(id)) return false;
    value->clear();
    PCREDENTIALW credential=nullptr;
    const auto target=CredentialTarget(id);
    if(!CredReadW(target.c_str(),CRED_TYPE_GENERIC,0,&credential)) return false;
    bool ok=false;
    if(credential && credential->CredentialBlob &&
       credential->CredentialBlobSize>0 && credential->CredentialBlobSize<=2048) {
        const auto* bytes=reinterpret_cast<const char*>(credential->CredentialBlob);
        value->assign(bytes,bytes+credential->CredentialBlobSize);
        ok=true;
    }
    if(credential) CredFree(credential);
    return ok;
}
inline bool StoreKey(const std::string& id,const std::string& value) {
    if(!ValidKeyId(id)||value.size()>2048) return false;
    const auto target=CredentialTarget(id);
    if(value.empty()) return CredDeleteW(target.c_str(),CRED_TYPE_GENERIC,0)!=FALSE ||
                             GetLastError()==ERROR_NOT_FOUND;
    CREDENTIALW credential{};
    credential.Type=CRED_TYPE_GENERIC;
    credential.TargetName=const_cast<wchar_t*>(target.c_str());
    credential.CredentialBlobSize=static_cast<DWORD>(value.size());
    credential.CredentialBlob=reinterpret_cast<LPBYTE>(const_cast<char*>(value.data()));
    credential.Persist=CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&credential,0)!=FALSE;
}

// A session is a single protected record; replacing it cannot leave mixed
// access/refresh generations. Never delete the old record on a failed write.
inline bool StoreLuatoolsSessionRecord(const LuatoolsSessionRecord& record) {
    std::string encoded;
    if(!EncodeLuatoolsSessionRecord(record,&encoded))return false;
    CREDENTIALW credential{};
    credential.Type=CRED_TYPE_GENERIC;
    constexpr wchar_t target[]=L"SLS Den/lua.tools/session-v1";
    credential.TargetName=const_cast<wchar_t*>(target);
    credential.CredentialBlobSize=static_cast<DWORD>(encoded.size());
    credential.CredentialBlob=reinterpret_cast<LPBYTE>(encoded.data());
    credential.Persist=CRED_PERSIST_LOCAL_MACHINE;
    const bool saved=CredWriteW(&credential,0)!=FALSE;
    steam::ZeroizeSecret(encoded);
    if(saved) {
        CredDeleteW(L"SLS Den/lua.tools/access",CRED_TYPE_GENERIC,0);
        CredDeleteW(L"SLS Den/lua.tools/refresh",CRED_TYPE_GENERIC,0);
    }
    return saved;
}
inline bool ReadLuatoolsSessionRecord(LuatoolsSessionRecord* output) {
    if(!output)return false;
    PCREDENTIALW cred=nullptr;
    if(CredReadW(L"SLS Den/lua.tools/session-v1",CRED_TYPE_GENERIC,0,&cred)) {
        bool valid=false;
        if(cred && cred->CredentialBlob && cred->CredentialBlobSize>0 &&
           cred->CredentialBlobSize<=kLuatoolsSessionRecordLimit) {
            const auto* data=reinterpret_cast<const char*>(cred->CredentialBlob);
            valid=DecodeLuatoolsSessionRecord(std::string_view(data,cred->CredentialBlobSize),output);
        }
        if(cred)CredFree(cred);
        // A corrupted current record is not a reason to reuse obsolete tokens.
        return valid;
    }
    if(GetLastError()!=ERROR_NOT_FOUND)return false;
    // Legacy split credentials have no trustworthy issue time. Keep them
    // readable, and migrate only after the next successful protected write.
    auto read=[](const wchar_t* target,std::string* value)->bool {
        PCREDENTIALW old=nullptr;
        if(!CredReadW(target,CRED_TYPE_GENERIC,0,&old))return false;
        const bool valid=old && old->CredentialBlob && old->CredentialBlobSize>0 &&
                         old->CredentialBlobSize<=8192;
        if(valid)value->assign(reinterpret_cast<const char*>(old->CredentialBlob),
                               old->CredentialBlobSize);
        if(old)CredFree(old);
        return valid;
    };
    LuatoolsSessionRecord record;
    if(!read(L"SLS Den/lua.tools/access",&record.session.access_token))return false;
    read(L"SLS Den/lua.tools/refresh",&record.session.refresh_token);
    if(!ValidLuatoolsToken(record.session.access_token) ||
       (!record.session.refresh_token.empty() && !ValidLuatoolsToken(record.session.refresh_token))) {
        steam::ZeroizeSecret(record.session.access_token);
        steam::ZeroizeSecret(record.session.refresh_token);
        return false;
    }
    steam::ZeroizeSecret(output->session.access_token);
    steam::ZeroizeSecret(output->session.refresh_token);
    *output=std::move(record);
    return true;
}
inline bool StoreLuatoolsSessionTokens(const std::string& access,const std::string& refresh) {
    LuatoolsSessionRecord record{{access,refresh,0},std::nullopt};
    const bool saved=StoreLuatoolsSessionRecord(record);
    steam::ZeroizeSecret(record.session.access_token);
    steam::ZeroizeSecret(record.session.refresh_token);
    return saved;
}
inline bool ReadLuatoolsSessionTokens(std::string* access,std::string* refresh) {
    if(!access || !refresh || access==refresh)return false;
    steam::ZeroizeSecret(*access);
    steam::ZeroizeSecret(*refresh);
    LuatoolsSessionRecord record;
    if(!ReadLuatoolsSessionRecord(&record))return false;
    *access=std::move(record.session.access_token);
    *refresh=std::move(record.session.refresh_token);
    return true;
}
inline bool ClearLuatoolsSessionRecord() {
    auto erase=[](const wchar_t* target){
        return CredDeleteW(target,CRED_TYPE_GENERIC,0)!=FALSE || GetLastError()==ERROR_NOT_FOUND;
    };
    // Remove legacy entries first, so a failed legacy deletion cannot make
    // an obsolete credential reappear after the current record is removed.
    const bool access=erase(L"SLS Den/lua.tools/access");
    const bool refresh=erase(L"SLS Den/lua.tools/refresh");
    return access && refresh && erase(L"SLS Den/lua.tools/session-v1");
}
inline void ClearLuatoolsSessionTokens() { (void)ClearLuatoolsSessionRecord(); }
// No network request. Only a non-secret local status is returned to the UI.
inline LocalSessionStatus InspectStoredLuatoolsSession() {
    LuatoolsSessionRecord record;
    if(!ReadLuatoolsSessionRecord(&record))
        return HasStoredKey("luatools")?LocalSessionStatus::ManualCredential:
                                       LocalSessionStatus::NoReadableSession;
    const auto now=std::time(nullptr);
    const auto status=now<0?LocalSessionStatus::InvalidClock:
        DescribeLocalSession(record,static_cast<std::uint64_t>(now));
    steam::ZeroizeSecret(record.session.access_token);
    steam::ZeroizeSecret(record.session.refresh_token);
    return status;
}

#else
inline bool HasStoredKey(const std::string&) {return false;}
inline bool ReadStoredKey(const std::string&,std::string* value) {if(value)value->clear();return false;}
inline bool StoreKey(const std::string&,const std::string&) {return false;}
inline bool StoreLuatoolsSessionRecord(const LuatoolsSessionRecord&) {return false;}
inline bool ReadLuatoolsSessionRecord(LuatoolsSessionRecord*) {return false;}
inline bool ClearLuatoolsSessionRecord() {return false;}
inline bool StoreLuatoolsSessionTokens(const std::string&,const std::string&) {return false;}
inline bool ReadLuatoolsSessionTokens(std::string* a,std::string* r) {if(a)a->clear();if(r)r->clear();return false;}
inline void ClearLuatoolsSessionTokens() {}
inline LocalSessionStatus InspectStoredLuatoolsSession() {return LocalSessionStatus::Unavailable;}
#endif
} // namespace playden::sls
