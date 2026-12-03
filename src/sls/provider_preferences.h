#pragma once
// Portable, non-secret source selection storage. Hosts select the directory.
// Credentials MUST be stored separately in a secure platform credential store.
#include "sls/provider_registry.h"
#include <filesystem>
#include <fstream>
#include <string>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace playden::sls {
namespace detail {
// Test-only fault injection (synthetic fixtures). Production code never sets these.
struct FaultHooks {
    bool fail_close=false;                 // report a failed close() of the temp file
    bool fail_sync=false;                  // report a failed durable flush of the temp file
    const std::filesystem::path* unreadable=nullptr; // treat this path as present but unreadable
    void (*before_restore)()=nullptr;      // runs just before a backup restore attempt
};
inline FaultHooks& Faults(){ static FaultHooks h; return h; }
enum class ParseResult { Ok, Missing, Unreadable, Invalid };
// Parses exactly one preference file; never consults recovery files.
// Missing/Invalid may fall back to a backup; Unreadable must not (the live
// file may be valid and newer, just temporarily inaccessible).
inline ParseResult ParseSelectionFile(const std::filesystem::path& path, ProviderSelection* out) {
    std::error_code ec;
    const auto st=std::filesystem::status(path,ec);
    if(st.type()==std::filesystem::file_type::not_found) return ParseResult::Missing;
    if(ec) return ParseResult::Unreadable;
    // A directory is not a preference file.
    if(st.type()==std::filesystem::file_type::directory) return ParseResult::Invalid;
    const auto* unreadable=Faults().unreadable;
    if(unreadable && *unreadable==path) return ParseResult::Unreadable;
    std::ifstream in(path,std::ios::binary);
    if(!in) return ParseResult::Unreadable;
    std::string value;
    if(!std::getline(in,value)){
        return in.bad()?ParseResult::Unreadable:ParseResult::Invalid;
    }
    if(value.size()>512) return ParseResult::Invalid;
    if(in.peek()!=std::char_traits<char>::eof())return in.bad()?ParseResult::Unreadable:ParseResult::Invalid;
    if(!value.empty() && value.back()=='\r')value.pop_back();
    // Reject empty tokens (leading, trailing, or repeated commas). The
    // in-memory CSV loader would otherwise treat a trailing comma as valid.
    if(!value.empty() && (value.front()==',' || value.back()==',' ||
                          value.find(",,")!=std::string::npos))
        return ParseResult::Invalid;
    ProviderSelection tmp=*out;
    if(!tmp.load_disabled_csv(value)) return ParseResult::Invalid;
    *out=tmp;
    return ParseResult::Ok;
}
// Restores backup to path only if path does not exist (never replaces).
inline void RestoreBackupNoReplace(const std::filesystem::path& backup,const std::filesystem::path& path) {
#ifdef _WIN32
    MoveFileExW(backup.c_str(),path.c_str(),0); // fails if destination exists
#else
    std::error_code ec;
    std::filesystem::create_hard_link(backup,path,ec); // link() fails with EEXIST
    if(!ec){ std::error_code ignored; std::filesystem::remove(backup,ignored); }
#endif
}
// Durably flushes a closed file's data. Returns false on failure.
inline bool SyncFile(const std::filesystem::path& file) {
    if(Faults().fail_sync) return false;
#ifdef _WIN32
    HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                         OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE) return false;
    const bool ok=FlushFileBuffers(h)!=0;
    CloseHandle(h);
    return ok;
#else
    const int fd=::open(file.c_str(),O_RDONLY);
    if(fd<0) return false;
    const bool ok=::fsync(fd)==0;
    ::close(fd);
    return ok;
#endif
}
inline std::filesystem::path SelectionBackupPath(const std::filesystem::path& path) {
    auto backup=path;
    backup += ".sls-den-save-bak"; // legacy recoverable-backup name; never round-trip via ANSI
    return backup;
}
} // namespace detail

// Recovery contract: the live file wins when valid. If it is missing or
// present-but-unparseable, a valid <path>.sls-den-save-bak (left by an
// interrupted publication, including saves from earlier builds) is loaded. A
// live file that cannot be read (permissions, sharing violation, I/O error) is
// a failure: output untouched, backup not consulted, nothing renamed. When the
// live file is missing the backup is restored with a no-replace operation, so
// a live file that appears concurrently is never overwritten. A stale backup
// beside a valid live file is ignored. Nothing is ever deleted here.
// Limitation: concurrent multi-process saves of one path are not supported
// (single fixed .tmp name); the app has one process owning its preferences.
inline bool LoadSelection(const std::filesystem::path& path, ProviderSelection* out) {
    using detail::ParseResult;
    if(!out) return false;
    if(path.empty()) return false;
    std::error_code ec;
    if(std::filesystem::is_directory(path,ec)) return false;
    const auto live=detail::ParseSelectionFile(path,out);
    if(live==ParseResult::Ok) return true;
    if(live==ParseResult::Unreadable) return false;
    const auto backup=detail::SelectionBackupPath(path);
    ec.clear();
    if(!std::filesystem::is_regular_file(backup,ec) || ec) return false;
    if(detail::ParseSelectionFile(backup,out)!=ParseResult::Ok) return false;
    if(live==ParseResult::Missing){
        if(detail::Faults().before_restore) detail::Faults().before_restore();
        detail::RestoreBackupNoReplace(backup,path); // best effort; data already loaded
    }
    return true;
}
inline bool SaveSelection(const std::filesystem::path& path,const ProviderSelection& selection) {
    if(path.empty())return false;
    std::error_code ec;
    const auto parent=path.parent_path();
    if(!parent.empty()){
        std::filesystem::create_directories(parent,ec);
        if(ec)return false;
    }
    // Never replace a directory (or the unrelated files inside it) with a preference file.
    if(std::filesystem::is_directory(path,ec) && !ec)return false;
    auto tmp=path;
    tmp += ".tmp"; // append natively; never round-trip Unicode Windows paths through ANSI
    auto remove_tmp=[&](){
        std::error_code ignored;
        if(std::filesystem::is_regular_file(tmp,ignored))
            std::filesystem::remove(tmp,ignored);
    };
    {
        std::ofstream out(tmp,std::ios::binary|std::ios::trunc);
        if(!out){remove_tmp();return false;}
        out<<selection.disabled_csv()<<"\n";
        out.flush();
        if(!out.good()){remove_tmp();return false;}
        out.close(); // a failed close can mean incomplete data: never publish it
        if(detail::Faults().fail_close || out.fail()){remove_tmp();return false;}
    }
    if(!detail::SyncFile(tmp)){remove_tmp();return false;}
#ifdef _WIN32
    // Native atomic replace: the original is either fully replaced or untouched.
    ec.clear();
    if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
        ec=std::error_code(static_cast<int>(GetLastError()),std::system_category());
    }
#else
    std::filesystem::rename(tmp,path,ec); // POSIX rename atomically replaces
#endif
    if(ec){remove_tmp();return false;}
    {
        // New live file is valid: a leftover backup is now stale. Best effort.
        std::error_code ignored;
        std::filesystem::remove(detail::SelectionBackupPath(path),ignored);
    }
    return true;
}
} // namespace playden::sls
