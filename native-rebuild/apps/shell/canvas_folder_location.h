#pragma once
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <filesystem>
#include <functional>

namespace lume::shell {
namespace canvas_location {
namespace fs=std::filesystem;

// A context menu only opens a real local folder, never executes the item or
// resolves shell links through a network/search prompt.
inline fs::path LocalExisting(const fs::path& path,bool directory) {
    if(!path.is_absolute()||path.root_name().native().size()!=2||
       path.root_name().native()[1]!=L':'||path.native().find(L':',2)!=std::wstring::npos)return {};
    const auto type=GetDriveTypeW(path.root_path().c_str());
    if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)return {};
    std::error_code ec;
    const auto canonical=fs::canonical(path,ec);
    if(ec||!canonical.is_absolute()||canonical.root_name().native().size()!=2||
       canonical.root_name().native()[1]!=L':')return {};
    const auto canonicalType=GetDriveTypeW(canonical.root_path().c_str());
    if(canonicalType!=DRIVE_FIXED&&canonicalType!=DRIVE_REMOVABLE)return {};
    return (directory?fs::is_directory(canonical,ec):fs::is_regular_file(canonical,ec))&&!ec?canonical:fs::path{};
}
inline fs::path ProgramFolder(const fs::path& path) {
    auto source=LocalExisting(path,false);
    if(source.empty())return {};
    if(_wcsicmp(source.extension().c_str(),L".lnk")==0){
        Microsoft::WRL::ComPtr<IShellLinkW> link;
        Microsoft::WRL::ComPtr<IPersistFile> persist;
        wchar_t target[32768]{};
        if(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))&&
           SUCCEEDED(link.As(&persist))&&SUCCEEDED(persist->Load(source.c_str(),STGM_READ))&&
           SUCCEEDED(link->GetPath(target,32768,nullptr,SLGP_RAWPATH))){
            auto resolved=LocalExisting(fs::path(target),false);
            if(!resolved.empty())source=std::move(resolved);
        }
    }
    return LocalExisting(source.parent_path(),true);
}
inline fs::path ItemFolder(const fs::path& item) {
    if(_wcsicmp(item.extension().c_str(),L".lnk")==0)return ProgramFolder(item);
    auto actual=LocalExisting(item,false);
    if(actual.empty())actual=LocalExisting(item,true);
    return actual.empty()?fs::path{}:LocalExisting(actual.parent_path(),true);
}
inline bool Open(HWND owner,const fs::path& requested,const std::function<void(const std::wstring&)>& test={}) {
    const auto folder=LocalExisting(requested,true);
    if(folder.empty())return false;
    if(test){test(folder.native());return true;}
    return reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32;
}
}
}
