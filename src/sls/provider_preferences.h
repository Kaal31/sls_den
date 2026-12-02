#pragma once
// Portable, non-secret source selection storage. Hosts select the directory.
// Credentials MUST be stored separately in a secure platform credential store.
#include "sls/provider_registry.h"
#include <filesystem>
#include <fstream>
#include <string>

namespace playden::sls {
inline bool LoadSelection(const std::filesystem::path& path, ProviderSelection* out) {
    if(!out) return false;
    if(path.empty()) return false;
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
    return out->load_disabled_csv(value);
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
    // Do not remove the original unless replacement is required by the platform.
    std::filesystem::rename(tmp,path,ec);
#ifdef _WIN32
    if(ec) {
        // Windows rename does not replace an existing file. Move the original
        // aside first so a failed replacement can restore it. Never delete the
        // live file before the new file is in place.
        auto backup=path;
        backup += ".sls-den-save-bak";
        std::error_code backup_ec;
        if(std::filesystem::exists(backup,backup_ec) && !backup_ec){
            remove_tmp();
            return false;
        }
        backup_ec.clear();
        std::filesystem::rename(path,backup,backup_ec);
        if(backup_ec){
            remove_tmp();
            return false;
        }
        ec.clear();
        std::filesystem::rename(tmp,path,ec);
        if(ec){
            std::error_code restore_ec;
            std::filesystem::rename(backup,path,restore_ec);
            remove_tmp();
            return false;
        }
        std::error_code ignored;
        std::filesystem::remove(backup,ignored);
    }
#endif
    if(ec){remove_tmp();return false;}
    return true;
}
} // namespace playden::sls
