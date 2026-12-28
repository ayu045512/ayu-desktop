#include "apps/shell/whats_new_session.h"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

using lume::shell::WhatsNewSession;
namespace {
void Check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
struct Files final:lume::settings::IFileStore {
    std::map<std::string,std::string> values;
    bool failWrite=false,failRename=false;
    unsigned writes=0;
    bool Read(const std::string& key,std::string& out)const override {
        const auto found=values.find(key);if(found==values.end())return false;out=found->second;return true;
    }
    bool Exists(const std::string& key)const override{return values.count(key)!=0;}
    bool Write(const std::string& key,const std::string& data)override{++writes;if(failWrite)return false;values[key]=data;return true;}
    bool Rename(const std::string& from,const std::string& to)override{
        if(failRename||!Exists(from))return false;values[to]=values[from];values.erase(from);return true;
    }
    bool Remove(const std::string& key)override{return values.erase(key)!=0;}
};
constexpr auto path="whats-new.json";
void Memory(){
    Files fresh;
    WhatsNewSession first(path,false,&fresh,"1.0.1.2");
    Check(!first.Pending()&&fresh.Exists(path),"clean installation remembers its release without showing popup");
    const auto writes=fresh.writes;
    WhatsNewSession restart(path,true,&fresh,"1.0.1.2");
    Check(!restart.Pending()&&fresh.writes==writes,"same release across clean restart stays quiet");
    Files legacy;
    WhatsNewSession upgrade(path,true,&legacy,"1.0.1.2");
    const auto note=upgrade.Pending();
    Check(note&&upgrade.Pending()==note&&!legacy.Exists(path),"legacy upgrade allows current notes until acknowledged");
    std::string encoded;encoded.reserve(note->size());
    for(const auto ch:*note){Check(ch<=0x7f,"wire is ASCII");encoded+=static_cast<char>(ch);}
    const auto json=nlohmann::json::parse(encoded);
    Check(json["type"]=="whats-new-state"&&json["release"]=="1.0.1.2"&&json["displayVersion"]=="1.0.1"&&
        json["bullets"]["en"].size()==10&&json["bullets"]["zh-CN"].size()==10&&json["bullets"]["zh-TW"].size()==10,
        "message contains fixed localized notes and exact version identity");
    Check(!upgrade.Acknowledge("1.0.1.1")&&!upgrade.Acknowledge("1.0.1.3")&&upgrade.Pending(),
        "mismatched or stale ack never suppresses this release");
    Check(upgrade.Acknowledge("1.0.1.2")&&!upgrade.Pending()&&legacy.Exists(path)&&!legacy.Exists("whats-new.json.tmp"),
        "correct dismissal atomically records seen release");
    const auto seenWrites=legacy.writes;
    Check(upgrade.Acknowledge("1.0.1.2")&&legacy.writes==seenWrites,"duplicate dismissal never rewrites receipt");
    WhatsNewSession repeated(path,true,&legacy,"1.0.1.2");
    Check(!repeated.Pending(),"same release never repeats after restarting manager");
    const auto saved=legacy.values[path];
    WhatsNewSession rollback(path,true,&legacy,"1.0.1.1");
    Check(!rollback.Pending()&&legacy.values[path]==saved,"rollback cannot erase a newer acknowledgment");
    WhatsNewSession newer(path,true,&legacy,"1.0.1.3");
    Check(newer.Pending().has_value(),"next internal candidate is eligible to show once");
    legacy.failRename=true;
    Check(!newer.Acknowledge("1.0.1.3")&&!newer.Pending()&&legacy.values[path]==saved&&!legacy.Exists("whats-new.json.tmp"),
        "storage failure preserves prior receipt, clears temporary, and never repeats in this process");
    legacy.failRename=false;
    Check(newer.Acknowledge("1.0.1.3"),"a later repeated ack may retry failed persistence safely");
    WhatsNewSession after(path,true,&legacy,"1.0.1.3");
    Check(!after.Pending(),"retry persisted exact new receipt");
    legacy.values[path]=std::string(1024,'x');
    WhatsNewSession corrupt(path,true,&legacy,"1.0.1.3");
    Check(corrupt.Pending().has_value(),"malformed/oversize legacy marker permits one notice");
    Check(corrupt.Acknowledge("1.0.1.3"),"corrupt receipt is safely replaced");
    WhatsNewSession invalid(path,true,&legacy,"01.0.1.2");
    Check(!invalid.Pending()&&!invalid.Acknowledge("01.0.1.2"),"noncanonical release identity refused");
}
void CurrentCandidate(){
    // Real default release from application_settings, not a hand-supplied
    // fake version: users upgrading 1.0.1-preview.6 see 1.0.2-preview.1 exactly once.
    Check(std::string(lume::application_settings::CurrentRelease)=="1.0.2.1","current candidate identity");
    Files installed;
    installed.values[path]=R"({"version":1,"seen":"1.0.1.6"})";
    WhatsNewSession upgraded(path,true,&installed);
    const auto note=upgraded.Pending();
    Check(note.has_value(),"prior candidate upgrades to 1.0.2 with one notice");
    std::string wire;wire.reserve(note->size());
    for(const auto ch:*note){Check(ch<=0x7f,"current message wire is ASCII");wire+=static_cast<char>(ch);}
    const auto json=nlohmann::json::parse(wire);
    Check(json["release"]=="1.0.2.1"&&json["displayVersion"]=="1.0.2"&&json["bullets"]["en"].size()==10,
        "notice identifies 1.0.2 candidate while retaining public display version");
    Check(json["bullets"]["zh-CN"].size()==10&&json["bullets"]["zh-TW"].size()==10&&
        json["bullets"]["en"][3].get<std::string>().find("smaller foreground windows")!=std::string::npos&&
        json["bullets"]["en"][4].get<std::string>().find("Alt")!=std::string::npos&&
        json["bullets"]["en"][5].get<std::string>().find("external games")!=std::string::npos&&
        json["bullets"]["en"][7].get<std::string>().find("without opening settings")!=std::string::npos&&
        json["bullets"]["en"][8].get<std::string>().find("usage guide")!=std::string::npos,
        "all latest fixes and expanded guide are present in the localized update notice");
    Check(!upgraded.Acknowledge("1.0.1.6")&&upgraded.Pending().has_value(),"old receipt cannot acknowledge current notes");
    Check(upgraded.Acknowledge("1.0.2.1")&&!upgraded.Pending(),"current dismissal stores only the new receipt");
    const auto saved=installed.values[path];
    Check(nlohmann::json::parse(saved)["seen"]=="1.0.2.1","exact current receipt");
    WhatsNewSession nextStart(path,true,&installed);
    Check(!nextStart.Pending(),"1.0.2 candidate stays quiet on later manager restarts");
    WhatsNewSession previous(path,true,&installed,"1.0.1.6");
    Check(!previous.Pending()&&installed.values[path]==saved,"cross-version rollback preserves new receipt");
    Files fresh;
    WhatsNewSession first(path,false,&fresh);
    Check(!first.Pending()&&nlohmann::json::parse(fresh.values[path])["seen"]=="1.0.2.1",
        "clean install records actual current candidate without a notice");
}
void Disk(const std::filesystem::path& directory){
    const auto marker=(directory/L"whats-new-probe.json");
    Check(!std::filesystem::exists(marker),"isolated disk fixture only");
    const auto key=marker.u8string();
    {WhatsNewSession upgrade(key,true,nullptr,"1.0.1.6");
     Check(upgrade.Pending().has_value()&&upgrade.Acknowledge("1.0.1.6"),"real local file acknowledgment");}
    {WhatsNewSession restart(key,true,nullptr,"1.0.1.6");
     Check(!restart.Pending(),"real local file remembers across object lifetimes");}
    {WhatsNewSession upgrade(key,true);
     Check(upgrade.Pending().has_value()&&upgrade.Acknowledge("1.0.2.1"),"real prior receipt upgrades to actual 1.0.2 candidate");}
    {WhatsNewSession restarted(key,true);
     Check(!restarted.Pending(),"current real receipt stays quiet after restart");}
    {WhatsNewSession rolledBack(key,true,nullptr,"1.0.1.6");
     Check(!rolledBack.Pending(),"real previous candidate cannot overwrite newer receipt");}
    Check(std::filesystem::is_regular_file(marker)&&!std::filesystem::exists(directory/L"whats-new-probe.json.tmp"),
        "durable marker exists and no staging file remains");
    Check(std::filesystem::remove(marker),"remove only test-owned marker file");
}
}
int main(int argc,char** argv){
    try{
        Memory();
        CurrentCandidate();
        if(argc==2)Disk(std::filesystem::u8path(argv[1]));
        std::cout<<"PASS what's new once-per-release, upgraded/fresh profile, rollback, duplicate acknowledgment and storage failure\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
