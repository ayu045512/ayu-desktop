#include "apps/shell/application_settings_session.h"
#include "vendor/nlohmann/json.hpp"
#include <atomic>
#include <cstdlib>
#include <iostream>
using namespace lume;
using namespace lume::application_settings;
using namespace lume::shell;
using J=nlohmann::json;
void Check(bool ok,const char* text){if(!ok){std::cerr<<"FAIL: "<<text<<"\n";std::exit(1);}}
struct File final:IPreferencesFile{
    Preferences p;
    explicit File(bool automatic){p.updateReminders=automatic;}
    FileRead Read() override{return {ReadStatus::Loaded,EncodePreferences(p)};}
    bool WriteAtomically(const std::string& bytes)override{auto d=DecodePreferences(bytes);if(!d.error.empty())return false;p=d.preferences;return true;}
};
struct Startup final:IStartupRegistration{
    bool Read(StartupEntry& value)override{value={};return true;}
    bool Write(const StartupEntry&)override{Check(false,"no real startup writes");return false;}
};
struct Transport final:IUpdateTransport{
    std::atomic<int> calls{0};bool offline=false;
    ManifestResponse Fetch(const Cancellation&) override{
        ++calls;if(offline)return {{},"update-offline"};
        const std::string tag="v1.0.0-preview.3",name="Ayu-Desktop-1.0.0-x64-Setup.exe",repo="https://github.com/ayu045512/ayu-desktop/releases/";
        auto release=J{{"draft",false},{"prerelease",true},{"tag_name",tag},{"html_url",repo+"tag/"+tag},
            {"assets",J::array({J{{"name",name},{"state","uploaded"},{"size",42},{"digest","sha256:"+std::string(64,'a')},{"browser_download_url",repo+"download/"+tag+"/"+name}}})}};
        return {J::array({release}).dump(),{}};
    }
};
struct Installer final:IUpdateInstaller{
    std::atomic<int> downloads{0},launches{0};bool fail=false;
    PreparedUpdate Download(const ManifestResult& r,const Cancellation&,const std::function<void(int)>& progress)override{
        ++downloads;Check(IsAyuReleaseAssetUrl(r.installer.url)&&r.installer.sha256.size()==64,"only validated Ayu descriptor reaches fake download");
        progress(32);progress(90);progress(100);
        return fail?PreparedUpdate{{},"update-checksum"}:PreparedUpdate{L"C:\\AyuFixture\\AyuSetup.exe",{}};
    }
    std::string Launch(const PreparedUpdate& p,const ManifestResult& r,const std::wstring&)override{
        ++launches;Check(p.path==L"C:\\AyuFixture\\AyuSetup.exe"&&r.installer.size==42,"only prepared artifact reaches explicitly confirmed launch");
        return {};
    }
};
template<class F>bool Pump(F done){
    const auto end=GetTickCount64()+5000;
    while(!done()){
        MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
        if(GetTickCount64()>=end)return false;Sleep(1);
    }return true;
}
void Test(bool automatic){
    auto updates=std::make_shared<Transport>();auto install=std::make_shared<Installer>();
    ApplicationSettingsOptions options;options.verification=true;
    options.testPorts.preferencesFile=std::make_shared<File>(automatic);options.testPorts.startup=std::make_shared<Startup>();
    options.testPorts.updates=updates;options.testPorts.installer=install;options.testPorts.githubReleaseProtocol=true;
    options.testPorts.executablePath=L"C:\\AyuFixture\\AyuShell.exe";
    ApplicationSettingsSession session(GetModuleHandleW(nullptr),options,{},[](const Preferences::PerformanceSettings&){return true;});
    Check(session.Restore()&&Pump([&]{return !session.HasWork();}),"restore preferences before update");
    const auto wait=[&]{return Pump([&]{return !session.HasWork();});};
    Check(session.RequestUpdateCheck(!automatic)&&wait(),"check for newer release");
    if(automatic){
        Check(install->downloads==1&&install->launches==0&&session.Update().status=="ready","automatic check downloads but never launches");
        Check(session.RequestUpdateCheck(false)&&wait()&&install->downloads==1&&session.Update().status=="ready","same release reuses verified cache");
        updates->offline=true;
        Check(session.RequestUpdateCheck(false)&&wait()&&session.Update().status=="ready"&&install->launches==0,"offline recheck preserves verified installer");
    }else{
        Check(install->downloads==0&&session.Update().status=="available","manual mode checks without automatic download");
        session.HandlePage({ui::ApplicationSettingsAction::InstallUpdate});
        Check(wait()&&install->launches==0,"install refused before verified download");
        install->fail=true;
        session.HandlePage({ui::ApplicationSettingsAction::DownloadUpdate});
        Check(wait()&&session.Update().status=="available"&&session.State().find(L"update-checksum")!=std::wstring::npos&&install->launches==0,"hash mismatch cannot launch");
        install->fail=false;session.HandlePage({ui::ApplicationSettingsAction::DownloadUpdate});
        Check(wait()&&session.Update().status=="ready"&&install->launches==0,"manual download requires later explicit install");
    }
    session.HandlePage({ui::ApplicationSettingsAction::InstallUpdate});
    Check(wait()&&session.Update().status=="installing"&&install->launches==1,"explicit ready install invokes one launch");
}
int main(){Test(true);Test(false);std::cout<<"PASS software-internal auto/manual update, retries, ready and confirmation\n";}
