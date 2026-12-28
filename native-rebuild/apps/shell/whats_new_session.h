#pragma once
#include "core/application_settings/application_settings.h"
#include "core/settings/file_store.h"
#include "platform/windows/local_settings_file_store.h"
#include "vendor/nlohmann/json.hpp"
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace lume::shell {
// Local per-profile receipt for the last acknowledged release. The caller
// supplies pre-existing-profile evidence before any fresh preferences are
// created. This does not consult the registry, network, or live user data.
class WhatsNewSession final {
public:
    explicit WhatsNewSession(std::string markerPath,bool previousProfile,
        settings::IFileStore* files=nullptr,std::string current=application_settings::CurrentRelease)
        :files_(files?*files:local_),path_(std::move(markerPath)),release_(std::move(current)){
        const auto parsed=ParseRelease(release_);
        if(!parsed)return;
        identity_=*parsed;
        display_=release_.substr(0,release_.rfind('.'));
        auto seen=Load();
        if(seen){
            // An older build (e.g. rollback) never overwrites a newer receipt.
            pending_=*seen<identity_;
        }else{
            pending_=previousProfile;
            if(!pending_&&!path_.empty())unpersisted_=!Save();
        }
    }
    WhatsNewSession(const WhatsNewSession&)=delete;
    WhatsNewSession& operator=(const WhatsNewSession&)=delete;

    std::optional<std::wstring> Pending()const{
        if(!pending_)return {};
        using J=nlohmann::json;
        // Fixed local release notes: JSON is escaped to ASCII for the host
        // message and never derived from user files or remote HTML.
        const J state{
            {"version",1},{"type","whats-new-state"},{"release",release_},{"displayVersion",display_},
            {"title",{{"zh-CN",u8"本次更新内容"},{"zh-TW",u8"本次更新內容"},{"en","What's new"}}},
            {"bullets",{
                {"zh-CN",J::array({
                    u8"\u79fb\u9664\u795e\u706f\u52a8\u753b\u53ca\u65e7\u914d\u7f6e\u4f9d\u8d56\uff0c\u4fee\u590d\u65e7\u914d\u7f6e\u5bfc\u81f4 Dock \u65e0\u6cd5\u542f\u52a8\u7684\u95ee\u9898\u3002",
                    u8"\u4fee\u590d QQ \u5173\u95ed\u7a97\u53e3\u9a7b\u7559\u6258\u76d8\u540e\u5076\u53d1\u65e0\u6cd5\u901a\u8fc7\u5927 Dock \u5524\u9192\u7684\u95ee\u9898\uff0c\u4fdd\u7559\u5fae\u4fe1\u548c\u666e\u901a\u5e94\u7528\u539f\u6709\u5524\u9192\u65b9\u5f0f\u3002",
                    u8"\u4fee\u590d\u5168\u5c4f\u6e38\u620f\u6309 Win \u5524\u51fa Windows \u4efb\u52a1\u680f\u5931\u6548\uff0c\u5173\u95ed\u5f00\u59cb\u83dc\u5355\u540e\u6062\u590d\u5168\u5c4f\u9690\u85cf\u3002",
                    u8"\u4fee\u590d\u5168\u5c4f\u6e38\u620f\u540e\u65b9\u6709\u6700\u5927\u5316\u5e94\u7528\u3001\u524d\u65b9\u5207\u51fa\u5c0f\u7a97\u53e3\u65f6\u4efb\u52a1\u680f\u5076\u53d1\u8bef\u663e\u793a\u7684\u95ee\u9898\uff0c\u540c\u65f6\u4fdd\u7559\u6b63\u5e38\u6700\u5927\u5316\u7a97\u53e3\u7684\u5e38\u9a7b\u89c4\u5219\u3002",
                    u8"\u4fee\u590d\u5168\u5c4f\u65f6\u4e3b\u52a8 Dock \u5feb\u6377\u952e\u65e0\u6cd5\u5524\u51fa\u7684\u95ee\u9898\uff0c\u65b0\u589e Alt \u00d72 \u5feb\u6377\u8bbe\u4e3a\u53cc\u51fb Alt \u7684\u6309\u94ae\u3002",
                    u8"\u4fee\u590d\u9000\u51fa\u3001\u91cd\u542f\u7ec4\u4ef6\u6216\u8986\u76d6\u66f4\u65b0\u963f\u865e\u684c\u9762\u65f6\uff0c\u8fde\u5e26\u5173\u95ed\u6e38\u620f\u5899\u53ca\u5c55\u793a\u5361\u542f\u52a8\u7684\u5916\u90e8\u7a0b\u5e8f\u7684\u95ee\u9898\u3002",
                    u8"\u7edf\u4e00\u7ec4\u4ef6\u52a8\u6548\u968f\u6240\u5728\u663e\u793a\u5668\u5237\u65b0\uff0c\u4fdd\u7559\u52a8\u753b\u5e45\u5ea6\u3001\u65f6\u957f\u4e0e\u539f\u6709\u4ea4\u4e92\uff1b\u4fdd\u7559 Dock \u6b63\u5e38\u60ac\u505c\u52a8\u753b\u3001\u7a97\u53e3\u9884\u89c8\u548c\u900f\u660e\u4efb\u52a1\u680f\u3002",
                    u8"\u6536\u7eb3\u8fd8\u539f\u5931\u8d25\u65f6\u660e\u786e\u63d0\u793a\u6587\u4ef6\u5360\u7528\u7b49\u539f\u56e0\uff0c\u7ec4\u4ef6\u64cd\u4f5c\u5931\u8d25\u4e0d\u518d\u6253\u5f00\u8bbe\u7f6e\u9875\uff1b\u4fdd\u6301\u539f\u6709\u6536\u7eb3\u89c4\u5219\u3001\u7ec4\u4ef6\u8bbe\u7f6e\u548c\u4e2a\u4eba\u6570\u636e\u3002",
                    u8"\u91cd\u65b0\u6574\u7406\u5b8c\u6574\u7684\u79bb\u7ebf\u4f7f\u7528\u8bf4\u660e\uff0c\u8865\u5145\u6e38\u620f\u5899\u3001\u5c55\u793a\u5361\u3001\u73af\u5f62\u5e94\u7528\u3001\u6536\u7eb3\u76d2\u3001\u7075\u52a8\u5c9b\u548c\u5168\u90e8\u684c\u9762\u7ec4\u4ef6\u64cd\u4f5c\u3002",
                    u8"\u7248\u672c\u5347\u7ea7\u81f3 1.0.2\uff0c\u65e7\u7248\u7528\u6237\u53ef\u68c0\u67e5\u66f4\u65b0\uff1b\u9996\u6b21\u4ece\u65e7\u7248\u5347\u7ea7\u524d\uff0c\u8bf7\u5148\u4fdd\u5b58\u5e76\u9000\u51fa\u901a\u8fc7\u65e7\u7ec4\u4ef6\u542f\u52a8\u4e14\u4ecd\u5728\u8fd0\u884c\u7684\u6e38\u620f\u3002"
                })},
                {"zh-TW",J::array({
                    u8"\u79fb\u9664\u795e\u71c8\u52d5\u756b\u53ca\u820a\u8a2d\u5b9a\u4f9d\u8cf4\uff0c\u4fee\u5fa9\u820a\u8a2d\u5b9a\u9020\u6210 Dock \u7121\u6cd5\u555f\u52d5\u7684\u554f\u984c\u3002",
                    u8"\u4fee\u5fa9 QQ \u95dc\u9589\u8996\u7a97\u99d0\u7559\u7cfb\u7d71\u5323\u5f8c\u5076\u767c\u7121\u6cd5\u900f\u904e\u5927 Dock \u559a\u9192\u7684\u554f\u984c\uff0c\u4fdd\u7559\u5fae\u4fe1\u548c\u4e00\u822c\u61c9\u7528\u539f\u6709\u559a\u9192\u65b9\u5f0f\u3002",
                    u8"\u4fee\u5fa9\u5168\u87a2\u5e55\u904a\u6232\u6309 Win \u986f\u793a Windows \u5de5\u4f5c\u5217\u5931\u6548\uff0c\u95dc\u9589\u958b\u59cb\u529f\u80fd\u8868\u5f8c\u6062\u5fa9\u96b1\u85cf\u3002",
                    u8"\u4fee\u5fa9\u5168\u87a2\u5e55\u904a\u6232\u5f8c\u65b9\u6709\u6700\u5927\u5316\u61c9\u7528\u3001\u524d\u65b9\u5207\u51fa\u5c0f\u8996\u7a97\u6642\u5de5\u4f5c\u5217\u5076\u767c\u8aa4\u986f\u793a\u7684\u554f\u984c\uff0c\u4fdd\u7559\u4e00\u822c\u6700\u5927\u5316\u8996\u7a97\u7684\u5e38\u99d0\u898f\u5247\u3002",
                    u8"\u4fee\u5fa9\u5168\u87a2\u5e55\u6642\u4e3b\u52d5 Dock \u5feb\u6377\u9375\u7121\u6cd5\u53eb\u51fa\u7684\u554f\u984c\uff0c\u65b0\u589e Alt \u00d72 \u5feb\u6377\u8a2d\u70ba\u96d9\u64ca Alt \u7684\u6309\u9215\u3002",
                    u8"\u4fee\u5fa9\u7d50\u675f\u3001\u91cd\u65b0\u555f\u52d5\u5143\u4ef6\u6216\u8986\u84cb\u66f4\u65b0\u963f\u865e\u684c\u9762\u6642\uff0c\u9023\u5e36\u95dc\u9589\u904a\u6232\u7246\u53ca\u5c55\u793a\u5361\u555f\u52d5\u7684\u5916\u90e8\u7a0b\u5f0f\u7684\u554f\u984c\u3002",
                    u8"\u7d71\u4e00\u5143\u4ef6\u52d5\u6548\u96a8\u6240\u5728\u986f\u793a\u5668\u66f4\u65b0\uff0c\u4fdd\u7559\u52d5\u756b\u5e45\u5ea6\u3001\u6642\u9577\u53ca\u539f\u6709\u4e92\u52d5\uff1b\u4fdd\u7559 Dock \u6b63\u5e38\u61f8\u505c\u52d5\u756b\u3001\u8996\u7a97\u9810\u89bd\u53ca\u900f\u660e\u5de5\u4f5c\u5217\u3002",
                    u8"\u6536\u7d0d\u9084\u539f\u5931\u6557\u6642\u660e\u78ba\u63d0\u793a\u6a94\u6848\u5360\u7528\u7b49\u539f\u56e0\uff0c\u5143\u4ef6\u64cd\u4f5c\u5931\u6557\u4e0d\u518d\u958b\u555f\u8a2d\u5b9a\u9801\uff1b\u7dad\u6301\u539f\u6709\u6536\u7d0d\u898f\u5247\u3001\u5143\u4ef6\u8a2d\u5b9a\u8207\u500b\u4eba\u8cc7\u6599\u3002",
                    u8"\u91cd\u65b0\u6574\u7406\u5b8c\u6574\u7684\u96e2\u7dda\u4f7f\u7528\u8aaa\u660e\uff0c\u88dc\u5145\u904a\u6232\u7246\u3001\u5c55\u793a\u5361\u3001\u74b0\u5f62\u61c9\u7528\u3001\u6536\u7d0d\u76d2\u3001\u9748\u52d5\u5cf6\u53ca\u6240\u6709\u684c\u9762\u5143\u4ef6\u64cd\u4f5c\u3002",
                    u8"\u7248\u672c\u5347\u7d1a\u81f3 1.0.2\uff0c\u820a\u7248\u4f7f\u7528\u8005\u53ef\u6aa2\u67e5\u66f4\u65b0\uff1b\u9996\u6b21\u5f9e\u820a\u7248\u5347\u7d1a\u524d\uff0c\u8acb\u5132\u5b58\u4e26\u7d50\u675f\u900f\u904e\u820a\u5143\u4ef6\u555f\u52d5\u4e14\u4ecd\u57f7\u884c\u7684\u904a\u6232\u3002"
                })},
                {"en",J::array({
                    "Removed the retired Genie animation and legacy dependency that could prevent Dock startup.",
                    "Fixed occasional failure to wake QQ after it closes to the tray, preserving the existing WeChat and ordinary app behavior.",
                    "Fixed Win-key taskbar reveal in fullscreen games; closing Start restores fullscreen hiding.",
                    "Fixed a stray taskbar over fullscreen games with smaller foreground windows and a maximized app behind them; ordinary maximized windows retain their native bar.",
                    "Fixed intentional Dock summoning in fullscreen and added an Alt \u00d72 preset to set double-tap Alt directly.",
                    "Fixed external games and apps launched by widgets being closed when Ayu Desktop exits, restarts a renderer or upgrades.",
                    "Improved widget animations with display-synchronised frames, preserving motion amplitude, duration, Dock hover, window previews and taskbar transparency.",
                    "Restore failures identify files in use; widget operation failures show a warning without opening settings. Existing organizer rules, settings and personal data are retained.",
                    "Expanded the offline usage guide with every visible widget, game covers, the ring selector, storage box and Dynamic Island.",
                    "Version 1.0.2 is available to earlier previews. Before upgrading from an affected old build, save and close games still running from its widgets."
                })}
            }}
        };
        const auto wire=state.dump(-1,' ',true);
        return std::wstring(wire.begin(),wire.end());
    }
    bool Acknowledge(std::string_view release){
        // An unrelated or stale frontend action cannot clear a new version.
        if(release_!=release||!ParseRelease(release))return false;
        if(!pending_&&!unpersisted_)return true;
        pending_=false; // Even if storage fails, never reopen in this process.
        unpersisted_=!Save();
        return !unpersisted_;
    }

private:
    using Version=std::array<uint32_t,4>;
    static std::optional<Version> ParseRelease(std::string_view value){
        if(value.empty()||value.size()>43)return {};
        Version result{};
        std::size_t offset=0;
        for(unsigned i=0;i<result.size();++i){
            const auto next=value.find('.',offset);
            if((i+1<result.size())!=(next!=value.npos))return {};
            const auto part=value.substr(offset,next==value.npos?value.npos:next-offset);
            if(part.empty()||part.size()>10||(part.size()>1&&part[0]=='0'))return {};
            const auto parsed=std::from_chars(part.data(),part.data()+part.size(),result[i]);
            if(parsed.ec!=std::errc{}||parsed.ptr!=part.data()+part.size())return {};
            offset=next==value.npos?value.size():next+1;
        }
        return result;
    }
    std::optional<Version> Load()const{
        if(path_.empty())return {};
        try{
            std::string bytes;
            if(!files_.ReadBounded(path_,512,bytes))return {};
            const auto json=nlohmann::json::parse(bytes,nullptr,false);
            if(!json.is_object()||json.size()!=2||!json.contains("version")||!json["version"].is_number_integer()||
               json["version"]!=1||!json.contains("seen")||!json["seen"].is_string())return {};
            return ParseRelease(json["seen"].get_ref<const std::string&>());
        }catch(...){return {};}
    }
    bool Save(){
        if(path_.empty())return false;
        const auto staged=path_+".tmp";
        try{
            const auto encoded=nlohmann::json{{"version",1},{"seen",release_}}.dump();
            if(files_.Write(staged,encoded)&&files_.Rename(staged,path_))return true;
        }catch(...){}
        try{files_.Remove(staged);}catch(...){}
        return false;
    }
    platform::windows::LocalSettingsFileStore local_;
    settings::IFileStore& files_;
    std::string path_,release_,display_;
    Version identity_{};
    bool pending_=false,unpersisted_=false;
};
}
