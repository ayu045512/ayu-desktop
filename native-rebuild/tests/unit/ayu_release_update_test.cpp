#include "core/application_settings/application_settings.h"
#include "vendor/nlohmann/json.hpp"
#include <cstdlib>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <cstring>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "platform/windows/application_settings/application_settings_ports.h"
using namespace lume::application_settings;
using J=nlohmann::json;
static void Check(bool ok,const char* reason){if(!ok){std::cerr<<"FAIL: "<<reason<<"\n";std::exit(1);}}
static J Release(std::string tag,bool pre=true){
    const auto suffix=tag.find("-preview.");
    const auto base=tag.substr(1,suffix==std::string::npos?suffix:suffix-1);
    const auto name="Ayu-Desktop-"+base+"-x64-Setup.exe";
    std::string repo="https://github.com/ayu045512/ayu-desktop/releases/";
    return J{{"draft",false},{"prerelease",pre},{"tag_name",tag},{"html_url",repo+"tag/"+tag},
      {"assets",J::array({J{{"name",name},{"state","uploaded"},{"size",25718272},{"digest","sha256:"+std::string(64,'a')},{"browser_download_url",repo+"download/"+tag+"/"+name}}})}};
}
static void CacheTest(bool live){
    namespace fs=std::filesystem;
    namespace ports=lume::platform::windows;
    const auto base=fs::temp_directory_path()/("AyuCacheFixture-"+std::to_string(GetCurrentProcessId()));
    Check(fs::create_directory(base),"unique temporary cache fixture");
    SetEnvironmentVariableW(L"TMP",base.c_str());SetEnvironmentVariableW(L"TEMP",base.c_str());
    const auto known=base/L"AyuUpdate-11111111111111111111111111111111";
    const auto unknown=base/L"AyuUpdate-22222222222222222222222222222222";
    Check(fs::create_directory(known)&&fs::create_directory(unknown),"create marked fixtures");
    {std::ofstream(known/L".ayu-update-cache")<<"Ayu Desktop update cache v1";
     std::ofstream(known/L"AyuSetup.exe")<<"simulated completed installer";
     std::ofstream(unknown/L".ayu-update-cache")<<"Ayu Desktop update cache v1";
     std::ofstream(unknown/L"unrelated.txt")<<"preserve";}
    auto installer=ports::CreateApplicationUpdateInstaller(false);
    Check(!fs::exists(known)&&fs::exists(unknown/L"unrelated.txt"),"startup clears only recognized cache, leaves unrelated files");
    if(live){
        Cancellation cancel;
        auto transport=ports::CreateApplicationUpdateTransport(false);
        auto response=transport->Fetch(cancel);
        if(!response.error.empty())std::cerr<<"live metadata: "<<response.error<<"\n";
        Check(response.error.empty(),"live GitHub metadata");
        auto release=EvaluateGitHubReleases(response.body,"0.0.0.0");
        Check(release.update.status=="available"&&IsAyuReleaseAssetUrl(release.installer.url),"published official release contains verified metadata");
        auto downloaded=installer->Download(release,cancel,[](int pct){if(pct%20==0)std::cout<<pct<<"% "<<std::flush;});
        if(!downloaded.error.empty())std::cerr<<" live download: "<<downloaded.error<<"\n";
        Check(downloaded.error.empty()&&!downloaded.path.empty(),"live official release downloaded without executing");
        Check(ports::VerifyApplicationUpdateFile(downloaded.path,release),"real download SHA256 and size match GitHub");
        std::ifstream zone(fs::path(downloaded.path+L":Zone.Identifier"),std::ios::binary);
        std::string marked((std::istreambuf_iterator<char>(zone)),std::istreambuf_iterator<char>());
        Check(marked.find("ZoneId=3")!=std::string::npos,"download preserves Windows internet security zone");
        zone.close();const auto saved=fs::path(downloaded.path);
        installer.reset();Check(!fs::exists(saved),"downloaded cache removed when no installer was started");
        std::cout<<"\nPASS live official metadata and SHA256 download, without executing EXE\n";
    }else installer.reset();
    fs::remove(unknown/L"unrelated.txt");fs::remove(unknown/L".ayu-update-cache");fs::remove(unknown);fs::remove(base);
}
int main(int argc,char** argv){
    if(argc==2&&std::strcmp(argv[1],"--live")==0){CacheTest(true);return 0;}
    CacheTest(false);
    Check(std::string(CurrentVersion)=="1.0.2"&&std::string(CurrentRelease)=="1.0.2.1","candidate release identity");
    Check(EvaluateGitHubReleases(J::array({Release("v1.0.0-preview.2"),Release("v1.0.0",false),Release("v1.0.1-preview.1"),Release("v1.0.1-preview.2"),Release("v1.0.1-preview.3"),Release("v1.0.1-preview.4"),Release("v1.0.1-preview.5"),Release("v1.0.1-preview.6"),Release("v1.0.2-preview.1")}).dump()).update.status=="current","prior public builds and identical candidate are not offered as updates");
    Check(EvaluateGitHubReleases(J::array({Release("v1.0.2-preview.1"),Release("v1.0.1-preview.6")}).dump(),"1.0.1.6").update.version=="1.0.2.1","preview.6 discovers 1.0.2 preview.1");
    auto newer=Release("v1.0.2-preview.2");
    auto result=EvaluateGitHubReleases(J::array({newer,Release("v1.0.1-preview.2"),Release("v1.0.0",false)}).dump());
    Check(result.update.status=="available"&&result.update.version=="1.0.2.2"&&result.installer.sha256==std::string(64,'a')&&result.installer.size==25718272&&IsAyuReleaseAssetUrl(result.installer.url),"validated new build with SHA256 and exact bounded size");
    Check(EvaluateGitHubReleases(J::array({Release("v1.0.2",false)}).dump()).update.status=="available","stable supersedes preview");
    auto draft=newer;draft["draft"]=true;
    Check(EvaluateGitHubReleases(J::array({draft}).dump()).update.status=="current","draft ignored");
    auto bad=newer;bad["html_url"]="https://example.com/";Check(EvaluateGitHubReleases(J::array({bad}).dump()).update.status=="current","foreign page refused");
    bad=newer;bad["assets"][0]["browser_download_url"]="https://example.com/evil.exe";Check(EvaluateGitHubReleases(J::array({bad}).dump()).update.status=="current","foreign asset refused");
    bad=newer;bad["assets"][0]["size"]=true;Check(EvaluateGitHubReleases(J::array({bad}).dump()).update.status=="current","invalid size");
    bad=newer;bad["assets"].push_back(bad["assets"][0]);Check(EvaluateGitHubReleases(J::array({bad}).dump()).update.status=="current","ambiguous asset refused");
    bad=newer;bad["assets"][0]["digest"]="sha256:bad";Check(EvaluateGitHubReleases(J::array({bad}).dump()).update.status!="available","reject malformed digest");
    bad=newer;bad["assets"][0].erase("digest");Check(EvaluateGitHubReleases(J::array({bad}).dump()).update.status!="available","missing digest never downloads");
    Check(IsAyuReleaseRedirectUrl("https://release-assets.githubusercontent.com/github-production-release-asset/123?x=y"),"GitHub CDN redirect");
    Check(IsAyuReleaseRedirectUrl("https://objects.githubusercontent.com/github-production-release-asset-2e65be/123?x=y"),"GitHub object CDN redirect");
    for(const auto* badUrl:{"https://release-assets.githubusercontent.com.evil.test/github-production-release-asset/1","http://release-assets.githubusercontent.com/github-production-release-asset/1","https://evil.test/asset.exe","https://release-assets.githubusercontent.com/other","https://release-assets.githubusercontent.com/github-production-release-asset/1#fragment"})
        Check(!IsAyuReleaseRedirectUrl(badUrl),"reject arbitrary redirect");
    Check(!IsAyuReleaseAssetUrl("https://github.com/another/repo/releases/download/v1.0.0/Ayu-Desktop-1.0.0-x64-Setup.exe"),"never downloads from another repository");
    Check(EvaluateGitHubReleases("[]").update.status=="current","empty release list");
    Check(EvaluateGitHubReleases("{}").update.status=="error","wrong envelope");
    Check(EvaluateGitHubReleases(std::string(1048577,' ')).update.status=="error","bounded response");
    Check(EvaluateGitHubReleases(R"([{"draft":false,"draft":true}])").update.status=="error","duplicate key refusal");
    std::cout<<"GitHub release checks passed\n";
}
