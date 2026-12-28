#include "apps/shell/organizer_session.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/organizer/organizer_icons.h"
#include "platform/windows/organizer/organizer_view.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/widget_ui/operation_warning_popup.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
using namespace lume;
using namespace lume::platform::windows;
namespace {
void Check(bool ok,const char* reason){if(!ok){std::cerr<<"FAIL: "<<reason<<'\n';std::exit(1);}}
void Pump(){MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}}
template<class F> bool Until(F condition){const auto deadline=GetTickCount64()+7000;while(!condition()&&GetTickCount64()<deadline){Pump();Sleep(10);}return condition();}
struct Files:settings::IFileStore {
    std::map<std::string,std::string> data;bool fail=false;unsigned writes=0;
    bool Read(const std::string& p,std::string& value)const override{auto found=data.find(p);if(found==data.end())return false;value=found->second;return true;}
    bool Exists(const std::string& p)const override{return data.count(p)!=0;}
    bool Write(const std::string& p,const std::string& value)override{if(fail)return false;++writes;data[p]=value;return true;}
    bool Rename(const std::string& a,const std::string& b)override{if(fail||!Exists(a))return false;data[b]=data[a];data.erase(a);return true;}
    bool Remove(const std::string& p)override{data.erase(p);return true;}
};
struct ShellDeleteWatch {
    HWND window=nullptr;ULONG registry=0;PIDLIST_ABSOLUTE pidl=nullptr;
    unsigned fileDeletes=0,folderDeletes=0,directoryUpdates=0;
    static constexpr UINT message=WM_APP+0x6d0;
    static LRESULT CALLBACK Proc(HWND h,UINT msg,WPARAM w,LPARAM l){
        auto* self=reinterpret_cast<ShellDeleteWatch*>(GetWindowLongPtrW(h,GWLP_USERDATA));
        if(msg==WM_NCCREATE){self=static_cast<ShellDeleteWatch*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(self&&msg==message){
            PIDLIST_ABSOLUTE* items=nullptr;LONG event=0;
            const auto lock=SHChangeNotification_Lock(reinterpret_cast<HANDLE>(w),static_cast<DWORD>(l),&items,&event);
            if(lock){
                if(event&SHCNE_DELETE)++self->fileDeletes;
                if(event&SHCNE_RMDIR)++self->folderDeletes;
                if(event&SHCNE_UPDATEDIR)++self->directoryUpdates;
                SHChangeNotification_Unlock(lock);
            }
            return 0;
        }
        return DefWindowProcW(h,msg,w,l);
    }
    explicit ShellDeleteWatch(const std::filesystem::path& path){
        WNDCLASSW cls{};cls.lpfnWndProc=Proc;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"AyuArchiveShellWatchTest";
        if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
        window=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,nullptr,nullptr,cls.hInstance,this);
        if(window&&SUCCEEDED(SHParseDisplayName(path.c_str(),nullptr,&pidl,0,nullptr))&&pidl){
            SHChangeNotifyEntry entry{pidl,FALSE};
            registry=SHChangeNotifyRegister(window,SHCNRF_ShellLevel|SHCNRF_NewDelivery,
                SHCNE_DELETE|SHCNE_RMDIR|SHCNE_UPDATEDIR,message,1,&entry);
        }
    }
    ~ShellDeleteWatch(){
        if(registry)SHChangeNotifyDeregister(registry);
        if(window)DestroyWindow(window);
        CoTaskMemFree(pidl);
    }
};
const organizer::Collection* Role(const shell::OrganizerSession& session,organizer::DesktopRole role){
    for(const auto& c:session.Snapshot().collections)if(c.desktopRole==role)return &c;
    return nullptr;
}
void Link(const std::filesystem::path& file,const std::filesystem::path& target){
    IShellLinkW* link=nullptr;Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))),"create local shortcut fixture");
    Check(SUCCEEDED(link->SetPath(target.c_str())),"set fixture shortcut target");IPersistFile* persist=nullptr;
    Check(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist)))&&SUCCEEDED(persist->Save(file.c_str(),TRUE)),"save fixture shortcut");persist->Release();link->Release();
}
void Tab(shell::OrganizerSession& session,std::size_t index){
    const auto hwnd=session.Handle();RECT r{};GetClientRect(hwnd,&r);const auto dpi=GetDpiForWindow(hwnd);
    OrganizerViewState view;view.tabs={L"桌面",L"文件"};view.activeTab=index?0:1;
    const auto* active=organizer::ActiveTab(session.Snapshot(),"default");
    const auto layout=LayoutOrganizer(static_cast<float>(r.right)*96/dpi,static_cast<float>(r.bottom)*96/dpi,*active,view);
    Check(index<layout.tabs.size(),"default grouped header has two real tab hit regions");
    const auto& tab=layout.tabs[index];const auto point=MAKELPARAM(
        static_cast<int>((tab.x+tab.width/2)*dpi/96),static_cast<int>((tab.y+tab.height/2)*dpi/96));
    SendMessageW(hwnd,WM_LBUTTONDOWN,0,point);SendMessageW(hwnd,WM_LBUTTONUP,0,point);Pump();
}
}
int main(int argc,char** argv){
    if(argc==2&&std::string(argv[1])=="--hold-archive-exe"){Sleep(6000);return 0;}
    Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);
    const auto fixture=std::filesystem::path(executable).parent_path()/L"organizer-desktop-fixtures"/std::to_wstring(GetCurrentProcessId());
    const auto user=fixture/L"Desktop",common=fixture/L"Public Desktop";
    std::filesystem::create_directories(user/L"Folder");std::filesystem::create_directories(common);
    for(const auto* name:{L"report.docx",L"photo.png",L"movie.mp4",L"tool.exe",L"hidden.txt"})std::ofstream(user/name)<<"fixture";
    SetFileAttributesW((user/L"hidden.txt").c_str(),FILE_ATTRIBUTE_HIDDEN);
    Link(common/L"Lume.lnk",executable);Link(user/L"Folder link.lnk",user/L"Folder");Link(user/L"Document link.lnk",user/L"report.docx");
    std::ofstream(user/L"Folder"/L"nested.txt")<<"not a desktop entry";
    std::ofstream(fixture/L"outside.mp4")<<"not a desktop entry";
    Files files;unsigned attention=0;
    {
        shell::OrganizerSession session(GetModuleHandleW(nullptr),"organizer.json",[&](const auto&,bool value){attention+=value?1:0;},[]{},&files,{},{},true,{user.wstring(),common.wstring()});
        Check(session.Restore()&&!session.Running()&&files.writes==0,"fresh defaults remain disabled and do not scan or write");
        Check(session.Snapshot().collections.size()==2&&Role(session,organizer::DesktopRole::Applications)->title==u8"桌面"&&
            Role(session,organizer::DesktopRole::Files)->title==u8"文件",
            "first use creates Desktop and Files tabs only");
        Check(session.HandlePage(ui::PageCommand::OrganizerEnable).has_value(),"enable grouped organizer");
        // The first automatic scan classifies existing entries into the desktop tabs.
        const auto filesId=Role(session,organizer::DesktopRole::Files)->id;
        Check(session.Handle()&&!session.Handle(filesId)&&organizer::Host(session.Snapshot(),filesId)->id=="default","one native window contains Desktop and Files tabs");
        Check(organizer::Tabs(session.Snapshot(),"default").size()==2&&organizer::ActiveTab(session.Snapshot(),"default")->id=="default","Desktop tab is shown first");
        auto settings=session.State();
        Check(settings.find(L"\"instance\":1")!=std::wstring::npos&&settings.find(L"\"instances\":2")!=std::wstring::npos,
            "organizer settings list both default tabs");
        Check(session.HandlePage(ui::ParsePageCommand(L"v1|organizer|instance|2"))&&
              organizer::ActiveTab(session.Snapshot(),"default")->id==filesId&&session.State().find(L"\"title\":\"文件\"")!=std::wstring::npos,
            "selecting the second settings entry activates the Files tab");
        session.HandlePage(ui::ParsePageCommand(L"v1|organizer|instance|1"));
        Check(Until([&]{return Role(session,organizer::DesktopRole::Applications)->items.size()==2&&Role(session,organizer::DesktopRole::Files)->items.size()==6;}),
            "actual user/public desktop roots classify apps folders documents images videos and shortcut targets");
        Check(Role(session,organizer::DesktopRole::Applications)->iconScale==70&&Role(session,organizer::DesktopRole::Files)->iconScale==70,"both tabs use default 70 percent icons");
        Check(session.HandlePage(ui::PageCommand::OrganizerCollectNewOff).has_value()&&!session.Snapshot().newEntries.enabled,
            "switch to manual collection");
        std::filesystem::create_directories(user/L"Manual Folder");
        std::ofstream(user/L"manual.txt")<<"manual fixture";
        const auto manualPath=(user/L"manual.txt").u8string(),manualFolder=(user/L"Manual Folder").u8string();
        organizer::DesktopSnapshot manualSnapshot;manualSnapshot.complete=true;
        for(const auto& c:session.Snapshot().collections)for(const auto& item:c.items)
            manualSnapshot.entries.push_back({item,c.desktopRole==organizer::DesktopRole::Applications});
        manualSnapshot.entries.push_back({{"12345678-1234-4234-8234-123456781234",manualPath,{},organizer::ItemKind::File},false});
        manualSnapshot.entries.push_back({{"12345678-1234-4234-8234-123456781235",manualFolder,{},organizer::ItemKind::Folder},false});
        session.SynchronizeDesktop(manualSnapshot);
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,user.c_str(),nullptr);
        for(const auto deadline=GetTickCount64()+750;GetTickCount64()<deadline;){Pump();Sleep(10);}
        Check(Role(session,organizer::DesktopRole::Files)->items.size()==6&&
            session.Snapshot().collections.size()==2,
            "manual mode ignores both new file and new directory via real watcher and snapshot");
        Check(session.AddPaths(filesId,{manualPath})&&Role(session,organizer::DesktopRole::Files)->items.size()==7,
            "manual adding remains available");
        session.SynchronizeDesktop(manualSnapshot);
        Check(std::filesystem::exists(user/L"Manual Folder")&&std::filesystem::exists(user/L"manual.txt"),
            "manual mode never moves original files");
        std::filesystem::remove(user/L"manual.txt");std::filesystem::remove(user/L"Manual Folder");
        Check(Until([&]{return Role(session,organizer::DesktopRole::Files)->items.size()==6;}),"removed manual fixture reconciles");
        for(unsigned i=0;i<300;++i)std::ofstream(user/(L"many-"+std::to_wstring(i)+L".txt"))<<"capacity fixture";
        Check(session.HandlePage(ui::PageCommand::OrganizerCollectNewOn).has_value(),"switch back to automatic collection");
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,user.c_str(),nullptr);
        Check(Until([&]{return Role(session,organizer::DesktopRole::Files)->items.size()==306;}),
            "actual desktop scan collects more than 120 and 256 entries without truncation");
        const auto groupedWindow=session.Handle();
        Tab(session,1);Check(organizer::ActiveTab(session.Snapshot(),"default")->id==filesId&&session.Handle()==groupedWindow&&!session.Handle(filesId),"click Files changes content inside the same window");
        Tab(session,0);Check(organizer::ActiveTab(session.Snapshot(),"default")->id=="default"&&session.Handle()==groupedWindow,"click Desktop restores applications without another window");
        for(const auto& c:session.Snapshot().collections)for(const auto& item:c.items)
            Check(item.desktop&&std::filesystem::path(OrganizerWide(item.path)).parent_path()!=fixture,"only direct desktop entries are included");
        const auto appId=Role(session,organizer::DesktopRole::Applications)->items.front().id;
        const auto writes=files.writes;
        organizer::DesktopSnapshot incomplete;session.SynchronizeDesktop(incomplete);
        Check(files.writes==writes&&Role(session,organizer::DesktopRole::Applications)->items.front().id==appId,"incomplete source does not erase or save");
        std::filesystem::rename(user/L"report.docx",user/L"renamed.docx");
        std::filesystem::remove(user/L"photo.png");std::ofstream(user/L"new.pdf")<<"new desktop file";
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,user.c_str(),nullptr);
        Check(Until([&]{bool renamed=false,newFile=false,old=false;
            for(const auto& c:session.Snapshot().collections)for(const auto& item:c.items){
                renamed|=item.name=="renamed.docx";newFile|=item.name=="new.pdf";old|=item.name=="photo.png";}
            return renamed&&newFile&&!old;}),"automatic desktop watcher synchronizes rename create and delete");
        Check(std::filesystem::exists(user/L"movie.mp4")&&std::filesystem::exists(common/L"Lume.lnk")&&std::filesystem::exists(user/L"Folder"/L"nested.txt"),"sync leaves original files untouched");
        Check(attention==0,"background synchronization never requests a settings window");
        const auto archive=fixture/L"Archive";
        Check(session.SetArchiveDirectory(archive.wstring()),"choose isolated archive folder");
        ShellDeleteWatch shellWatch(user);
        Check(shellWatch.registry!=0,"subscribe to shell notifications on the isolated desktop fixture");
        const auto moved=[&](const std::wstring& name){
            for(const auto& c:session.Snapshot().collections)for(const auto& i:c.items)
                if(std::filesystem::u8path(i.path).filename()==name&&!i.desktop&&
                   std::filesystem::exists(std::filesystem::u8path(i.path))&&
                   !std::filesystem::exists(user/name))return true;
            return false;
        };
        // A shell notification can legally coalesce an item removal into a
        // parent-directory update. Test each committed move individually,
        // without injecting any source-directory notices from the test itself.
        std::ofstream(user/L"Auto transfer.txt")<<"auto payload";
        Check(Until([&]{return moved(L"Auto transfer.txt");}),"automatic watcher physically moves new file");
        Check(Until([&]{return shellWatch.fileDeletes||shellWatch.directoryUpdates;}),
            "committed file move notifies Explorer of removal or directory reconciliation");
        std::cout<<"file move notices: file="<<shellWatch.fileDeletes<<" dir="<<shellWatch.directoryUpdates<<std::endl;
        for(const auto until=GetTickCount64()+300;GetTickCount64()<until;){Pump();Sleep(10);}
        shellWatch.fileDeletes=shellWatch.folderDeletes=shellWatch.directoryUpdates=0;
        std::filesystem::create_directory(user/L"Auto Folder");
        std::ofstream(user/L"Auto Folder"/L"child.txt")<<"folder payload";
        Check(Until([&]{return moved(L"Auto Folder");}),"automatic watcher physically moves new folder");
        Check(Until([&]{return shellWatch.folderDeletes||shellWatch.directoryUpdates;}),
            "committed folder move notifies Explorer of removal or directory reconciliation");
        std::cout<<"folder move notices: folder="<<shellWatch.folderDeletes<<" dir="<<shellWatch.directoryUpdates<<std::endl;
        for(const auto& c:session.Snapshot().collections)for(const auto& i:c.items)
            if(std::filesystem::u8path(i.path).filename()==L"Auto Folder")Check(std::filesystem::exists(std::filesystem::u8path(i.path)/L"child.txt"),"folder contents preserved");
        Check(std::filesystem::exists(user/L"movie.mp4"),"existing desktop entries are not silently bulk moved");
        const auto numberedStart=GetTickCount64();
        std::ofstream(user/L"Auto transfer.txt")<<"second auto payload";
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,user.c_str(),nullptr);
        const auto collisionDeadline=GetTickCount64()+15000;
        while((!moved(L"Auto transfer (2).txt")||std::filesystem::exists(user/L"Auto transfer.txt"))&&
              GetTickCount64()<collisionDeadline){Pump();Sleep(20);}
        Check(moved(L"Auto transfer (2).txt")&&moved(L"Auto transfer.txt"),
            "real watcher moves repeated same-name file under a numbered name");
        const auto numberedElapsed=GetTickCount64()-numberedStart;
        std::cout<<"Automatic numbered file creation-to-archive elapsed ms: "<<numberedElapsed<<std::endl;
        Check(numberedElapsed<=3500,"small automatic file reaches archive without the former multi-second safety wait");
        for(const auto& c:session.Snapshot().collections)for(const auto& i:c.items){
            const auto path=std::filesystem::u8path(i.path);
            if(path.filename()==L"Auto transfer.txt")Check(std::filesystem::file_size(path)==12,"first payload intact");
            if(path.filename()==L"Auto transfer (2).txt")Check(std::filesystem::file_size(path)==19,"second payload intact");
        }
        // Keep the provisional filename on the desktop through a deliberately
        // long edit, then simulate confirming the new name.
        bool renaming=true;
        session.SetDesktopRenameProbeForTest([&]{return renaming;});
        const auto provisional=user/L"New Document.txt",confirmed=user/L"Confirmed title.txt";
        std::ofstream(provisional)<<"keep final name";
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,user.c_str(),nullptr);
        for(const auto until=GetTickCount64()+4200;GetTickCount64()<until;){Pump();Sleep(10);}
        Check(std::filesystem::exists(provisional),"even a long filename edit does not move the provisional file");
        std::filesystem::rename(provisional,confirmed);
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,user.c_str(),nullptr);
        const auto confirmedStart=GetTickCount64();renaming=false;
        const auto confirmedDeadline=confirmedStart+7000;
        while(!moved(L"Confirmed title.txt")&&GetTickCount64()<confirmedDeadline){Pump();Sleep(10);}
        Check(moved(L"Confirmed title.txt")&&!std::filesystem::exists(provisional),"confirmed name moves after editing ends");
        std::cout<<"Confirmed filename to archive elapsed ms: "<<GetTickCount64()-confirmedStart<<std::endl;
        Check(GetTickCount64()-confirmedStart<=3500,"confirmed file moves promptly");
        session.SetDesktopRenameProbeForTest({});
        Check(session.HandlePage(ui::PageCommand::OrganizerCollectNewOff).has_value(),"switch automatic transfer off");
        std::filesystem::create_directory(user/L"Stay on desktop");
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,user.c_str(),nullptr);
        for(const auto until=GetTickCount64()+1500;GetTickCount64()<until;){Pump();Sleep(10);}
        Check(std::filesystem::exists(user/L"Stay on desktop"),"manual mode retains actual desktop folder");
        for(const auto& c:session.Snapshot().collections)for(const auto& i:c.items)
            Check(std::filesystem::u8path(i.path).filename()!=L"Stay on desktop","manual mode does not automatically add reference");

        session.HandlePage(ui::ParsePageCommand(L"v1|organizer|iconScale|83"));
        session.HandlePage(ui::PageCommand::OrganizerLiquidGlass);
        const auto dpi=GetDpiForWindow(session.Handle());RECT before{};GetWindowRect(session.Handle(),&before);
        SetWindowPos(session.Handle(),nullptr,before.left+11,before.top+13,MulDiv(180,dpi,96),MulDiv(500,dpi,96),SWP_NOACTIVATE|SWP_NOZORDER);
        SendMessageW(session.Handle(),WM_EXITSIZEMOVE,0,0);
        Tab(session,1);
        Check(Role(session,organizer::DesktopRole::Applications)->bounds->width==180,"user narrow width saved");
        session.HandlePage(ui::PageCommand::OrganizerDisable);
        Check(!session.Running()&&OrganizerIconCache::ActiveWorkers()==0,"disable releases grouped window and icon workers");
        session.Shutdown();
    }
    {
        shell::OrganizerSession restored(GetModuleHandleW(nullptr),"organizer.json",{},[]{},&files,{},{},true,{user.wstring(),common.wstring()});
        Check(restored.Restore()&&!restored.Running()&&restored.Snapshot().collections.size()==2&&Role(restored,organizer::DesktopRole::Files)->items.size()==310&&
            organizer::Host(restored.Snapshot(),Role(restored,organizer::DesktopRole::Files)->id)->id=="default",
            "classified references and two grouped tabs persist after restart");
        const auto* desktop=Role(restored,organizer::DesktopRole::Applications);
        Check(desktop->iconScale==83&&!desktop->frosted&&desktop->bounds&&desktop->bounds->width==180&&
              desktop->bounds->height==500&&Role(restored,organizer::DesktopRole::Files)->iconScale==83&&
              organizer::ActiveTab(restored.Snapshot(),"default")->desktopRole==organizer::DesktopRole::Files,
              "custom icon size material narrow bounds active tab and disabled module survive restart");
    }
    {
        // Independent small real Desktop and archive roots, never the user's Desktop.
        const auto dragRoot=fixture/L"DragRestore",dragDesk=dragRoot/L"Desktop",dragArchive=dragRoot/L"Archive";
        std::filesystem::create_directories(dragDesk);
        Files dragFiles;unsigned failures=0;std::wstring lastFailure;
        shell::OrganizerSession session(GetModuleHandleW(nullptr),"restore-drag.json",
            [&](const auto& message,bool failed){if(failed){++failures;lastFailure=message;}},[]{},&dragFiles,{},{},true,{dragDesk.wstring()});
        Check(session.Restore()&&session.HandlePage(ui::PageCommand::OrganizerEnable).has_value(),"enable isolated desktop drag-restore fixture");
        Check(session.SetArchiveDirectory(dragArchive.wstring()),"choose isolated drag-restore archive");
        session.SetDesktopProbeForTest([](POINT){return true;});
        organizer::DesktopSnapshot empty;empty.complete=true;session.SynchronizeDesktop(empty);
        const auto exe=dragDesk/L"Portable.exe",lnk=dragDesk/L"Launcher.lnk";
        std::ofstream(exe,std::ios::binary)<<"portable file bytes";Link(lnk,std::filesystem::path(executable));
        const auto bytes=[](const std::filesystem::path& path){
            std::ifstream in(path,std::ios::binary);return std::string(std::istreambuf_iterator<char>(in),{});
        };
        const auto expectedExe=bytes(exe),expectedLnk=bytes(lnk);
        Check(!expectedExe.empty()&&!expectedLnk.empty(),"capture original exe and shortcut bytes");
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,dragDesk.c_str(),nullptr);
        const auto selectedPath=[&](const std::filesystem::path& name){
            for(const auto& c:session.Snapshot().collections)for(const auto& i:c.items)
                if(std::filesystem::u8path(i.path).filename()==name&&!i.desktop)return std::filesystem::u8path(i.path);
            return std::filesystem::path{};
        };
        Check(Until([&]{return !selectedPath(exe.filename()).empty()&&!selectedPath(lnk.filename()).empty();}),
            "automatic mode physically archives both original objects");
        const auto archivedExe=selectedPath(exe.filename()),archivedLnk=selectedPath(lnk.filename());
        Check(!std::filesystem::exists(exe)&&!std::filesystem::exists(lnk)&&bytes(archivedExe)==expectedExe&&bytes(archivedLnk)==expectedLnk,
            "both original byte sequences are present only in managed archive");
        const auto hwnd=session.Handle();RECT r{};GetClientRect(hwnd,&r);
        const auto dpi=GetDpiForWindow(hwnd);
        const auto itemPoint=[&](const std::filesystem::path& filename){
            const auto* active=organizer::ActiveTab(session.Snapshot(),"default");
            OrganizerViewState v;v.tabs={L"Desktop",L"Files"};v.activeTab=0;v.filterGroups=active->filterGroups;
            const auto layout=LayoutOrganizer(static_cast<float>(r.right)*96/dpi,static_cast<float>(r.bottom)*96/dpi,*active,v);
            for(const auto& cell:layout.cells)if(!active->items[cell.index].desktop&&std::filesystem::u8path(active->items[cell.index].path).filename()==filename){
                return MAKELPARAM(static_cast<int>((cell.bounds.x+cell.bounds.width/2)*dpi/96),
                    static_cast<int>((cell.bounds.y+cell.bounds.height/2)*dpi/96));
            }
            Check(false,"archived target has reachable icon");return LPARAM{};
        };
        const auto originalPoint=itemPoint(exe.filename());
        const auto drag=[&](LPARAM p){
            SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,p);
            SendMessageW(hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(-40,-40));
            SendMessageW(hwnd,WM_LBUTTONUP,0,MAKELPARAM(-40,-40));Pump();
        };
        // A real locked managed file must remain in place and report a
        // restore-specific error, not a misleading missing archive directory.
        const HANDLE locked=CreateFileW(archivedExe.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        Check(locked!=INVALID_HANDLE_VALUE,"hold archived executable open without delete sharing");
        const auto previousFailures=failures;
        session.SetRestoreWarningForTest(true);
        drag(originalPoint);
        const auto warning=DesktopOperationWarning().Handle();
        Check(warning&&IsWindowVisible(warning)&&IsWindowEnabled(hwnd)&&
            GetWindow(warning,GW_OWNER)==nullptr&&
            (GetWindowLongPtrW(warning,GWL_EXSTYLE)&WS_EX_NOACTIVATE)&&
            SendMessageW(warning,WM_MOUSEACTIVATE,0,0)==MA_NOACTIVATE,
            "actual restore failure opens only an unowned nonactivating warning");
        Check(DesktopOperationWarning().PreservedActivation()&&GetActiveWindow()!=warning&&GetFocus()!=warning,
            "warning does not change native thread or foreground activation when shown");
        const auto activeBefore=GetActiveWindow(),focusBefore=GetFocus(),foregroundBefore=GetForegroundWindow();
        RECT warningRect{};GetClientRect(warning,&warningRect);const auto warningDpi=GetDpiForWindow(warning);
        SendMessageW(warning,WM_LBUTTONUP,0,MAKELPARAM(warningRect.right-MulDiv(65,warningDpi,96),warningRect.bottom-MulDiv(34,warningDpi,96)));
        Check(!DesktopOperationWarning().Handle()&&IsWindowEnabled(hwnd)&&GetActiveWindow()==activeBefore&&
            GetFocus()==focusBefore&&GetForegroundWindow()==foregroundBefore,
            "clicking OK on restore warning does not disable or activate the organizer");
        session.SetRestoreWarningForTest(false);
        Check(failures>previousFailures&&lastFailure.find(L"\"error\":\"restore-in-use\"")!=std::wstring::npos,
            "locked archive item produces specific in-use warning");
        Check(bytes(archivedExe)==expectedExe&&!std::filesystem::exists(exe)&&selectedPath(exe.filename())==archivedExe,
            "locked item stays in archive without partial desktop copy");
        CloseHandle(locked);
        // A real running executable's path, not its shortcut target, identifies
        // program-in-use failures. Only the private fixture process is started.
        const auto activeFile=archivedExe.parent_path()/L"RunningFixture.exe";
        std::filesystem::copy_file(executable,activeFile);
        Check(session.AddPaths({activeFile.u8string()}),"track private running executable");
        STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
        auto command=L"\""+activeFile.wstring()+L"\" --hold-archive-exe";
        Check(CreateProcessW(activeFile.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)!=FALSE,
            "start private archived executable");
        CloseHandle(pi.hThread);
        const HANDLE hold=CreateFileW(activeFile.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        Check(hold!=INVALID_HANDLE_VALUE,"hold private executable's running file");
        drag(itemPoint(activeFile.filename()));
        Check(lastFailure.find(L"\"error\":\"restore-in-use\"")!=std::wstring::npos&&
            WaitForSingleObject(pi.hProcess,0)==WAIT_TIMEOUT&&std::filesystem::exists(activeFile)&&
            !std::filesystem::exists(dragDesk/activeFile.filename()),
            "running executable is preserved and remains running");
        CloseHandle(hold);
        Check(WaitForSingleObject(pi.hProcess,9000)==WAIT_OBJECT_0,"private application exits naturally");
        CloseHandle(pi.hProcess);
        drag(itemPoint(activeFile.filename()));
        Check(std::filesystem::exists(dragDesk/activeFile.filename())&&!std::filesystem::exists(activeFile),
            "same executable restores normally once exited");
        // Save failure rolls back the physical move and reference.
        dragFiles.fail=true;drag(itemPoint(exe.filename()));dragFiles.fail=false;
        Check(bytes(archivedExe)==expectedExe&&!std::filesystem::exists(exe)&&selectedPath(exe.filename())==archivedExe,
            "failed settings commit returns payload to archive and preserves reference");
        const auto first=itemPoint(exe.filename()),second=itemPoint(lnk.filename());
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,first);SendMessageW(hwnd,WM_LBUTTONUP,0,first);
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON|MK_CONTROL,second);SendMessageW(hwnd,WM_LBUTTONUP,MK_CONTROL,second);
        drag(first);
        Check(bytes(exe)==expectedExe&&bytes(lnk)==expectedLnk&&!std::filesystem::exists(archivedExe)&&!std::filesystem::exists(archivedLnk),
            "multi-selected desktop drop restores original EXE and LNK with no byte changes");
        const auto dismissed=[&](const std::filesystem::path& path){
            for(const auto& entry:session.Snapshot().archiveDismissed)if(OrganizerPathKey(entry)==OrganizerPathKey(path.u8string()))return true;
            return false;
        };
        Check(dismissed(exe)&&dismissed(lnk)&&session.Snapshot().newEntries.enabled,
            "automatic collection stays enabled but desktop drop paths are explicitly suppressed");
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW|SHCNF_FLUSH,dragDesk.c_str(),nullptr);
        for(const auto until=GetTickCount64()+4500;GetTickCount64()<until;){Pump();Sleep(10);}
        Check(bytes(exe)==expectedExe&&bytes(lnk)==expectedLnk&&selectedPath(exe.filename()).empty()&&selectedPath(lnk.filename()).empty(),
            "repeated automatic scanning does not rearchive the restored originals");
        // Explicit local archive entries without pre-existing receipts can also
        // be restored, but a same-name real desktop file is never overwritten.
        const auto archivedCollision=archivedExe.parent_path()/L"Conflict.exe",desktopCollision=dragDesk/L"Conflict.exe";
        std::ofstream(archivedCollision,std::ios::binary)<<"archive conflict bytes";
        Check(session.AddPaths({archivedCollision.u8string()}),"track a manually imported archive file without receipt");
        const auto stalePoint=itemPoint(archivedCollision.filename());
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,stalePoint);SendMessageW(hwnd,WM_LBUTTONUP,0,stalePoint);
        SendMessageW(hwnd,WM_COMMAND,LumeWidgetMenu::OrganizerRemoveIcon,0);Pump();
        Check(bytes(archivedCollision)=="archive conflict bytes"&&selectedPath(archivedCollision.filename()).empty()&&dismissed(archivedCollision),
            "legacy reference-only removal leaves original archived and source dismissed");
        Check(session.AddPaths({archivedCollision.u8string()})&&!dismissed(archivedCollision)&&
            selectedPath(archivedCollision.filename())==archivedCollision,
            "manually re-adding previously dismissed archived file clears source dismissal");
        session.SetDesktopRenameProbeForTest([]{return true;});
        std::ofstream(desktopCollision,std::ios::binary)<<"existing target bytes";
        drag(itemPoint(archivedCollision.filename()));
        Check(bytes(archivedCollision)=="archive conflict bytes"&&bytes(desktopCollision)=="existing target bytes"&&
            selectedPath(archivedCollision.filename())==archivedCollision,
            "same-name conflict does not overwrite either file or remove the archive reference");
        Check(lastFailure.find(L"\"error\":\"restore\"")!=std::wstring::npos,"name collision is not classified as a running file");
        // Force a desktop refresh just before the conflicting file is removed.
        organizer::DesktopSnapshot collisionSnapshot;collisionSnapshot.complete=true;
        collisionSnapshot.entries.push_back({{"12345678-1234-4234-8234-123456781236",desktopCollision.u8string(),{},organizer::ItemKind::File},true});
        session.SynchronizeDesktop(collisionSnapshot);
        bool trackedCollision=false;
        for(const auto& c:session.Snapshot().collections)for(const auto& i:c.items)
            if(i.desktop&&i.path==desktopCollision.u8string())trackedCollision=true;
        Check(trackedCollision,"fixture records desktop collision before deletion");
        std::filesystem::remove(desktopCollision);
        drag(itemPoint(archivedCollision.filename()));
        Check(bytes(desktopCollision)=="archive conflict bytes"&&!std::filesystem::exists(archivedCollision)&&dismissed(desktopCollision),
            "explicitly selected managed file without prior receipt restores when target becomes free");
        for(const auto& c:session.Snapshot().collections)for(const auto& i:c.items)
            Check(OrganizerPathKey(i.path)!=OrganizerPathKey(desktopCollision.u8string()),
                "successful restore clears stale desktop references");
        session.Shutdown();
    }    CoUninitialize();std::cout<<"PASS one 70% organizer with Desktop/Files tabs, actual-root classification, file notifications and reference-only persistence\n";
}
