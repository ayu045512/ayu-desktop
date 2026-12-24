#pragma once
#include "core/organizer/organizer_model.h"
#include "platform/windows/organizer/organizer_text.h"
#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <filesystem>
#include <algorithm>
#include <cwctype>
#include <map>
namespace lume::platform::windows {
class OrganizerCategories {
    // All, folders, applications, games and remaining files.
    std::map<std::string,unsigned> cache;
    static unsigned Detect(const organizer::Item& item) {
        if(item.kind==organizer::ItemKind::Folder)return 1;
        const auto file=std::filesystem::u8path(item.path);
        std::wstring target=file.wstring(),args;
        const auto ext=OrganizerPathKey(file.extension().u8string());
        const bool local=target.size()>2&&target[1]==L':'&&GetDriveTypeW(file.root_path().c_str())==DRIVE_FIXED;
        if(local&&ext==".url"){
            wchar_t address[4096]{};
            GetPrivateProfileStringW(L"InternetShortcut",L"URL",L"",address,4096,file.c_str());
            args=address;
        }else if(local&&ext==".lnk"){
            Microsoft::WRL::ComPtr<IShellLinkW> link;
            Microsoft::WRL::ComPtr<IPersistFile> stored;
            if(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))&&
               SUCCEEDED(link.As(&stored))&&SUCCEEDED(stored->Load(file.c_str(),STGM_READ))){
                wchar_t raw[8192]{};WIN32_FIND_DATAW attributes{};
                if(SUCCEEDED(link->GetPath(raw,8192,&attributes,SLGP_RAWPATH))&&raw[0]){
                    target=raw;
                    if(attributes.dwFileAttributes!=INVALID_FILE_ATTRIBUTES&&(attributes.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return 1;
                    if(target.size()>2&&target[1]==L':'&&GetDriveTypeW(std::filesystem::path(target).root_path().c_str())==DRIVE_FIXED){
                        auto flags=GetFileAttributesW(raw);
                        if(flags!=INVALID_FILE_ATTRIBUTES&&(flags&FILE_ATTRIBUTE_DIRECTORY))return 1;
                    }
                }
                if(SUCCEEDED(link->GetArguments(raw,8192)))args=raw;
            }
        }
        const auto suffix=OrganizerPathKey(std::filesystem::path(target).extension().u8string());
        const bool app=suffix==".exe"||suffix==".lnk"||suffix==".msi"||suffix==".bat"||suffix==".cmd"||
            suffix==".com"||suffix==".appref-ms"||suffix==".msix"||suffix==".appx";
        if(!app&&suffix!=".url")return 4;
        auto signature=target+L" "+args+L" "+OrganizerWide(item.name);
        for(auto& c:signature)c=c==L'/'?L'\\':static_cast<wchar_t>(std::towlower(c));
        for(auto token:{L"steam:",L"-applaunch ",L"steamapps\\common\\",L"com.epicgames.launcher:",L"uplay:",
                L"origin2:",L"eaapp:",L"goggalaxy:",L"/gameid=",L"\\gameid=",L"wegame:",L"tencentgame:",
                L"battlenet:",L"roblox-player:",L"minecraft:",L"\\riot games\\",L"\\gog games\\",L"\\xboxgames\\",
                L"\\games\\",L"\\游戏\\",L"\\epic games\\",L"\\wegameapps\\",L"\\game\\",L"-win64-shipping.exe",
                L"\\league of legends\\",L"英雄联盟",L"无畏契约",L"王者荣耀",L"和平精英",L"原神",L"绝区零",L"崩坏",L"穿越火线",L"地下城与勇士"})
            if(signature.find(token)!=std::wstring::npos)return 3;
        return app?2u:4u;
    }
public:
    void Clear(){cache.clear();}
    unsigned Kind(const organizer::Item& item){
        if(item.category&&item.category<=4)return item.category;
        const auto found=cache.find(item.path);
        if(found!=cache.end())return found->second;
        unsigned category=4;
        try{category=Detect(item);}catch(...){}
        cache.emplace(item.path,category);return category;
    }
};
}
