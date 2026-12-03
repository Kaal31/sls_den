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
#endif

namespace playden::sls {
namespace detail {
// Parses exactly one preference file; never consults recovery files.
inline bool ParseSelectionFile(const std::filesystem::path& path, ProviderSelection* out) {
    std::error_code ec;
    // A directory is not a preference file; opening one can appear to succeed on some hosts.
    if(std::filesystem::is_directory(path,ec)) return false;
    std::ifstream in(path,std::ios::binary);
    if(!in) return false;
    std::string value;
    if(!std::getline(in,value) || value.size()>512) return false;
    if(in.peek()!=std::char_traits<char>::eof())return false;
    if(!value.empty() && value.back()=='\r')value.pop_back();
    // Reject empty tokens (leading, trailing, or repeated commas). The
    // in-memory CSV loader would otherwise treat a trailing comma as valid.
    if(!value.empty() && (value.front()==',' || value.back()==',' ||
                          value.find(",,")!=std::string::npos))
        return false;
    ProviderSelection tmp=*out;
    if(!tmp.load_disabled_csv(value)) return false;
    *out=tmp;
    return true;
}
inline std::filesystem::path SelectionBackupPath(const std::filesystem::path& path) {
    auto backup=path;
    backup += ".sls-den-save-bak"; // legacy recoverable-backup name; never round-trip via ANSI
    return backup;
}
} // namespace detail

// Recovery contract: the live file wins when valid. If it is missing or
// invalid, a valid <path>.sls-den-save-bak (left by an interrupted publication,
// including saves made by earlier builds) is loaded, and when the live file is
// missing the backup is renamed back into place. A stale backup next to a valid
// live file is ignored. Nothing is ever deleted here.
inline bool LoadSelection(const std::filesystem::path& path, ProviderSelection* out) {
    if(!out) return false;
    if(path.empty()) return false;
    std::error_code ec;
    if(std::filesystem::is_directory(path,ec)) return false;
    if(detail::ParseSelectionFile(path,out)) return true;
    const auto backup=detail::SelectionBackupPath(path);
    if(!std::filesystem::is_regular_file(backup,ec) || ec) return false;
    if(!detail::ParseSelectionFile(backup,out)) return false;
    ec.clear();
    if(!std::filesystem::exists(path,ec) && !ec){
        std::error_code restore_ec;
        std::filesystem::rename(backup,path,restore_ec); // best effort; data already loaded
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
    }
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
