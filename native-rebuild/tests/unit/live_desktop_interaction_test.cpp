// Explicit opt-in real-desktop regression. No real user's organizer data/files.
#include <windows.h>
#include <objbase.h>
#include <cstdio>
#include <filesystem>
#include <chrono>
#include <array>
#include <atomic>
#include <thread>
#include <set>
#include <fstream>
#include <mmsystem.h>
#include "platform/windows/organizer/organizer_view.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include <tlhelp32.h>
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/control_center/classic_tray.h"
#include "platform/windows/organizer/organizer_text.h"
#include "apps/shell/organizer_session.h"
#include "apps/shell/clock_session.h"
#include "apps/shell/dynamic_island_session.h"
#include "apps/shell/dock_session.h"
#include "apps/shell/taskbar_session.h"
#include "core/taskbar/edition_lock.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "platform/windows/lume_window_ids.h"
namespace {
using namespace lume;
using namespace lume::platform::windows;
using Steady=std::chrono::steady_clock;
void Pump(){MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}}
template<class F> bool Wait(F f,int ms){const auto end=Steady::now()+std::chrono::milliseconds(ms);do{Pump();if(f())return true;Sleep(1);}while(Steady::now()<end);return f();}
void Pause(int ms){Wait([]{return false;},ms);}
HWND OwnClass(const wchar_t* cls){HWND found=nullptr;for(HWND h=FindWindowExW(nullptr,nullptr,cls,nullptr);h;h=FindWindowExW(nullptr,h,cls,nullptr)){DWORD pid=0;GetWindowThreadProcessId(h,&pid);if(pid==GetCurrentProcessId()){found=h;break;}}return found;}
bool WinD(){INPUT in[4]{};for(auto& e:in)e.type=INPUT_KEYBOARD;in[0].ki.wVk=VK_LWIN;in[1].ki.wVk='D';in[2].ki.wVk='D';in[3].ki.wVk=VK_LWIN;in[2].ki.dwFlags=in[3].ki.dwFlags=KEYEVENTF_KEYUP;return SendInput(4,in,sizeof(INPUT))==4;}
LRESULT CALLBACK TestAppProc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_DESTROY){PostQuitMessage(0);return 0;}return DefWindowProcW(h,m,w,l);
}
int ExternalWindow(){
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=TestAppProc;wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);wc.lpszClassName=L"AyuLiveIndependentMaxWindow";RegisterClassW(&wc);
    auto h=CreateWindowExW(WS_EX_APPWINDOW,wc.lpszClassName,L"Ayu independent maximized test app",WS_OVERLAPPEDWINDOW,80,80,800,600,nullptr,nullptr,wc.hInstance,nullptr);
    if(!h)return 2;ShowWindow(h,SW_MAXIMIZE);SetForegroundWindow(h);
    MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}return 0;
}
bool Click(POINT p){if(!SetCursorPos(p.x,p.y))return false;INPUT in[2]{};in[0].type=in[1].type=INPUT_MOUSE;in[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;in[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;return SendInput(2,in,sizeof(INPUT))==2;}
}
int wmain(int argc,wchar_t** argv){
    if(argc==2&&!wcscmp(argv[1],L"--external-app"))return ExternalWindow();
    if((argc!=3&&argc!=4&&argc!=5)||wcscmp(argv[1],L"--live-desktop-interaction")||FindWindowW(lume::window_ids::TrayClass,nullptr)){std::puts("Explicit opt-in and clean installed-host exit required");return 2;}
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    const auto root=std::filesystem::temp_directory_path()/(L"AyuDesktopInteraction-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    if(!std::filesystem::create_directory(root)){CoUninitialize();return 2;}
    std::filesystem::create_directory(root/L"desktop");std::filesystem::create_directory(root/L"archive");
    const auto instance=GetModuleHandleW(nullptr);POINT oldMouse{};GetCursorPos(&oldMouse);
    const HWND oldFocus=GetForegroundWindow();
    MONITORINFO display{sizeof(display)};GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&display);
    wchar_t self[MAX_PATH]{};GetModuleFileNameW(nullptr,self,MAX_PATH);
    std::wstring command=L"\""+std::wstring(self)+L"\" --external-app";
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION child{};
    if(!CreateProcessW(self,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child)){CoUninitialize();return 2;}
    CloseHandle(child.hThread);
    HWND app=nullptr;Wait([&]{auto h=FindWindowW(L"AyuLiveIndependentMaxWindow",nullptr);DWORD pid=0;GetWindowThreadProcessId(h,&pid);if(pid==child.dwProcessId)app=h;return app!=nullptr;},5000);
    if(!app){TerminateProcess(child.hProcess,2);CloseHandle(child.hProcess);CoUninitialize();return 2;}
    unsigned fails=0;auto check=[&](bool ok,const char* text){std::printf("%s %s\n",ok?"PASS":"FAIL",text);std::fflush(stdout);if(!ok)++fails;return ok;};
    {
      desktop_level::Watcher watcher;watcher.Start(instance,false);
      auto initial=organizer::Defaults();
      auto* first=organizer::Find(initial,organizer::DefaultCollectionId);
      first->bounds=organizer::Bounds{display.rcMonitor.right-434,display.rcMonitor.top,434,574};
      first->transparent=true;first->locked=true;first->title="Desk";
      const std::string tabId="00000000-0000-4000-8000-000000000009";
      organizer::CreateCollection(initial,tabId,"Files");organizer::MergeGroup(initial,tabId,organizer::DefaultCollectionId);organizer::ActivateTab(initial,organizer::DefaultCollectionId,organizer::DefaultCollectionId);
      initial.archiveRoot=(root/L"archive").u8string();std::string encoded;
      if(!organizer::Encode(initial,encoded)){check(false,"encode isolated two-tab fixture");}
      {std::ofstream out(root/L"organizer.json",std::ios::binary);out<<encoded;}
      {std::ofstream sample(root/L"fixture-only.txt");sample<<"temporary fixture";}
      shell::OrganizerSession organizer(instance,(root/L"organizer.json").u8string(),{},[]{},nullptr,{},{},false,{(root/L"desktop").wstring()});
      organizer.Restore();organizer.SetArchiveDirectory((root/L"archive").wstring());organizer.HandlePage(ui::PageCommand::OrganizerEnable);
      organizer.AddPaths({(root/L"fixture-only.txt").u8string()});
      settings::ClockSettings clockPrefs{};clockPrefs.enabled=true;clockPrefs.style="simple";
      shell::ClockSession clock(instance,clockPrefs,[](const auto&){return true;},{},[]{});clock.Restore();
      shell::DynamicIslandSessionOptions islandOpts{};islandOpts.preferencesPath=(root/L"island.json").u8string();
      shell::DynamicIslandSession island(instance,islandOpts);island.Restore();island.HandlePage(ui::PageCommand::IslandEnable);
      shell::DockSessionOptions options{};options.preferencesPath=(root/L"dock.json").u8string();
      shell::DockSession dock(instance,options,{},[]{},[]{},[]{return false;});
      shell::TaskbarSession taskbar(instance,{(root/L"taskbar.json").u8string(),std::filesystem::path(argv[2]),root/L"cache",true},{});
      taskbar.WatchDock([&]{return dock.Running();},[&]{return dock.SyncTaskbarOwner();});
      taskbar.Restore();dock.Restore();dock.HandlePage(ui::PageCommand::DockNoMaterial);
      auto prefs=taskbar.Preferences();prefs.enabled=true;prefs.transparentTaskbar=true;prefs.autoHideTaskbar=false;prefs.hideBehavior=taskbar::HideBehavior::AutoHide;taskbar.Apply(prefs);
      dock.HandlePage(ui::PageCommand::DockEnable);
      taskbar::editionUnlocked=false;taskbar::maximizedTaskbarMode=taskbar::MaximizedTaskbarMode::Native;
      ShowWindow(app,SW_MAXIMIZE);SetActiveWindow(app);SetForegroundWindow(app);
      bool setup=check(app&&Wait([&]{return organizer.Running()&&clock.Running()&&island.Running()&&dock.Running()&&taskbar.Running()&&GetForegroundWindow()==app;},5000),"real organizer + clock + island + Dock + taskbar started");
      const HWND basket=organizer.Handle(),time=clock.Handle(),islandH=island.Handle(),icons=dock.Handle(),bar=OwnClass(window_ids::DockBarClass);
      const auto host=desktop_level::Host();
      auto desk=[&]{return desktop_level::IsDesktopForegroundWindow(GetForegroundWindow(),host);};
      auto passiveFocus=[&]{const auto fg=GetForegroundWindow();return !fg||desktop_level::IsDesktopForegroundWindow(fg,host);};
      auto visibleAbove=[&](HWND win){return win&&IsWindowVisible(win)&&desktop_level::Above(win,host);};
      if(setup&&check(host&&desktop_level::HostsDesktopIcons(host)&&basket&&time&&islandH&&icons&&bar,"exact real desktop and component HWNDs")){
        for(int i=0;i<11;++i){WinD();Pause(180);}
        if(!desk()){WinD();Pause(250);}
        check(Wait([&]{return desk()&&visibleAbove(basket)&&visibleAbove(time)&&visibleAbove(islandH)&&visibleAbove(icons);},2000),"repeated Win+D recovers resident desktop layer");
        RECT br{};GetWindowRect(basket,&br);
        auto layout=[&]{
          RECT r{};GetWindowRect(basket,&r);float factor=96.f/GetDpiForWindow(basket);
          OrganizerViewState view;auto active=organizer::ActiveTab(organizer.Snapshot(),organizer::DefaultCollectionId);
          if(!active)return OrganizerLayout{};
          auto tabs=organizer::Tabs(organizer.Snapshot(),organizer::DefaultCollectionId);
          for(auto tab:tabs){view.tabs.push_back(OrganizerWide(tab->title));if(tab->id==active->id)view.activeTab=view.tabs.size()-1;}
          view.filterGroups=active->filterGroups;
          return LayoutOrganizer((r.right-r.left)*factor,(r.bottom-r.top)*factor,*active,view);
        };
        auto screen=[&](WidgetRect r){RECT b{};GetWindowRect(basket,&b);float scale=GetDpiForWindow(basket)/96.f;
          return POINT{b.left+LONG((r.x+r.width/2)*scale),b.top+LONG((r.y+r.height/2)*scale)};};
        POINT empty{};bool emptyFound=false;
        for(auto y:{600,700,800,500})for(auto x:{1300,1200,1100,1400,650}){POINT p{x,y};if(GetAncestor(WindowFromPoint(p),GA_ROOT)==host&&!PtInRect(&br,p)){empty=p;emptyFound=true;break;}if(emptyFound)break;}
        if(check(emptyFound&&layout().tabs.size()>=2&&layout().filters.size()>=3,"two-tab basket and verified empty desktop location")){
          struct Metric {unsigned samples=0,covered=0;long long longest=0;};
          std::array<Metric,4> metrics{};std::array<HWND,4> parts{basket,time,islandH,icons};
          std::atomic_bool sampling{true};std::atomic_uint focusChanges{0};
          timeBeginPeriod(1);
          // External thread samples independently of UI message dispatch (the previous
          // regression missed cover intervals while the main thread was pumping).
          std::thread observer([&]{
            std::array<Steady::time_point,4> coveredAt{};
            while(sampling.load()){
              const auto now=Steady::now();const auto fg=GetForegroundWindow();
              if(fg&&!desktop_level::IsDesktopForegroundWindow(fg,host))++focusChanges;
              for(size_t i=0;i<parts.size();++i){
                auto& m=metrics[i];++m.samples;
                bool covered=!IsWindowVisible(parts[i])||desktop_level::Above(host,parts[i]);
                if(covered){++m.covered;if(coveredAt[i]==Steady::time_point{})coveredAt[i]=now;m.longest=std::max(m.longest,std::chrono::duration_cast<std::chrono::milliseconds>(now-coveredAt[i]).count());}
                else coveredAt[i]={};
              }Sleep(1);
            }
          });
          unsigned passive=0,desktopClicks=0;
          for(int i=0;i<24;++i){
            auto l=layout();POINT click=screen(i%3==0?l.tabs[(i/3)%2]:l.filters[(i%3)]);
            if(GetAncestor(WindowFromPoint(click),GA_ROOT)==basket&&Click(click)){
              Pause(i==0?4500:260);if(passiveFocus())++passive;
            }
            if(Click(empty)){Pause(280);if(desk())++desktopClicks;}
          }
          sampling=false;observer.join();timeEndPeriod(1);
          check(passive==24&&desktopClicks==24&&focusChanges==0,"24 real passive tab/category click and desktop pairs never steal desktop foreground");
          const char* names[]={"basket","clock","island","dock"};
          for(size_t i=0;i<parts.size();++i){std::printf("LAYER independent %s samples=%u covered=%u longest_ms=%lld\n",names[i],metrics[i].samples,metrics[i].covered,metrics[i].longest);
            check(metrics[i].samples>100&&metrics[i].covered==0&&visibleAbove(parts[i]),names[i]);}
          auto l=layout();
          if(check(l.fold.width>0&&Click(screen(l.fold)),"click real fold button")){
            Pause(350);check(passiveFocus()&&visibleAbove(basket),"fold does not acquire desktop focus");
            auto folded=layout();Click(screen(folded.fold));Pause(400);check(passiveFocus()&&visibleAbove(basket),"unfold does not acquire desktop focus");
          }
          l=layout();
          if(check(Click(screen(l.search)),"click real search button")){
            Pause(250);const auto editor=GetFocus();
            check(editor&&GetPropW(editor,L"LumeOrganizerEditor"),"search still obtains real keyboard focus");
            if(editor&&GetPropW(editor,L"LumeOrganizerEditor")){SendMessageW(editor,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"fixture"));check(GetWindowTextLengthW(editor)==7,"search editor accepts text");SendMessageW(editor,WM_KEYDOWN,VK_ESCAPE,0);}
            Pause(150);Click(empty);Pause(300);
          }
        }
        // Deleting a file after repeated Win+D on an already exposed desktop.
        // Confirm/cancel the real owned dialog; sample independently throughout
        // the modal Shell operation, not just after Pump returns.
        {
          const std::array<HWND,5> parts{basket,time,islandH,icons,bar};
          unsigned cancelled=0,recycled=0,progressForeground=0,covered=0,samples=0;
          long long longest=0;
          for(int round=0;round<5;++round){
            if(!desk()){WinD();Pause(300);}
            for(int key=0;key<8;++key){WinD();Pause(165);}
            if(!desk()){WinD();Pause(300);}
            if(!check(Wait([&]{return desk()&&visibleAbove(basket)&&visibleAbove(time)&&visibleAbove(islandH)&&visibleAbove(icons);},2000),"Win+D desktop is steady before delete"))break;
            const auto file=root/(L"delete-fixture-"+std::to_wstring(round)+L".txt");
            {std::ofstream out(file);out<<"recycle fixture only";}
            auto active=organizer::ActiveTab(organizer.Snapshot(),organizer::DefaultCollectionId);
            if(!active){check(false,"active recycle fixture collection");break;}
            const auto collectionId=active->id;
            if(!check(organizer.AddPaths(collectionId,{file.u8string()}),"add isolated temporary deletion file"))break;
            Pause(200);
            active=organizer::ActiveTab(organizer.Snapshot(),organizer::DefaultCollectionId);
            if(!active){check(false,"active recycle fixture collection after addition");break;}
            auto l=layout();if(!l.filters.empty()){Click(screen(l.filters.front()));Pause(100);l=layout();}bool selected=false;
            for(const auto& cell:l.cells){
              if(cell.index<active->items.size()&&active->items[cell.index].path==file.u8string()){
                selected=Click(screen(cell.bounds));break;
              }
            }
            if(!check(selected,"select actual temporary file in organizer"))break;
            Pause(120);
            std::atomic_bool sampling{true},answered{false};
            timeBeginPeriod(1);
            std::thread observer([&]{
              Steady::time_point since{};
              while(sampling){
                ++samples;bool bad=false;
                for(auto part:parts)if(!IsWindowVisible(part)||desktop_level::Above(host,part))bad=true;
                auto fg=GetForegroundWindow();wchar_t cls[64]{};GetClassNameW(fg,cls,64);
                if(!wcscmp(cls,L"OperationStatusWindow"))++progressForeground;
                auto now=Steady::now();
                if(bad){++covered;if(since==Steady::time_point{})since=now;longest=std::max(longest,std::chrono::duration_cast<std::chrono::milliseconds>(now-since).count());}
                else since={};
                if(!answered&&GetWindow(fg,GW_OWNER)==basket&&GetDlgItem(fg,round==0?IDCANCEL:IDOK)&&!wcscmp(cls,L"#32770")){
                  auto button=GetDlgItem(fg,round==0?IDCANCEL:IDOK);
                  RECT r{};GetWindowRect(button,&r);POINT pt{(r.left+r.right)/2,(r.top+r.bottom)/2};
                  if(WindowFromPoint(pt)==button){answered=Click(pt);}
                }
                Sleep(1);
              }
            });
            PostMessageW(basket,WM_COMMAND,LumeWidgetMenu::OrganizerDeleteIcon,0);
            bool done=Wait([&]{return answered.load()&&IsWindowEnabled(basket)&&(round==0||!std::filesystem::exists(file));},5000);
            Pause(700);sampling=false;observer.join();timeEndPeriod(1);
            if(round==0){if(done&&std::filesystem::exists(file))++cancelled;}
            else if(done&&!std::filesystem::exists(file))++recycled;
            // Test fixtures only, never touch the user's files.
            Click(empty);Pause(200);
          }
          std::printf("DELETE independent samples=%u covered=%u longest_ms=%lld progress_fg_samples=%u recycled=%u cancelled=%u\n",samples,covered,longest,progressForeground,recycled,cancelled);
          check(cancelled==1&&recycled==4,"real confirm recycles four isolated files and cancel preserves original");
          check(samples>100&&covered==0,"no desktop component covered during recycle confirmation/operation");
        }
        // Compact mode is retired at the public runtime boundary; old preference
        // 0 must normalize to native and Hidden remains available.
        taskbar::maximizedTaskbarMode=taskbar::NormalizePublicTaskbarMode(0);
        ShowWindowAsync(app,SW_MAXIMIZE);SetForegroundWindow(app);
        const auto nativeTray=FindWindowW(L"Shell_TrayWnd",nullptr);
        check(Wait([&]{return taskbar::dockOwner.load()==taskbar::DockOwner::Windows&&IsWindowVisible(nativeTray);},4000),"legacy compact setting resolves to native taskbar");
        unsigned nativeCycles=0;
        for(int i=0;i<8;++i){ShowWindowAsync(app,SW_RESTORE);SetForegroundWindow(app);Pause(200);ShowWindowAsync(app,SW_MAXIMIZE);SetForegroundWindow(app);
           if(Wait([&]{return taskbar::dockOwner.load()==taskbar::DockOwner::Windows&&IsWindowVisible(nativeTray);},2500))++nativeCycles;}
        check(nativeCycles==8,"8 native maximize transitions after compact removal");
        const auto ordinary=OrganizerUtf8(self);
        unsigned ordinaryCycles=0;
        for(int i=0;i<5;++i){
            SetForegroundWindow(app);
            if(!Wait([&]{return GetForegroundWindow()==app;},1000))break;
            if(!dock_sources::ActivatePinnedProgram(ordinary,ordinary,true)||!Wait([&]{return IsIconic(app);},2000))break;
            const auto start=Steady::now();
            if(!dock_sources::ActivatePinnedProgram(ordinary,ordinary,true)||
               !Wait([&]{return !IsIconic(app)&&GetForegroundWindow()==app;},2000))break;
            std::printf("ORDINARY wake %d ms=%lld\n",i+1,std::chrono::duration_cast<std::chrono::milliseconds>(Steady::now()-start).count());
            ++ordinaryCycles;Pause(120);
        }
        check(ordinaryCycles==5,"ordinary pinned application still minimizes and restores through one scan");
        taskbar::maximizedTaskbarMode=taskbar::MaximizedTaskbarMode::Hidden;
        ShowWindowAsync(app,SW_RESTORE);Pause(180);ShowWindowAsync(app,SW_MAXIMIZE);SetForegroundWindow(app);
        if(check(Wait([&]{RECT r{};GetWindowRect(nativeTray,&r);return taskbar::dockOwner.load()==taskbar::DockOwner::Dock&&(!IsWindowVisible(nativeTray)||r.top>=display.rcMonitor.bottom-2);},4000),"hidden mode suppresses native taskbar with large Dock resident behind app")){
          if(argc>=4){
            // User-approved, already running Weixin only; no login or messages.
            const std::wstring target=argv[3];
            auto exact=[&](DWORD pid){HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!process)return false;
              wchar_t path[32768]{};DWORD n=ARRAYSIZE(path);const bool yes=QueryFullProcessImageNameW(process,0,path,&n)&&!_wcsicmp(path,target.c_str());CloseHandle(process);return yes;};
            auto pids=[&]{std::set<DWORD> ids;HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
              if(snap==INVALID_HANDLE_VALUE)return ids;PROCESSENTRY32W e{sizeof(e)};
              for(BOOL ok=Process32FirstW(snap,&e);ok;ok=Process32NextW(snap,&e))if(!_wcsicmp(e.szExeFile,L"Weixin.exe")&&exact(e.th32ProcessID))ids.insert(e.th32ProcessID);
              CloseHandle(snap);return ids;};
            auto original=pids();
            struct Scan{decltype(exact)* match;HWND found=nullptr;unsigned count=0;} scan{&exact};
            EnumWindows([](HWND w,LPARAM p)->BOOL{
              auto& s=*reinterpret_cast<Scan*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);
              if(!(*s.match)(pid)||GetWindow(w,GW_OWNER)||!IsWindowEnabled(w))return TRUE;
              wchar_t cls[96]{},title[32]{};RECT r{};GetClassNameW(w,cls,96);GetWindowTextW(w,title,32);
              WINDOWPLACEMENT placement{sizeof(placement)};
              if(IsIconic(w)&&GetWindowPlacement(w,&placement))r=placement.rcNormalPosition;else GetWindowRect(w,&r);
              if(dock_sources::IsWeixinChatFrame(cls,title,r,GetDpiForWindow(w))){s.found=w;++s.count;}return TRUE;
            },reinterpret_cast<LPARAM>(&scan));
            if(check(!original.empty()&&scan.count==1&&scan.found,"existing real Weixin chat frame identified without reading chat content")){
              const HWND w=scan.found;const bool wasVisible=IsWindowVisible(w)!=FALSE,wasIconic=IsIconic(w)!=FALSE;
              const auto utf8=OrganizerUtf8(target);
              auto active=[&]{return IsWindowVisible(w)!=FALSE&&!IsIconic(w)&&dock_sources::OwnsForegroundWindow(w,GetForegroundWindow());};
              auto responsive=[&]{DWORD_PTR result=0;return SendMessageTimeoutW(w,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,150,&result)!=0&&!IsHungAppWindow(w);};
              if(!active()){
                dock_sources::ActivatePinnedProgram(utf8,utf8,false);
                check(Wait(active,2500),"initial app-owned wake before close-to-tray");
              }
              // Click the app's own native title-bar close control, which
              // Weixin uses to hide to its registered tray without exiting.
              if(active()){
                RECT frame{};GetWindowRect(w,&frame);const auto dpi=GetDpiForWindow(w);
                const POINT close{frame.right-MulDiv(29,dpi,96),frame.top+MulDiv(30,dpi,96)};
                if(GetAncestor(WindowFromPoint(close),GA_ROOT)==w)Click(close);
              }
              check(Wait([&]{return IsWindow(w)&&!IsWindowVisible(w);},2000),"Weixin closes to its own tray without exiting");
              SetForegroundWindow(app);Pause(100);
              const HWND tray=FindWindowW(L"Shell_TrayWnd",nullptr);
              RECT trayRect{};GetWindowRect(tray,&trayRect);
              check(tray&&(!IsWindowVisible(tray)||trayRect.top>=display.rcMonitor.bottom-2),"native taskbar hidden during independent Weixin test");
              using namespace control_center::classic;
              unsigned trayMatches=0,strict=0,hiddenVerified=0;
              for(const auto& item:Read())if(MessengerIcon(item.label)==1){
                ++trayMatches;const auto endpoint=ResolveEndpoint(item);
                if(endpoint&&ProcessMatchesMessenger(endpoint->pid,1))++strict;
                const auto hidden=ResolveEndpoint(item,w);
                if(hidden&&ProcessMatchesMessenger(hidden->pid,1))++hiddenVerified;
              }
              std::printf("HIDDEN tray matches=%u strict_endpoint=%u hidden_verified=%u\n",trayMatches,strict,hiddenVerified);
              check(hiddenVerified==1,"one exact verified Weixin callback even while native tray hidden");
              auto begin=Steady::now();
              check(dock_sources::ActivatePinnedProgram(utf8,utf8,false),"production pinned Weixin activation accepted");
              if(check(Wait(active,2500),"same real existing Weixin chat frame restores and receives focus")){
                std::printf("WEIXIN hidden wake ms=%lld responsive=%d\n",std::chrono::duration_cast<std::chrono::milliseconds>(Steady::now()-begin).count(),responsive());
                unsigned cycles=0;
                for(int i=0;i<5;++i){
                  dock_sources::ActivatePinnedProgram(utf8,utf8,true);
                  if(!Wait([&]{return IsIconic(w);},2500))break;
                  begin=Steady::now();
                  dock_sources::ActivatePinnedProgram(utf8,utf8,true);
                  if(!Wait(active,2500)||!responsive())break;
                  std::printf("WEIXIN cycle %d wake ms=%lld\n",i+1,std::chrono::duration_cast<std::chrono::milliseconds>(Steady::now()-begin).count());
                  ++cycles;Pause(180);
                }
                check(cycles==5,"five real Weixin minimize/wake cycles with responsive native window");
              }
              check(pids()==original,"no additional Weixin process created");
              if(!wasVisible)ShowWindowAsync(w,SW_HIDE);
              else if(wasIconic)ShowWindowAsync(w,SW_MINIMIZE);
              else if(!IsWindowVisible(w)||IsIconic(w))ShowWindowAsync(w,SW_RESTORE);
              SetForegroundWindow(app);Pause(100);
            }
          }
          if(argc==5){
            // Run independently on the same real desktop with the native
            // taskbar suppressed. No existing app is launched by this probe.
            const auto test=(std::filesystem::path(self).parent_path()/L"lume-dock-interaction-test.exe").wstring();
            std::wstring cmd=L"\""+test+L"\" --live-messenger-cycle \""+std::wstring(argv[4])+L"\"";
            STARTUPINFOW start{sizeof(start)};PROCESS_INFORMATION proc{};
            if(check(CreateProcessW(test.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&start,&proc)!=FALSE,
                 "start approved QQ probe while native taskbar hidden")){
                CloseHandle(proc.hThread);
                if(check(Wait([&]{return WaitForSingleObject(proc.hProcess,0)==WAIT_OBJECT_0;},20000),"QQ probe completes")){
                    DWORD result=1;GetExitCodeProcess(proc.hProcess,&result);
                    check(result==0,"real QQ hidden-taskbar wake and five same-window cycles");
                }else TerminateProcess(proc.hProcess,1);
                CloseHandle(proc.hProcess);
            }
          }
        }
      }
      dock.Shutdown();organizer.Shutdown();clock.Shutdown();island.Shutdown();
      check(taskbar.Shutdown(),"native taskbar restored after fixture");
      watcher.Stop();
    }
    if(app)PostMessageW(app,WM_CLOSE,0,0);
    if(WaitForSingleObject(child.hProcess,2500)==WAIT_TIMEOUT)TerminateProcess(child.hProcess,0);
    CloseHandle(child.hProcess);if(oldFocus&&IsWindow(oldFocus))SetForegroundWindow(oldFocus);SetCursorPos(oldMouse.x,oldMouse.y);CoUninitialize();
    std::printf("LIVE DESKTOP INTERACTION %s failures=%u\n",fails?"FAIL":"PASS",fails);return fails?1:0;
}



