#include "apps/shell/canvas_renderer_client.h"
#include "apps/shell/canvas_mounted_menu_policy.h"
#include "apps/shell/legacy_visual_client.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/material/glass_scope.h"
#include "platform/windows/widget_ui/widget_layer_order.h"
#include "platform/windows/widget_ui/widget_snap_controller.h"
#include <windowsx.h>
#include "apps/shell/canvas_widgets.h"
#include "apps/shell/glass_settings_session.h"
#include "core/ui/page_bridge.h"
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <iterator>
#include <memory>
using namespace lume::shell;
using namespace lume::shell::canvas_renderer;
namespace fs=std::filesystem;
namespace {
void Check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
void Text(const fs::path& file,const std::string& data){std::ofstream f(file,std::ios::binary);f<<data;Check(static_cast<bool>(f),"fixture write");}
std::string Read(const fs::path& file){std::ifstream f(file,std::ios::binary);Check(static_cast<bool>(f),"fixture read");return {std::istreambuf_iterator<char>(f),{}};}
struct Temp{
 fs::path root,parent;
 Temp(){wchar_t tmp[32768]{};const auto n=GetTempPathW(32768,tmp);Check(n>0&&n<32768,"temp root");parent=fs::weakly_canonical(tmp);
   root=parent/(L"AyuCanvasTransport-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));Check(fs::create_directory(root),"create own temp");}
 ~Temp(){std::error_code ec;const auto absolute=fs::weakly_canonical(root,ec);if(!ec&&absolute.parent_path()==parent&&absolute.filename().wstring().rfind(L"AyuCanvasTransport-",0)==0)fs::remove_all(absolute,ec);}
};
constexpr wchar_t HostClass[]=L"AyuCanvasTransportFixtureHost",IconClass[]=L"AyuCanvasTransportFixtureIcon";
std::wstring DeskName(HDESK desk){wchar_t n[256]{};DWORD count=0;return desk&&GetUserObjectInformationW(desk,UOI_NAME,n,sizeof n,&count)?n:L"";}
struct Desktop {
 HDESK original=nullptr,desk=nullptr;std::wstring name,fullName;HWND host=nullptr,icon=nullptr;
 Desktop(){
   original=GetThreadDesktop(GetCurrentThreadId());name=L"AyuCanvasTransportFixture-"+std::to_wstring(GetCurrentProcessId());
   desk=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);Check(desk&&SetThreadDesktop(desk),"attach new private test desktop");
   HDESK input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);const auto in=DeskName(input);if(input)CloseDesktop(input);
   Check(DeskName(GetThreadDesktop(GetCurrentThreadId()))==name&&in!=name,"not interactive desktop");
   wchar_t station[128]{};DWORD length=0;Check(GetUserObjectInformationW(GetProcessWindowStation(),UOI_NAME,station,sizeof station,&length)!=FALSE,"private station");
   fullName=std::wstring(station)+L"\\"+name;
   WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=HostClass;Check(RegisterClassW(&wc)!=0,"register own host");wc.lpszClassName=IconClass;Check(RegisterClassW(&wc)!=0,"register own icon");
   Create();
 }
 void Create(){
   host=CreateWindowExW(WS_EX_NOACTIVATE,HostClass,L"",WS_POPUP|WS_VISIBLE|WS_CLIPCHILDREN,20,20,1750,930,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
   icon=CreateWindowExW(0,IconClass,L"",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,0,0,1750,930,host,nullptr,GetModuleHandleW(nullptr),nullptr);
   Check(host&&icon,"create verified private host");
 }
 void Destroy(){if(host)DestroyWindow(host);host=icon=nullptr;}
 ~Desktop(){Destroy();UnregisterClassW(IconClass,GetModuleHandleW(nullptr));UnregisterClassW(HostClass,GetModuleHandleW(nullptr));SetThreadDesktop(original);if(desk)CloseDesktop(desk);}
 std::vector<HWND> Children(DWORD pid)const{
   std::vector<HWND> result;for(HWND h=GetWindow(host,GW_CHILD);h;h=GetWindow(h,GW_HWNDNEXT)){
    DWORD p=0;GetWindowThreadProcessId(h,&p);if(p==pid)result.push_back(h);
   }return result;
 }
};
Json Send(Client& client,Json action,const std::function<void(Json)>& event){
 const auto kind=action.value("kind",std::string{});const auto id=client.Send(std::move(action));Check(id.has_value(),"queue renderer command");
 const auto end=GetTickCount64()+6000;std::optional<Json> reply;
 // The private fake Explorer is deliberately owned by this test thread, so
 // service its own parent notifications while the real child renderer mounts.
 do{
   MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}
   for(auto& packet:client.Poll()){if(packet.value("type",std::string{})=="reply"&&packet.value("id",0u)==*id)reply=std::move(packet);else event(std::move(packet));}
   if(reply||!client.Alive())break;Sleep(5);
 }while(GetTickCount64()<end);
 if(!reply)std::cerr<<"RENDER_TIMEOUT "<<kind<<" id="<<*id<<" alive="<<client.Alive()<<"\n";
 Check(reply.has_value(),"timely renderer reply");
 if(!reply->value("ok",false))std::cerr<<"RENDER_REPLY "<<kind<<" "<<reply->dump()<<"\n";
 Check(reply->value("ok",false),"renderer command success");return *reply;
}
}
// Exercise the real Client job lifecycle using a private, harmless renderer
// stand-in that launches the same test binary as a simulated external game.
// A retained process handle proves survival without touching user processes.
int RendererJobFixture(wchar_t** args){
    Handle mapping(ParseHandle(args[1])),stop(ParseHandle(args[3]));
    if(!mapping||!stop)return 2;
    auto* channel=static_cast<Channel*>(MapViewOfFile(mapping.h,FILE_MAP_ALL_ACCESS,0,0,sizeof(Channel)));
    if(!channel)return 3;
    wchar_t exe[32768]{};if(!GetModuleFileNameW(nullptr,exe,32768))return 4;
    STARTUPINFOW si{};si.cb=sizeof si;PROCESS_INFORMATION pi{};
    std::wstring cmd=L"\""+std::wstring(exe)+L"\" --ayu-isolated-external-app";
    if(!CreateProcessW(exe,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))return 5;
    Handle external(pi.hProcess),thread(pi.hThread);
    // Game cards use the Windows ShellExecute path rather than CreateProcess;
    // verify both with the same private, hidden, time-limited fixture image.
    const auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    SHELLEXECUTEINFOW shell{};shell.cbSize=sizeof shell;
    shell.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI|SEE_MASK_NOASYNC;
    shell.lpVerb=L"open";shell.lpFile=exe;shell.lpParameters=L"--ayu-isolated-external-app";shell.nShow=SW_HIDE;
    const bool opened=ShellExecuteExW(&shell)!=FALSE;
    if(SUCCEEDED(com))CoUninitialize();
    Handle shellExternal(shell.hProcess);
    if(!opened||!shellExternal||!channel->events.Push(Json{{"type","externalApp"},{"pid",pi.dwProcessId},{"shellPid",GetProcessId(shellExternal.h)}}.dump())){
        TerminateProcess(external.h,1);
        if(shellExternal)TerminateProcess(shellExternal.h,1);
        return 6;
    }
    // Client::Stop signals this event for the normal close; an abrupt exit
    // is tested separately by terminating only this verified test process.
    WaitForSingleObject(stop.h,20000);
    UnmapViewOfFile(channel);
    return 0;
}
void CheckExternalAppSurvives(const fs::path& exe,const std::wstring& desktop,bool crash){
    Client fixture;Check(fixture.Start(exe,desktop),"start isolated job fixture through production Client");
    Handle renderer(OpenProcess(PROCESS_TERMINATE|SYNCHRONIZE,FALSE,fixture.Pid()));
    Check(static_cast<bool>(renderer),"retain fixture renderer handle");
    DWORD child=0,shellChild=0;const auto deadline=GetTickCount64()+5000;
    while(!child&&fixture.Alive()&&GetTickCount64()<deadline){
        for(const auto& packet:fixture.Poll())if(packet.value("type",std::string{})=="externalApp"){
            child=packet.value("pid",0u);shellChild=packet.value("shellPid",0u);
        }
        Sleep(5);
    }
    Check(child!=0&&shellChild!=0&&child!=shellChild,"fixture launched separate external programs");
    Handle external(OpenProcess(PROCESS_TERMINATE|SYNCHRONIZE,FALSE,child)),shellExternal(OpenProcess(PROCESS_TERMINATE|SYNCHRONIZE,FALSE,shellChild));
    Check(static_cast<bool>(external)&&static_cast<bool>(shellExternal),"retain both external program handles");
    if(crash){Check(TerminateProcess(renderer.h,99)!=FALSE,"terminate only fixture renderer");WaitForSingleObject(renderer.h,1000);}
    fixture.Stop();
    const bool rendererStopped=WaitForSingleObject(renderer.h,1000)==WAIT_OBJECT_0;
    const auto checkAndClean=[](HANDLE process){
        const bool survived=WaitForSingleObject(process,100)==WAIT_TIMEOUT;
        if(survived){TerminateProcess(process,0);WaitForSingleObject(process,1000);}
        return survived;
    };
    const bool externalSurvived=checkAndClean(external.h);
    const bool shellSurvived=checkAndClean(shellExternal.h);
    Check(rendererStopped,"renderer is still cleaned up on shutdown/crash");
    Check(externalSurvived&&shellSurvived,"direct and ShellExecute game processes survive renderer shutdown/crash");
}
int main(){
 int argc=0;auto* args=CommandLineToArgvW(GetCommandLineW(),&argc);
 if(!args)return 2;
 if(argc==2&&wcscmp(args[1],L"--ayu-isolated-external-app")==0){LocalFree(args);Sleep(15000);return 0;}
 if(argc==5){const auto code=RendererJobFixture(args);LocalFree(args);return code;}
 LocalFree(args);
 try{
  Temp temp;Desktop desktop;
  wchar_t fixtureExe[32768]{};Check(GetModuleFileNameW(nullptr,fixtureExe,32768)>0,"resolve job fixture image");
  CheckExternalAppSurvives(fixtureExe,desktop.fullName,false);
  CheckExternalAppSurvives(fixtureExe,desktop.fullName,true);
  std::cout<<"PASS external launched applications survive normal renderer stop and unexpected exit\n";
  const auto profile=(temp.root/L"application-settings.json").u8string();
  Text(temp.root/L"canvasRing.json.apps",R"({"version":1,"apps":["","","","","","","",""]})");
  Text(temp.root/L"canvasSystem.json.system-slots",R"(["recycle","bluetooth","wifi"])");
  Text(temp.root/L"canvasSteam.json.games",R"({"version":2,"automatic":false,"folders":[]})");
  Text(temp.root/L"canvasContainer.json.container",R"({"version":1,"name":"Test","folder":"","layout":"grid"})");
  const auto cover=R"({"version":2,"automatic":false,"folders":[],"selectedId":"","customCover":"","aliases":{}})";
  for(unsigned i=0;i<16;++i)Text(temp.root/(i?L"canvasGameCover.instance-"+std::to_wstring(i)+L".json.gamecover":L"canvasGameCover.json.gamecover"),cover);
  // Test channel full/empty/wrap and size checks without a process.
  auto q=std::make_unique<Queue<3,32>>();std::memset(q.get(),0,sizeof(*q));std::string v;
  Check(q->Push("one")&&q->Push("two")&&!q->Push("full"),"bounded queue backpressure");
  Check(q->Pop(v)==Queue<3,32>::PopResult::Value&&v=="one"&&q->Push("three"),"queue wrap");
  Check(q->Pop(v)==Queue<3,32>::PopResult::Value&&v=="two"&&q->Pop(v)==Queue<3,32>::PopResult::Value&&v=="three"&&q->Pop(v)==Queue<3,32>::PopResult::Empty&&!q->Push(std::string(33,'x')),"queue order and bounds");
  GlassSettingsSession glasses("");auto appearance=glasses.CanvasRendererSnapshot();
  Check(!appearance.empty()&&GlassSettingsSession::ApplyCanvasRendererSnapshot(appearance)&&!GlassSettingsSession::ApplyCanvasRendererSnapshot("{}"),"read-only appearance snapshot validation");
  wchar_t exe[32768]{};Check(GetModuleFileNameW(nullptr,exe,32768)>0,"test executable");
  Client client;Check(client.Start(fs::path(exe).parent_path()/L"AyuCanvasRenderer.exe",desktop.fullName),"launch standalone renderer with inherited mapping");
  const DWORD pid=client.Pid();Check(pid&&pid!=GetCurrentProcessId(),"independent renderer process");
  unsigned opens=0,copies=0,notifies=0;Json lastRuntime;std::vector<Json> lockAudits;
  auto event=[&](Json packet){const auto type=packet.value("type",std::string{});if(type=="open")++opens;else if(type=="copy")++copies;else if(type=="notify")++notifies;else if(type=="runtime")lastRuntime=std::move(packet);else if(type=="gameWallLock")lockAudits.push_back(std::move(packet));};
  Send(client,Json{{"kind","init"},{"profile",profile},{"appearance",appearance},{"testHost",reinterpret_cast<UINT_PTR>(desktop.host)}},event);
  for(unsigned i=0;i<5;++i)Send(client,Json{{"kind","page"},{"command",static_cast<unsigned>(lume::ui::PageCommand::CanvasRingEnable)+i*7}},event);
  Check(desktop.Children(pid).size()==5,"five actual manager children cross-process");
  Send(client,Json{{"kind","settings"},{"message",R"({"version":1,"scope":"canvas-settings","id":"canvasGameCover","action":"createInstance","fields":{}})"}},event);
  Check(desktop.Children(pid).size()==6&&copies==1,"six child components and actual game-card independent scope");
  Send(client,Json{{"kind","settings"},{"message",R"({"version":1,"scope":"canvas-settings","id":"canvasRing","action":"geometry","fields":{"x":170,"y":190,"width":340,"height":340}})"}},event);
  Send(client,Json{{"kind","page"},{"command",static_cast<unsigned>(lume::ui::PageCommand::CanvasRingEnable)+2u}},event);
  Check(opens==1&&notifies>0,"main owner callbacks across process");
  // Test real old-root/new-child cross-process snapping, not two windows
  // from one process. The authenticated pipe handshakes establish the peer.
  {
    using namespace lume::platform::windows;
    HWND ring=nullptr;for(auto h:desktop.Children(pid)){wchar_t title[96]{};GetWindowTextW(h,title,96);if(wcscmp(title,L"\u73af\u5f62\u5e94\u7528\u9009\u62e9\u5668")==0)ring=h;}
    Check(ring!=nullptr&&widget_snap::OwnOrPeer(ring),"renderer is the negotiated snap peer");
    RECT r{};GetWindowRect(ring,&r);
    const int spacing=static_cast<int>(lume::widget::SnapSpacing(GetDpiForWindow(ring)));
    const HWND old=CreateWindowExW(WS_EX_NOACTIVATE,HostClass,L"Legacy snap test",WS_POPUP|WS_VISIBLE,
      r.right+spacing+36,r.top+40,111,99,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(old&&SetPropW(old,widget_snap::Capability,reinterpret_cast<HANDLE>(1)),"create private old root snap target");
    WidgetSnapController snap;snap.Bind(old);
    RECT proposal{r.right+spacing+4,r.top+40,r.right+spacing+115,r.top+139};snap.Move(proposal);
    Check(proposal.left==r.right+spacing,"old root snaps to actual new child across processes");
    snap.Clear();
    const auto pumpFor=[&](int ms){const auto stop=GetTickCount64()+ms;do{MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}for(auto& packet:client.Poll())event(std::move(packet));Sleep(5);}while(GetTickCount64()<stop);};
    PostMessageW(ring,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(15,15));pumpFor(60);
    PostMessageW(ring,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(47,15));pumpFor(100);
    RECT moved{};GetWindowRect(ring,&moved);
    PostMessageW(ring,WM_LBUTTONUP,0,MAKELPARAM(11,15));pumpFor(150);
    Check(moved.left==r.left+36&&moved.right==r.right+36,"new child drag snaps to old root across processes");
    RemovePropW(old,widget_snap::Capability);DestroyWindow(old);
    std::cout<<"PASS two-way cross-process widget snap, actual native child drag and old root geometry\n";
  }
  // Reproduce a real fullscreen-like topmost window minimizing on the
  // private desktop, then the first right click without a desktop focus click.
  // A private desktop cannot become input foreground without disturbing the
  // real session, so feed the exact foreground HWNDs to the shared policy.
  {
    const DWORD own=GetCurrentProcessId();
    const HWND fullscreen=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,HostClass,L"Private fullscreen",
      WS_POPUP|WS_VISIBLE,20,20,1750,930,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(fullscreen!=nullptr,"private fullscreen window");
    Check(!MountedMenuForegroundAllowed(desktop.host,desktop.host,own,fullscreen),"active visible topmost fullscreen vetoes menu");
    ShowWindow(fullscreen,SW_MINIMIZE);
    Check(IsIconic(fullscreen)&&MountedMenuForegroundAllowed(desktop.host,desktop.host,own,fullscreen),"stale minimized fullscreen foreground permits first click");
    Check(MountedMenuForegroundAllowed(desktop.host,desktop.host,own,nullptr),"temporarily absent foreground permits first click");
    ShowWindow(fullscreen,SW_HIDE);
    Check(MountedMenuForegroundAllowed(desktop.host,desktop.host,own,fullscreen),"hidden foreground permits first click");
    // Explorer taskbar can retain foreground after clicking minimize. Only
    // the verified Explorer PID and exact taskbar class may use this branch.
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"Shell_TrayWnd";
    Check(RegisterClassW(&wc)!=0,"private taskbar class");
    const HWND taskbar=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,wc.lpszClassName,L"",WS_POPUP|WS_VISIBLE,20,950,1750,30,nullptr,nullptr,wc.hInstance,nullptr);
    Check(taskbar&&MountedMenuForegroundAllowed(desktop.host,desktop.host,own,taskbar),"verified taskbar foreground allows menu");
    Check(!MountedMenuForegroundAllowed(desktop.host,desktop.host,own+1,taskbar),"unverified taskbar lookalike vetoes menu");
    DestroyWindow(taskbar);UnregisterClassW(wc.lpszClassName,wc.hInstance);
    HWND game=nullptr;
    for(auto h:desktop.Children(pid)){wchar_t title[96]{};GetWindowTextW(h,title,96);if(wcscmp(title,L"\u6e38\u620f\u5c55\u793a\u5361")==0){game=h;break;}}
    Check(game!=nullptr,"identify native game card");
    auto pump=[&]{MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}for(auto& packet:client.Poll())event(std::move(packet));Sleep(5);};
    auto popup=[&]()->HWND{
      struct Search{HWND game;HWND menu=nullptr;};Search s{game};
      EnumWindows([](HWND w,LPARAM l)->BOOL{auto& search=*reinterpret_cast<Search*>(l);if(GetPropW(w,L"AyuDesktopMountedMenuOwner")==search.game&&IsWindowVisible(w)){search.menu=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&s));
      return s.menu;
    };
    for(int i=0;i<12;++i){
      ShowWindow(fullscreen,SW_SHOWNOACTIVATE);
      SetWindowPos(fullscreen,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
      ShowWindow(fullscreen,SW_MINIMIZE);
      Check(IsIconic(fullscreen)&&MountedMenuForegroundAllowed(desktop.host,desktop.host,own,fullscreen),"minimized fullscreen passes policy");
      RECT bounds{};GetClientRect(game,&bounds);
      Check(PostMessageW(game,WM_RBUTTONUP,0,MAKELPARAM(bounds.right/2,bounds.bottom/2))!=FALSE,"first right click sent without prior desktop click");
      const auto deadline=GetTickCount64()+1000;HWND menu=nullptr;
      while(!(menu=popup())&&GetTickCount64()<deadline)pump();
      Check(menu&&MenuAbove(menu,desktop.host)&&!(GetWindowLongPtrW(menu,GWL_EXSTYLE)&WS_EX_TOPMOST),"first click opened visible passive menu above host");
      PostMessageW(menu,WM_KEYDOWN,VK_ESCAPE,1);
      const auto closeDeadline=GetTickCount64()+1000;while(IsWindow(menu)&&GetTickCount64()<closeDeadline)pump();
      Check(!IsWindow(menu),"passive menu dismisses after first click");
    }
    HWND wall=nullptr;
    for(auto h:desktop.Children(pid)){wchar_t title[96]{};GetWindowTextW(h,title,96);if(wcscmp(title,L"\u6e38\u620f\u5899")==0){wall=h;break;}}
    Check(wall!=nullptr,"identify mounted game wall for lock audit");
    auto wallPopup=[&]()->HWND{
      struct Search{HWND wall;HWND menu=nullptr;};Search s{wall};
      EnumWindows([](HWND w,LPARAM l)->BOOL{auto& search=*reinterpret_cast<Search*>(l);
        if(GetPropW(w,L"AyuDesktopMountedMenuOwner")==search.wall&&IsWindowVisible(w)){search.menu=w;return FALSE;}return TRUE;},
        reinterpret_cast<LPARAM>(&s));return s.menu;
    };
    auto locked=[&]{return Json::parse(Read(temp.root/L"canvasSteam.json")).at("locked").get<bool>();};
    auto menuAction=[&](bool choose){
        RECT bounds{};GetClientRect(wall,&bounds);
        PostMessageW(wall,WM_RBUTTONUP,0,MAKELPARAM(bounds.right/2,bounds.bottom/2));
        const auto deadline=GetTickCount64()+1000;HWND menu=nullptr;
        while(!(menu=wallPopup())&&GetTickCount64()<deadline)pump();
        Check(menu!=nullptr,"open empty wall context menu");
        // Blank wall has Settings followed by Lock; layering, when present,
        // is inserted later, before Close, and does not change this position.
        PostMessageW(menu,WM_KEYDOWN,VK_HOME,1);PostMessageW(menu,WM_KEYDOWN,VK_DOWN,1);
        PostMessageW(menu,WM_KEYDOWN,choose?VK_RETURN:VK_ESCAPE,1);
        const auto closeDeadline=GetTickCount64()+1500;
        while(IsWindow(menu)&&GetTickCount64()<closeDeadline)pump();
        Check(!IsWindow(menu),"wall context menu dismissed");
        // The command is persisted and emitted just after the popup is destroyed.
        for(int i=0;i<20;++i)pump();
    };
    Check(!locked()&&lockAudits.empty(),"new wall unlocked; no synthetic lock audit during restore");
    menuAction(false);Check(!locked()&&lockAudits.empty(),"highlight and cancel lock row cannot toggle or audit");
    menuAction(true);Check(locked()&&lockAudits.size()==1&&lockAudits[0]==Json{{"type","gameWallLock"},{"scope",lume::platform::windows::glass_scope::CanvasSteam},{"command",12u},{"before",false},{"after",true}},
        "explicit menu lock persists and emits exactly one typed audit event");
    Send(client,Json{{"kind","appearance"},{"snapshot",appearance}},event);
    Send(client,Json{{"kind","settings"},{"message",R"({"version":1,"scope":"canvas-settings","id":"canvasSteam","action":"snapshot","fields":{}})"}},event);
    Check(locked()&&lockAudits.size()==1,"appearance refresh and snapshot never unlock or emit lock audit");
    menuAction(true);Check(!locked()&&lockAudits.size()==2&&lockAudits[1]["before"]==true&&lockAudits[1]["after"]==false,
        "explicit menu unlock persists and emits reverse audit");
    DestroyWindow(fullscreen);
    std::cout<<"PASS minimized fullscreen/no foreground/taskbar menu policy; 12 first-right-click passive popups without desktop focus click; wall lock audit and cancellation\n";
  }
  const auto bytes=Read(temp.root/L"canvasRing.json");auto previous=desktop.Children(pid);
  desktop.Destroy();
  const auto removalDeadline=GetTickCount64()+2500;
  do{
    MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}
    for(auto h:previous)if(IsWindow(h))Check(!(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOPMOST)&&!(GetWindowLongPtrW(h,GWL_STYLE)&WS_POPUP),"host loss never promotes an orphaned child");
    for(auto& packet:client.Poll())event(std::move(packet));
    if(std::none_of(previous.begin(),previous.end(),[](HWND h){return IsWindow(h)!=FALSE;}))break;
    Sleep(10);
  }while(GetTickCount64()<removalDeadline);
  for(auto h:previous)Check(!IsWindow(h),"mock shell host destruction removes child windows");
  desktop.Create();Send(client,Json{{"kind","testRebind"},{"testHost",reinterpret_cast<UINT_PTR>(desktop.host)}},event);
  Check(desktop.Children(pid).size()==6&&Read(temp.root/L"canvasRing.json")==bytes,"new host rebuild preserves exact configuration");
  Send(client,Json{{"kind","material"},{"frosted",true},{"acrylic",false},{"transparent",false}},event);
  const auto preview=glasses.Handle(LR"({"version":1,"scope":"glass-settings","action":"set","component":"canvasRing","key":"cornerRadius","value":28,"final":false})");
  Check(!preview,"live preview does not save or answer");
  Send(client,Json{{"kind","appearance"},{"snapshot",glasses.CanvasRendererSnapshot()}},event);
  auto state=Send(client,Json{{"kind","state"}},event);
  (void)state;
  // Real LayeredSurface hooked into the actual renderer (not a mock bitmap
  // transfer). These are our own private legacy input HWNDs only.
  {
    using namespace lume::platform::windows;
    const std::array<const wchar_t*,3> classes{L"LumeNativeDesktopDock",L"LumeNativeDesktopDockBar",L"LumeNativeDesktopWidget"};
    std::array<HWND,3> roots{};std::array<std::unique_ptr<LayeredSurface>,3> surfaces;
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=DefWindowProcW;
    LegacyVisualClient bridge(client);legacyVisualSink=&bridge;
    WidgetBitmap bitmap;bitmap.width=320;bitmap.height=180;bitmap.pixels.resize(320u*180u);
    for(unsigned y=0;y<180;++y)for(unsigned x=0;x<320;++x)bitmap.pixels[y*320+x]=x>10&&x<310&&y>10&&y<170?0x80403020u:0;
    for(unsigned i=0;i<3;++i){
      wc.lpszClassName=classes[i];Check(RegisterClassW(&wc)!=0,"register private legacy input class");
      roots[i]=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOACTIVATE|(i==1?WS_EX_TRANSPARENT:0),classes[i],L"",WS_POPUP,
        90+static_cast<int>(i)*350,100,320,180,nullptr,nullptr,wc.hInstance,nullptr);
      Check(roots[i]!=nullptr,"create private legacy input root");
      if(i==2)SetPropW(roots[i],L"LumeDesktopShelf",reinterpret_cast<HANDLE>(1));
      surfaces[i]=std::make_unique<LayeredSurface>();POINT at{90+static_cast<int>(i)*350,100};
      Check(surfaces[i]->Present(roots[i],bitmap,&at),"publish original frame");
      SetWindowPos(roots[i],HWND_TOP,at.x,at.y,320,180,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    }
    auto mirrors=[&]{
      std::vector<HWND> result;for(auto h:desktop.Children(pid)){wchar_t cls[64]{};GetClassNameW(h,cls,64);if(wcscmp(cls,L"AyuLegacyVisualMirror")==0&&IsWindowVisible(h))result.push_back(h);}
      return result;
    };
    auto pump=[&]{MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}for(auto& packet:client.Poll())event(std::move(packet));bridge.Poll();Sleep(5);};
    auto ready=[&]{return mirrors().size()==3&&std::all_of(roots.begin(),roots.end(),[](HWND h){return GetPropW(h,L"AyuDesktopLegacyMaskActive")!=nullptr;});};
    const auto end=GetTickCount64()+4000;while(!ready()&&GetTickCount64()<end)pump();
    Check(ready(),"actual renderer has all three visible mirror children and matching input masks");
    // Hold the consumer while the high-frequency Dock publishes newer art.
    // The final frame must not be lost when pointer motion ends.
    Send(client,Json{{"kind","mirrorPauseFixture"},{"durationMs",800u}},event);
    const auto beforeDock=bridge.FrameProgress(roots[0]);
    const auto beforeBar=bridge.FrameProgress(roots[1]);
    const POINT dockAt{90,100};
    for(unsigned i=0;i<8;++i){
      bitmap.pixels[80*320+80]=0xff000000u|i;
      Check(bridge.Present({roots[0],bitmap.pixels.data(),320,{},dockAt,{320,180},255}),"publish Dock hover frame while renderer busy");
    }
    // The ordinary stop-and-wait role remains unchanged, as a control.
    for(unsigned i=0;i<8;++i)Check(bridge.Present({roots[1],bitmap.pixels.data(),320,{},POINT{440,100},{320,180},255}),"publish control frame");
    const auto queuedBar=bridge.FrameProgress(roots[1]);
    Check(queuedBar.first<=beforeBar.first+1,"ordinary mirror preserves stop-and-wait semantics");
    const auto queuedDock=bridge.FrameProgress(roots[0]);
    Check(queuedDock.first>=beforeDock.first+8&&queuedDock.second==beforeDock.second,
          "Dock latest-frame mailbox advances without waiting for compositor");
    const auto dockEnd=GetTickCount64()+3000;
    while(bridge.FrameProgress(roots[0]).second!=queuedDock.first&&GetTickCount64()<dockEnd)pump();
    Check(bridge.FrameProgress(roots[0]).second==queuedDock.first&&ready(),
          "last Dock animation frame acknowledged without further producer frames");
    std::cout<<"PASS Dock latest-frame transport retains independent anti-flicker mirrors\n";

    // Deliberately hold the private renderer's next mirror acknowledgment
    // beyond the old 100ms deadline: visible legacy art and its input mask
    // must survive normal scheduler/menu/DWM jitter unchanged.
    const auto mirrorToken=GetPropW(roots[2],MirrorOwnerProp);
    Check(mirrorToken!=nullptr,"legacy mirror has current generation token");
    Send(client,Json{{"kind","mirrorPauseFixture"},{"durationMs",420u}},event);
    Check(surfaces[2]->Present(roots[2],bitmap,nullptr),"publish while private renderer acknowledgment delayed");
    const auto shortEnd=GetTickCount64()+300;
    do{
      pump();
      Check(GetPropW(roots[2],MirrorOwnerProp)==mirrorToken&&ready(),
        "transient >100ms acknowledgment jitter must not retire a healthy mirror");
    }while(GetTickCount64()<shortEnd);
    const auto shortSettle=GetTickCount64()+400;
    while(GetTickCount64()<shortSettle)pump();
    Check(GetPropW(roots[2],MirrorOwnerProp)==mirrorToken&&ready(),"same mirror remains mounted after late ack");
    // Simulate a genuine stall rather than hiding it by increasing the
    // timeout indefinitely. Restore old cached raw art first, discard the
    // old token, back off, then automatically mount a new acknowledged mirror.
    Send(client,Json{{"kind","mirrorPauseFixture"},{"durationMs",3200u}},event);
    Check(surfaces[2]->Present(roots[2],bitmap,nullptr),"publish while private renderer stalled");
    const auto dockToken=GetPropW(roots[0],MirrorOwnerProp);
    Check(dockToken!=nullptr&&surfaces[0]->Present(roots[0],bitmap,nullptr),"Dock stall fixture");
    const auto retireEnd=GetTickCount64()+2800;
    while((GetPropW(roots[2],MirrorOwnerProp)==mirrorToken||GetPropW(roots[0],MirrorOwnerProp)==dockToken)&&GetTickCount64()<retireEnd){
      if(GetPropW(roots[0],MirrorOwnerProp)==dockToken)
        Check(surfaces[0]->Present(roots[0],bitmap,nullptr),"continuous Dock frames during stalled renderer");
      pump();
    }
    Check(!GetPropW(roots[0],MirrorOwnerProp)&&!GetPropW(roots[0],L"AyuDesktopLegacyMaskActive")&&IsWindowVisible(roots[0]),
          "continual latest-frame publications cannot hide stalled renderer");
    Check(!GetPropW(roots[2],MirrorOwnerProp)&&!GetPropW(roots[2],L"AyuDesktopLegacyMaskActive")&&IsWindowVisible(roots[2]),
          "true stall falls back to the visible original and discards stale generation");
    const auto retryEnd=GetTickCount64()+5500;
    while(!ready()&&GetTickCount64()<retryEnd)pump();
    Check(ready()&&GetPropW(roots[2],MirrorOwnerProp)!=mirrorToken&&GetPropW(roots[0],MirrorOwnerProp)!=dockToken,
          "cached static legacy widget automatically receives fresh mirror and restores input mask after stall");
    std::cout<<"PASS legacy bridge tolerates >100ms acknowledgment jitter and automatically remounts after a genuine stall\n";
    auto above=[](HWND a,HWND b){for(HWND h=GetWindow(a,GW_HWNDNEXT);h;h=GetWindow(h,GW_HWNDNEXT))if(h==b)return true;return false;};
    for(int i=0;i<40;++i){
      SetWindowPos(desktop.host,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
      const auto current=mirrors();Check(current.size()==3,"all mirror surfaces stay visible when host raises");
      for(auto h:current)Check(GetParent(h)==desktop.host&&above(h,desktop.icon)&&!(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOPMOST),"mirror remains a non-topmost child above icons");
      for(auto h:roots)SetWindowPos(h,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    }
    POINT hit{110,120},hole{91,101};
    Check(WindowFromPoint(hit)==roots[0]&&WindowFromPoint(hole)!=roots[0],"real legacy input alpha mask preserves hit shape");
    // An explicit front overlay must remain exactly the old raw window.
    SetWindowPos(roots[0],HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    const auto frontEnd=GetTickCount64()+3000;
    while((mirrors().size()!=2||GetPropW(roots[0],L"AyuDesktopLegacyMaskActive"))&&GetTickCount64()<frontEnd)pump();
    Check(mirrors().size()==2&&!GetPropW(roots[0],L"AyuDesktopLegacyMaskActive"),"intentional front overlay recovers original art");
    SetWindowPos(roots[0],HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    const auto normalEnd=GetTickCount64()+4000;while(!ready()&&GetTickCount64()<normalEnd)pump();
    Check(ready(),"normal desktop role remounts after intentional overlay");
    ShowWindow(roots[2],SW_HIDE);
    const auto hideEnd=GetTickCount64()+3000;while(mirrors().size()!=2&&GetTickCount64()<hideEnd)pump();
    Check(mirrors().size()==2,"hidden legacy input also hides visual child");
    ShowWindow(roots[2],SW_SHOWNOACTIVATE);
    const auto showEnd=GetTickCount64()+4000;while(!ready()&&GetTickCount64()<showEnd)pump();
    Check(ready(),"legacy visibility restored with correct input mask");
    // A genuinely overlapping old input root and new mounted visual.
    // Changing only the mirror z-order would make WindowFromPoint keep
    // returning the lower legacy root; check exact effective hit routing.
    namespace layers=lume::platform::windows::widget_layers;
    using namespace lume::platform::windows::glass_scope;
    Send(client,Json{{"kind","settings"},{"message",R"({"version":1,"scope":"canvas-settings","id":"canvasGameCover","action":"selectInstance","fields":{"slot":0}})"}},event);
    Send(client,Json{{"kind","settings"},{"message",R"({"version":1,"scope":"canvas-settings","id":"canvasGameCover","action":"geometry","fields":{"x":1100,"y":560,"width":220,"height":240}})"}},event);
    HWND game=nullptr;
    for(auto h:desktop.Children(pid))if(layers::Scope(h)==CanvasGameCover){game=h;break;}
    Check(game!=nullptr,"identify stable scope mounted game card");
    RECT gr{};GetWindowRect(game,&gr);
    const auto clockClass=L"LumeNativeDesktopClock";wc.lpszClassName=clockClass;
    Check(RegisterClassW(&wc)!=0,"register private ordinary legacy clock");
    const POINT clockAt{gr.left-35,gr.top+20};
    const HWND clock=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOACTIVATE,clockClass,L"Private layer fixture",
        WS_POPUP,clockAt.x,clockAt.y,320,180,nullptr,nullptr,wc.hInstance,nullptr);
    Check(clock!=nullptr,"create ordinary clock root");
    layers::SetScope(clock,Clock);
    auto clockSurface=std::make_unique<LayeredSurface>();
    Check(clockSurface->Present(clock,bitmap,&clockAt),"publish old clock visual");
    SetWindowPos(clock,HWND_TOP,clockAt.x,clockAt.y,320,180,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    auto mirrorFor=[&](HWND owner)->HWND{for(auto h:mirrors())if(GetPropW(h,L"AyuDesktopLegacyMirrorOwner")==owner)return h;return nullptr;};
    auto waitFor=[&](const std::function<bool()>& condition,const char* why){
        const auto limit=GetTickCount64()+3000;while(!condition()&&GetTickCount64()<limit)pump();
        Check(condition(),why);
    };
    waitFor([&]{return mirrorFor(clock)&&GetPropW(clock,L"AyuDesktopLegacyMaskActive");},"old layer mirror ready");
    const POINT overlap{gr.left+95,gr.top+100},oldOnly{gr.left-15,gr.top+100};
    Check(above(mirrorFor(clock),game)&&WindowFromPoint(overlap)==clock,"default legacy clock above new game, input agrees");
    Check(layers::menuAllowed&&layers::menuAllowed(clock)&&!layers::menuAllowed(roots[0])&&!layers::menuAllowed(roots[2]),"ordinary old layers only; Dock and shelf protected");
    const auto token=reinterpret_cast<UINT_PTR>(GetPropW(clock,MirrorOwnerProp));Check(token!=0,"authenticated mirror token");
    auto reorderClock=[&](UINT command){
        Send(client,Json{{"kind","layerReorder"},{"owner",reinterpret_cast<UINT_PTR>(clock)},{"token",token},{"command",command}},event);
    };
    reorderClock(layers::Bottom);
    waitFor([&]{return above(game,mirrorFor(clock))&&WindowFromPoint(overlap)==game;},"new game above old clock with actual input clipped to new alpha");
    Check(WindowFromPoint(oldOnly)==clock&&above(mirrorFor(roots[0]),game)&&above(mirrorFor(roots[2]),game),"uncovered old input and protected higher layers unchanged");
    // A real submenu via private keyboard messages (no mouse movement).
    // Last root row is Close; previous row is Layer Order, whose last child
    // puts this mounted component at the bottom of the ordinary layer group.
    Check(PostMessageW(game,WM_RBUTTONUP,0,MAKELPARAM(95,100))!=FALSE,"open actual mounted component context menu");
    auto popups=[&]{
        struct Search{HWND game;std::vector<HWND> menus;};Search search{game,{}};
        EnumWindows([](HWND h,LPARAM data)->BOOL{
            auto& q=*reinterpret_cast<Search*>(data);if(GetPropW(h,L"AyuDesktopMountedMenuOwner")==q.game&&IsWindowVisible(h))q.menus.push_back(h);return TRUE;
        },reinterpret_cast<LPARAM>(&search));return search.menus;
    };
    waitFor([&]{return popups().size()==1;},"root layer menu visible");
    const auto menu=popups().front();
    PostMessageW(menu,WM_KEYDOWN,VK_END,1);PostMessageW(menu,WM_KEYDOWN,VK_UP,1);PostMessageW(menu,WM_KEYDOWN,VK_RIGHT,1);
    waitFor([&]{return popups().size()==2;},"adjust layer opens second-level submenu");
    const auto allMenus=popups();const HWND submenu=allMenus[0]==menu?allMenus[1]:allMenus[0];
    PostMessageW(submenu,WM_KEYDOWN,VK_END,1);PostMessageW(submenu,WM_KEYDOWN,VK_RETURN,1);
    waitFor([&]{return popups().empty()&&above(mirrorFor(clock),game)&&WindowFromPoint(overlap)==clock;},"mounted bottom command restores old visual and hit");
    // Legacy Up/Down are relative to one visible peer, top/bottom preserve
    // the protected family. The persistent array never contains HWNDs.
    reorderClock(layers::Top);
    waitFor([&]{return above(mirrorFor(clock),game)&&WindowFromPoint(overlap)==clock;},"old top command");
    reorderClock(layers::Bottom);
    waitFor([&]{return above(game,mirrorFor(clock))&&WindowFromPoint(overlap)==game;},"old bottom again");
    auto saved=Json::parse(Read(temp.root/L"widget-layer-order.json"));
    Check(saved["version"]==1&&saved["order"].is_array()&&saved["order"][0]==Clock,"saved stable scope layering, not HWND ordering");
    const auto oldRank=layers::Scope(clock);
    Check(oldRank==Clock&&oldRank!=reinterpret_cast<UINT_PTR>(clock),"stable clock instance identity");
    // Verify local model preserves disabled entries, performs single-step
    // moves, and never changes the relative sequence of uninvolved scopes.
    std::vector<uint32_t> ranks{Clock,Weather,CanvasGameCover,CanvasSystem};
    Check(layers::Reorder(ranks,{Clock,CanvasGameCover,CanvasSystem},Clock,layers::Up)&&
        ranks==std::vector<uint32_t>({Weather,CanvasGameCover,Clock,CanvasSystem}),"one visible layer up");
    Check(layers::Reorder(ranks,{Clock,CanvasGameCover,CanvasSystem},Clock,layers::Down)&&
        ranks==std::vector<uint32_t>({Weather,Clock,CanvasGameCover,CanvasSystem}),"one visible layer down");
    // Protected shelf fixture above remains unchanged. Two explicitly
    // tagged ordinary basket roots retain their native shelf role while
    // joining the renderer order with independent persistent glass scopes.
    struct BasketFixture{HWND root=nullptr;std::unique_ptr<LayeredSurface> surface;};
    const auto basketScopeA=ForInstance(Organizer,0),basketScopeB=ForInstance(Organizer,1);
    auto newBasket=[&](uint32_t scope){
        BasketFixture basket;
        basket.root=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOACTIVATE,classes[2],L"Private ordinary basket layer",
            WS_POPUP,clockAt.x,clockAt.y,320,180,nullptr,nullptr,wc.hInstance,nullptr);
        Check(basket.root!=nullptr,"create ordinary private basket host");
        SetPropW(basket.root,L"LumeDesktopShelf",reinterpret_cast<HANDLE>(1));
        SetPropW(basket.root,L"AyuLegacyVisualEligible",reinterpret_cast<HANDLE>(1));
        layers::SetScope(basket.root,scope);layers::SetOrganizerRoot(basket.root,true);
        Check(Role(basket.root)==2&&layers::AdjustableLegacy(basket.root,2),"basket retains shelf role and explicit layer opt-in");
        basket.surface=std::make_unique<LayeredSurface>();
        Check(basket.surface->Present(basket.root,bitmap,&clockAt),"publish basket visual");
        SetWindowPos(basket.root,HWND_TOP,clockAt.x,clockAt.y,320,180,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        waitFor([&]{return mirrorFor(basket.root)&&GetPropW(basket.root,L"AyuDesktopLegacyMaskActive");},"private basket mirror and input mask ready");
        return basket;
    };
    auto basketA=newBasket(basketScopeA),basketB=newBasket(basketScopeB);
    Check(layers::Scope(basketA.root)!=layers::Scope(basketB.root)&&layers::menuAllowed(basketA.root)&&layers::menuAllowed(basketB.root),
        "ordinary baskets have independent scope and layer menu");
    auto moveBasket=[&](const BasketFixture& basket,UINT command){
        const auto currentToken=reinterpret_cast<UINT_PTR>(GetPropW(basket.root,MirrorOwnerProp));
        Check(currentToken!=0,"authenticated current basket mirror");
        Send(client,Json{{"kind","layerReorder"},{"owner",reinterpret_cast<UINT_PTR>(basket.root)},{"token",currentToken},{"command",command}},event);
    };
    const auto aboveBasket=[&](const BasketFixture& first,const BasketFixture& second){
        return above(mirrorFor(first.root),mirrorFor(second.root))&&WindowFromPoint(overlap)==first.root;
    };
    moveBasket(basketA,layers::Top);
    waitFor([&]{return aboveBasket(basketA,basketB);},"basket top wins overlap");
    moveBasket(basketA,layers::Down);
    waitFor([&]{return aboveBasket(basketB,basketA);},"basket down one layer preserves peer order and hits");
    moveBasket(basketA,layers::Up);
    waitFor([&]{return aboveBasket(basketA,basketB);},"basket up one layer");
    moveBasket(basketA,layers::Bottom);
    waitFor([&]{return aboveBasket(basketB,basketA);},"basket at bottom lets upper basket take input");
    moveBasket(basketB,layers::Bottom);
    waitFor([&]{return above(game,mirrorFor(basketA.root))&&above(game,mirrorFor(basketB.root))&&WindowFromPoint(overlap)==game;},
        "both ordinary baskets can move below mounted components with exact input clipping");
    Check(above(mirrorFor(roots[0]),game)&&above(mirrorFor(roots[2]),game)&&!layers::menuAllowed(roots[0])&&!layers::menuAllowed(roots[2]),
        "Dock and unrelated shelf remain above adjustable baskets");
    const auto basketSaved=Json::parse(Read(temp.root/L"widget-layer-order.json"));
    Check(basketSaved["order"][0]==basketScopeB&&basketSaved["order"][1]==basketScopeA,"stable separate basket ranks saved independent of native HWND");
    const auto dropBasket=[&](BasketFixture& basket){
        const auto previous=basket.root;
        basket.surface.reset();layers::Remove(previous);DestroyWindow(previous);basket.root=nullptr;
        waitFor([&]{return !mirrorFor(previous);},"old basket mirror removed");
    };
    const auto oldBasketToken=reinterpret_cast<UINT_PTR>(GetPropW(basketA.root,MirrorOwnerProp));
    dropBasket(basketA);dropBasket(basketB);
    // New native root/token with the same persistent scope, reconnected
    // in opposite creation order. Its saved visual order must still win.
    basketB=newBasket(basketScopeB);basketA=newBasket(basketScopeA);
    Check(reinterpret_cast<UINT_PTR>(GetPropW(basketA.root,MirrorOwnerProp))!=oldBasketToken,"basket reconnection authenticates fresh token");
    waitFor([&]{return above(mirrorFor(basketA.root),mirrorFor(basketB.root))&&above(game,mirrorFor(basketA.root))&&WindowFromPoint(overlap)==game;},
        "reconnected ordinary baskets keep saved visual and hit order");
    dropBasket(basketA);dropBasket(basketB);
    std::cout<<"PASS ordinary organizer shelf roots: independent scopes, four layer commands, overlap hits and authenticated rebind\n";
    // Stopping the bridge after a clipped input frame restores the original
    // hit alpha even before our private root is destroyed.
    bridge.Stop();
    waitFor([&]{return !mirrorFor(clock)&&!GetPropW(clock,L"AyuDesktopLegacyMaskActive")&&WindowFromPoint(overlap)==clock;},"renderer fallback restores unclipped legacy input");
    clockSurface.reset();layers::Remove(clock);DestroyWindow(clock);UnregisterClassW(clockClass,wc.hInstance);
    std::cout<<"PASS layer submenu, stable persistent order, cross-process overlap hit clipping, protected Dock/shelf and fallback\n";
    const auto removed=GetTickCount64()+3000;while(!mirrors().empty()&&GetTickCount64()<removed)pump();
    Check(mirrors().empty(),"mirror bridge stop removes all display children");
    for(auto h:roots)Check(IsWindow(h)&&!GetPropW(h,L"AyuDesktopLegacyMaskActive"),"original legacy top-level visual restored");
    for(auto& s:surfaces)s.reset();
    for(unsigned i=0;i<3;++i){DestroyWindow(roots[i]);UnregisterClassW(classes[i],wc.hInstance);}
  }
  const auto handles=desktop.Children(pid);
  Send(client,Json{{"kind","shutdown"}},event);
  const auto stopDeadline=GetTickCount64()+3500;
  while(client.Alive()&&GetTickCount64()<stopDeadline){
     MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}
     for(auto& packet:client.Poll())event(std::move(packet));Sleep(10);
  }
  Check(!client.Alive(),"renderer gracefully acknowledges shutdown");client.Stop();
  for(auto h:handles)Check(!IsWindow(h),"renderer stop cleans child window");
  Check(!client.Alive(),"owned process channel closed");
  // Start an entirely fresh renderer with the same isolated preference path.
  // Its old clock is no longer enabled, but all remaining mounted components
  // must retain the user's saved relative order rather than creation order.
  Check(client.Start(fs::path(exe).parent_path()/L"AyuCanvasRenderer.exe",desktop.fullName),"restart renderer to reload component order");
  const DWORD restartedPid=client.Pid();
  Send(client,Json{{"kind","init"},{"profile",profile},{"appearance",appearance},
      {"testHost",reinterpret_cast<UINT_PTR>(desktop.host)}},event);
  namespace layers=lume::platform::windows::widget_layers;
  using namespace lume::platform::windows::glass_scope;
  auto reloaded=[&]{
      HWND game=nullptr,system=nullptr;
      for(auto child:desktop.Children(restartedPid)){
          if(layers::Scope(child)==CanvasGameCover)game=child;
          if(layers::Scope(child)==CanvasSystem)system=child;
      }
      return game&&system&&MenuAbove(system,game);
  };
  const auto reloadDeadline=GetTickCount64()+3000;
  do{
      MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}
      for(auto& packet:client.Poll())event(std::move(packet));
      if(reloaded())break;Sleep(10);
  }while(GetTickCount64()<reloadDeadline);
  Check(reloaded(),"actual fresh renderer reloads saved mounted component order");
  Send(client,Json{{"kind","shutdown"}},event);
  client.Stop();
  std::cout<<"PASS component layer order survives renderer process restart\n";
  std::cout<<"PASS bounded inherited IPC, full manager commands, six windows, settings callbacks, host rebuild, live material mirror, process cleanup\n";
  return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}
}