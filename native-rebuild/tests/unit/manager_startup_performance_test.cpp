#include "platform/windows/webview_page_window.h"
#include <windows.h>
#include <iostream>
#include <string>
#include "vendor/nlohmann/json.hpp"
using namespace lume::platform::windows;
int main(int argc,char** argv){
 if(argc==2&&std::string(argv[1])=="--fixture"){
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  WebViewPageWindow w;
  bool got=false,passed=false;const auto start=GetTickCount64();
  w.ConfigureApplicationCommands([&](std::wstring_view data){
    if(data.find(L"startup-timing")==std::wstring_view::npos)return;
    got=true;
    const auto size=WideCharToMultiByte(CP_UTF8,0,data.data(),static_cast<int>(data.size()),nullptr,0,nullptr,nullptr);
    std::string bytes(static_cast<std::size_t>(size),'\0');
    if(size>0)WideCharToMultiByte(CP_UTF8,0,data.data(),static_cast<int>(data.size()),bytes.data(),size,nullptr,nullptr);
    std::cout<<bytes<<'\n';
    const auto value=nlohmann::json::parse(bytes,nullptr,false);
    passed=value.is_object()&&value.value("origin",std::string{})=="https://ayu.localhost"&&
        value.value("parseGap",99999)<1500&&value.value("privateBoundary",false);
    w.RequestClose();
  });
  const auto result=w.Run(GetModuleHandleW(nullptr),[&](lume::ui::PageCommand command){
    if(command==lume::ui::PageCommand::Ready)std::cout<<"READY "<<GetTickCount64()-start<<'\n';
    return std::wstring{};
  },true,LR"JS(
  (async()=>{const nav=performance.getEntriesByType('navigation')[0];
    // The legacy origin was listed in the inherited connect-src policy.
    // Production must synthesize a local 404 rather than reach the network.
    let privateBoundary=false;
    try {
      const local=await fetch('/index.html',{cache:'no-store'});
      const refused=await fetch('https://lume-music.local/ayu-privacy-boundary-test',{cache:'no-store',credentials:'omit'});
      privateBoundary=local.ok&&refused.status===404;
    }catch{}
    chrome.webview.postMessage({scope:'startup-timing',origin:location.origin,privateBoundary,parseGap:nav?Math.round(nav.domInteractive-nav.responseEnd):99999,now:Math.round(performance.now()),
    nav:nav&&{domInteractive:Math.round(nav.domInteractive),domContentLoaded:Math.round(nav.domContentLoadedEventEnd),domComplete:Math.round(nav.domComplete),responseEnd:Math.round(nav.responseEnd),load:Math.round(nav.loadEventEnd)},
    marks:performance.getEntriesByType('mark').map(x=>[x.name,Math.round(x.startTime)]),
    resources:performance.getEntriesByType('resource').sort((a,b)=>b.duration-a.duration).slice(0,20).map(x=>[x.name.split('/').pop(),Math.round(x.startTime),Math.round(x.duration),x.transferSize])
    });})()
  )JS");
  return result||!got||!passed?1:0;
 }
 const auto name=L"AyuTiming-"+std::to_wstring(GetCurrentProcessId());
 const auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
 if(!desktop)return 1;
 wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);
 auto command=std::wstring(L"\"")+exe+L"\" --fixture",location=std::wstring(L"WinSta0\\")+name;
 STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.lpDesktop=location.data();startup.dwFlags=STARTF_USESTDHANDLES;
 startup.hStdInput=GetStdHandle(STD_INPUT_HANDLE);startup.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);startup.hStdError=GetStdHandle(STD_ERROR_HANDLE);
 PROCESS_INFORMATION child{};
 HANDLE job=CreateJobObjectW(nullptr,nullptr);JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};lim.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
 DWORD code=1;
 if(job&&SetInformationJobObject(job,JobObjectExtendedLimitInformation,&lim,sizeof(lim))&&CreateProcessW(exe,command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child)){
  if(AssignProcessToJobObject(job,child.hProcess)){ResumeThread(child.hThread);if(WaitForSingleObject(child.hProcess,30000)==WAIT_OBJECT_0)GetExitCodeProcess(child.hProcess,&code);}else TerminateProcess(child.hProcess,1);
  CloseHandle(child.hThread);CloseHandle(child.hProcess);
 }
 if(job)CloseHandle(job);CloseDesktop(desktop);return static_cast<int>(code);
}
