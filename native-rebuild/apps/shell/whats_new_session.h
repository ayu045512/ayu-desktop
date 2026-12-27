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
                    u8"主题材质设置统一为旧版单入口；毛玻璃同样支持自定义颜色、实时预览和自动应用，无需手动确认。",
                    u8"系统快捷组件修正单项图标与操作重叠；单、双、三项均支持各系统功能可用的直接操作。",
                    u8"\u6e38\u620f\u5899\u652f\u6301\u6587\u4ef6\u5939\u6279\u91cf\u5bfc\u5165\u548c\u6574\u5899\u62d6\u52a8\uff1b\u6e38\u620f\u5c55\u793a\u5361\u4f18\u5148\u8bfb\u53d6\u672c\u5730\u6d77\u62a5\uff0c\u5c01\u9762\u8bbe\u7f6e\u5185\u76f4\u63a5\u8054\u7f51\u641c\u7d22\uff0c\u5355\u72ec\u5220\u9664\u5c55\u793a\u5361\u4e0d\u4f1a\u5220\u9664\u6e38\u620f\u6587\u4ef6\u3002",
                    u8"\u4f18\u5316 Win+D\u3001\u53f3\u952e\u83dc\u5355\u5173\u95ed\u4e0e\u684c\u9762\u70b9\u51fb\u540e\u7684\u7a97\u53e3\u6392\u5217\uff1b\u8bc6\u522b\u622a\u56fe\u906e\u7f69\u65f6\u4fdd\u6301\u8bbe\u7f6e\u9875\u9762\u53ef\u89c1\uff0c\u907f\u514d\u9519\u8bef\u5730\u6682\u505c\u7f51\u9875\u3002",
                    u8"旧收纳篮整张卡片的圆角、抬升、描边和名称反馈与灵动收纳盒一致，保留原收纳功能。",
                    u8"灵动收纳盒快览保持展开，鼠标移出不收回；点击组件外或失去焦点时才收回。"
                })},
                {"zh-TW",J::array({
                    u8"主題材質設定統一為舊版單一入口；毛玻璃同樣支援自訂顏色、即時預覽和自動套用，無需手動確認。",
                    u8"系統快捷元件修正單項圖示與操作重疊；單、雙、三項均支援各系統功能可用的直接操作。",
                    u8"\u904a\u6232\u7246\u652f\u63f4\u8cc7\u6599\u593e\u6279\u6b21\u532f\u5165\u8207\u6574\u7246\u62d6\u52d5\uff1b\u904a\u6232\u5c55\u793a\u5361\u512a\u5148\u8b80\u53d6\u672c\u6a5f\u6d77\u5831\uff0c\u5c01\u9762\u8a2d\u5b9a\u5167\u76f4\u63a5\u9023\u7db2\u641c\u5c0b\uff0c\u55ae\u7368\u522a\u9664\u5c55\u793a\u5361\u4e0d\u6703\u522a\u9664\u904a\u6232\u6a94\u6848\u3002",
                    u8"\u6539\u5584 Win+D\u3001\u53f3\u9375\u9078\u55ae\u95dc\u9589\u8207\u684c\u9762\u9ede\u64ca\u5f8c\u7684\u8996\u7a97\u6392\u5217\uff1b\u8fa8\u8b58\u622a\u5716\u906e\u7f69\u6642\u7dad\u6301\u8a2d\u5b9a\u9801\u9762\u53ef\u898b\uff0c\u907f\u514d\u932f\u8aa4\u66ab\u505c\u7db2\u9801\u3002",
                    u8"舊收納籃整張卡片的圓角、抬升、描邊及名稱回饋與靈動收納盒一致，保留原收納功能。",
                    u8"靈動收納盒快覽維持展開，滑鼠移出不收合；點擊元件之外或失去焦點時才收合。"
                })},
                {"en",J::array({
                    "One familiar material settings panel, including blur glass, with custom color, live preview and automatic application.",
                    "Fixed system shortcut icon/action overlap; one, two and three-slot layouts support available direct system actions.",
                    "Game Wall supports folder import and whole-wall dragging. Game cards prefer local artwork, with online search next to cover settings and individual card deletion without removing game files.",
                    "Adjusted desktop window ordering for Win+D and context-menu dismissal. The settings window stays visible when recognized screen-capture overlays appear.",
                    "Legacy organizer tiles use the smart storage box card feedback for radius, lift, outline and label, retaining existing organization behavior.",
                    "Folder preview stays expanded when the pointer leaves; outside click or focus loss retracts it."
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
