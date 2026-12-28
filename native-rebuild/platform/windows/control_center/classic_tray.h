#pragma once
#include <windows.h>
#include "platform/windows/control_center/tray_handoff.h"
#include "platform/windows/lume_window_ids.h"
#include <oleacc.h>
#include <commctrl.h>
#include <string>
#include <vector>
#include <optional>
#include <functional>
#include <algorithm>
#include <map>
#include <memory>
#include <atomic>
#include <mutex>
#include <set>
#include <filesystem>
#include <fstream>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>

namespace lume::platform::windows::control_center::classic {
struct Item { HWND bar; POINT center; std::wstring label; LONG index; };
inline int MessengerIcon(const std::wstring& value);
inline bool TrayGeometryHidden(HWND tray,HWND bar){
    if(!IsWindowVisible(tray)||!IsWindowVisible(bar))return true;
    RECT bounds{},intersection{};MONITORINFO info{sizeof(info)};
    if(!GetWindowRect(tray,&bounds)||!GetMonitorInfoW(MonitorFromWindow(tray,MONITOR_DEFAULTTONEAREST),&info))return false;
    return !IntersectRect(&intersection,&bounds,&info.rcMonitor)||
        intersection.right-intersection.left<=2||intersection.bottom-intersection.top<=2;
}
inline BOOL GatherItems(HWND bar,std::vector<Item>& list,bool allowHiddenQq){
    wchar_t type[64]{};
    if(!GetClassNameW(bar,type,64)||wcscmp(type,L"ToolbarWindow32")!=0||GetDlgCtrlID(bar)!=1504)return TRUE;
    IAccessible* acc=nullptr;
    if(FAILED(AccessibleObjectFromWindow(bar,static_cast<DWORD>(OBJID_CLIENT),IID_IAccessible,reinterpret_cast<void**>(&acc)))||!acc)return TRUE;
    const bool hiddenQq=allowHiddenQq&&TrayGeometryHidden(FindWindowW(L"Shell_TrayWnd",nullptr),bar);
    LONG count=0;acc->get_accChildCount(&count);
    for(LONG i=1;i<=count&&i<=256;++i){
        VARIANT id{};id.vt=VT_I4;id.lVal=i;
        LONG x=0,y=0,w=0,h=0;
        const bool located=SUCCEEDED(acc->accLocation(&x,&y,&w,&h,id))&&w>0&&h>0;
        if(!located&&!hiddenQq)continue;
        POINT p{x+w/2,y+h/2};
        const bool pointValid=located&&ScreenToClient(bar,&p);
        if(!pointValid&&!hiddenQq)continue;
        BSTR name=nullptr;acc->get_accName(id,&name);
        std::wstring text=name?name:L"";SysFreeString(name);
        if(text.empty())text=L"托盘图标 "+std::to_wstring(i);
        for(auto& ch:text)if(ch<L' ')ch=L' ';
        if(allowHiddenQq&&MessengerIcon(text)!=2)continue;
        if(!pointValid)p={};
        list.push_back({bar,p,std::move(text),i});
    }
    acc->Release();return TRUE;
}
inline BOOL CALLBACK Gather(HWND bar,LPARAM l){
    return GatherItems(bar,*reinterpret_cast<std::vector<Item>*>(l),false);
}
inline BOOL CALLBACK GatherQq(HWND bar,LPARAM l){
    return GatherItems(bar,*reinterpret_cast<std::vector<Item>*>(l),true);
}
inline std::vector<Item> Read(bool qqRecovery=false){
    std::vector<Item> result;
    const auto tray=FindWindowW(L"Shell_TrayWnd",nullptr);
    const auto area=tray?FindWindowExW(tray,nullptr,L"TrayNotifyWnd",nullptr):nullptr;
    const auto more=FindWindowW(L"NotifyIconOverflowWindow",nullptr);
    if(area)EnumChildWindows(area,qqRecovery?GatherQq:Gather,reinterpret_cast<LPARAM>(&result));
    if(more)EnumChildWindows(more,qqRecovery?GatherQq:Gather,reinterpret_cast<LPARAM>(&result));
    return result;
}

// A tray toolbar can accept an accessibility invocation without delivering
// the left-button-down notification an application actually listens for.
// For Clash Verge's explicit main-window action, use its own public executable
// entry point: the already-running instance handles the activation itself.
inline bool ClashMainWindowAction(){
    PWSTR folder=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData,KF_FLAG_DONT_VERIFY,nullptr,&folder))||!folder)
        return false;
    const std::wstring config=std::wstring(folder)+L"\\io.github.clash-verge-rev.clash-verge-rev\\verge.yaml";
    CoTaskMemFree(folder);
    std::ifstream in(std::filesystem::path(config),std::ios::binary);
    std::string line;
    bool found=false;
    for(std::size_t n=0;n<3000 && std::getline(in,line);++n){
        if(line.rfind("tray_event:",0)!=0)continue;
        if(found)return false;
        found=true;
        auto value=line.substr(11);
        value=value.substr(0,value.find('#'));
        const auto first=value.find_first_not_of(" \t\r");
        if(first==std::string::npos)return false;
        value=value.substr(first,value.find_last_not_of(" \t\r")-first+1);
        if(value!="null"&&value!="main_window"&&value!="\"main_window\""&&value!="'main_window'")return false;
    }
    return found;
}
inline std::wstring RunningClashPath(){
    DWORD session=0;
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&session))return {};
    const auto list=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(list==INVALID_HANDLE_VALUE)return {};
    PROCESSENTRY32W entry{sizeof(entry)};
    std::wstring result;
    unsigned found=0;
    for(BOOL more=Process32FirstW(list,&entry);more;more=Process32NextW(list,&entry)){
        if(_wcsicmp(entry.szExeFile,L"clash-verge.exe"))continue;
        DWORD otherSession=0;
        if(!ProcessIdToSessionId(entry.th32ProcessID,&otherSession)||otherSession!=session)continue;
        ++found;
        const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ProcessID);
        if(!process)continue;
        std::wstring path(32768,L'\0');
        DWORD size=static_cast<DWORD>(path.size());
        if(QueryFullProcessImageNameW(process,0,path.data(),&size)){
            path.resize(size);
            if(_wcsicmp(std::filesystem::path(path).filename().c_str(),L"clash-verge.exe")==0)
                result=std::move(path);
        }
        CloseHandle(process);
    }
    CloseHandle(list);
    return found==1?result:std::wstring{};
}
inline bool OpenExistingClashMainWindow(const Item& item){
    const std::wstring name=L"Clash Verge";
    if(item.label.size()<name.size()||
       CompareStringOrdinal(item.label.c_str(),static_cast<int>(name.size()),name.c_str(),
            static_cast<int>(name.size()),TRUE)!=CSTR_EQUAL)return false;
    if(!ClashMainWindowAction())return false;
    const auto program=RunningClashPath();
    if(program.empty())return false;
    SHELLEXECUTEINFOW open{sizeof(open)};
    open.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
    open.lpVerb=L"open";
    open.lpFile=program.c_str();
    const auto directory=std::filesystem::path(program).parent_path();
    open.lpDirectory=directory.c_str();
    open.nShow=SW_SHOWNORMAL;
    return ShellExecuteExW(&open)!=FALSE;
}


// Print the Explorer tray's top-level client, not the toolbar child: Windows
// 10 can return a blank image for the child when the taskbar is hidden, even
// though the top-level taskbar still renders its real notification icons.
// This captures an Explorer-owned window into memory, never the screen.
struct ToolbarArtwork {
    HWND root{};
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    RECT bounds{};
    bool ready=false;
    explicit ToolbarArtwork(HWND window,HDC reference):root(window){
        if(!GetClientRect(root,&bounds)||bounds.right<1||bounds.bottom<1||
            bounds.right>16384||bounds.bottom>16384||
            static_cast<LONGLONG>(bounds.right)*bounds.bottom>16*1024*1024)return;
        if(!SendMessageTimeoutW(root,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,200,nullptr))return;
        dc=CreateCompatibleDC(reference);
        bitmap=CreateCompatibleBitmap(reference,bounds.right,bounds.bottom);
        if(!dc||!bitmap)return;
        previous=SelectObject(dc,bitmap);
        if(!previous||previous==HGDI_ERROR){previous=nullptr;return;}
        PatBlt(dc,0,0,bounds.right,bounds.bottom,BLACKNESS);
        ready=PrintWindow(root,dc,PW_CLIENTONLY)!=FALSE;
    }
    ~ToolbarArtwork(){
        if(previous)SelectObject(dc,previous);
        if(bitmap)DeleteObject(bitmap);
        if(dc)DeleteDC(dc);
    }
    ToolbarArtwork(const ToolbarArtwork&)=delete;
    ToolbarArtwork& operator=(const ToolbarArtwork&)=delete;
};
struct MenuArtwork {
    std::map<HWND,std::unique_ptr<ToolbarArtwork>> bars;
    std::vector<HBITMAP> menuImages;
    ~MenuArtwork(){for(auto bitmap:menuImages)DeleteObject(bitmap);}
    HBITMAP Bitmap(const Item& item){
        const auto root=GetAncestor(item.bar,GA_ROOT);
        // Only sample the taskbar/overflow that owns this enumerated toolbar.
        auto center=item.center;
        if(!root||!ClientToScreen(item.bar,&center)||!ScreenToClient(root,&center))return nullptr;
        const HDC reference=GetDC(nullptr);
        if(!reference)return nullptr;
        auto& cached=bars[root];
        if(!cached)cached=std::make_unique<ToolbarArtwork>(root,reference);
        const auto dpi=GetDpiForWindow(item.bar);
        const int side=std::clamp(MulDiv(16,static_cast<int>(dpi?dpi:96),96),16,64);
        const int x=center.x-side/2,y=center.y-side/2;
        bool captured=false;
        if(cached->ready&&x>=0&&y>=0&&x+side<=cached->bounds.right&&y+side<=cached->bounds.bottom){
            const auto corner=GetPixel(cached->dc,x,y);
            if(corner!=CLR_INVALID){
                for(int row=2;row<side-1&&!captured;row+=2)
                    for(int column=2;column<side-1;++column){
                        const auto pixel=GetPixel(cached->dc,x+column,y+row);
                        if(pixel!=CLR_INVALID&&pixel!=corner){captured=true;break;}
                    }
            }
        }
        // Don't substitute generic or inferred executable icons if Explorer
        // cannot render the actual notification image.
        if(!captured){ReleaseDC(nullptr,reference);return nullptr;}
        const HDC output=CreateCompatibleDC(reference);
        const auto bitmap=CreateCompatibleBitmap(reference,side,side);
        ReleaseDC(nullptr,reference);
        if(!output||!bitmap){
            if(output)DeleteDC(output);
            if(bitmap)DeleteObject(bitmap);
            return nullptr;
        }
        const auto previous=SelectObject(output,bitmap);
        if(!previous||previous==HGDI_ERROR){DeleteDC(output);DeleteObject(bitmap);return nullptr;}
        const bool copied=BitBlt(output,0,0,side,side,cached->dc,x,y,SRCCOPY)!=FALSE;
        SelectObject(output,previous);
        DeleteDC(output);
        if(!copied){DeleteObject(bitmap);return nullptr;}
        menuImages.push_back(bitmap);
        return bitmap;
    }
    void Add(HMENU menu,UINT id,const Item& item){
        if(const auto bitmap=Bitmap(item)){
            MENUITEMINFOW info{sizeof(info)};info.fMask=MIIM_BITMAP;info.hbmpItem=bitmap;
            SetMenuItemInfoW(menu,id,FALSE,&info);
        }
    }
};

inline bool LabelStarts(const std::wstring& value,const wchar_t* app){
    const auto n=wcslen(app);
    if(value.size()<n||CompareStringOrdinal(value.data(),static_cast<int>(n),app,static_cast<int>(n),TRUE)!=CSTR_EQUAL)return false;
    if(value.size()==n)return true;
    const auto next=value[n];
    return next==L' '||next==L'-'||next==L'('||next==L'['||next==L'（'||next==L':'||next==L'：';
}
inline int MessengerIcon(const std::wstring& value){
    if(LabelStarts(value,L"微信")||LabelStarts(value,L"Weixin")||LabelStarts(value,L"WeChat"))return 1;
    if(LabelStarts(value,L"QQ")||LabelStarts(value,L"腾讯QQ")||LabelStarts(value,L"QQNT"))return 2;
    return 0;
}
inline bool DefaultAction(const Item& item){
    IAccessible* accessible=nullptr;
    if(FAILED(AccessibleObjectFromWindow(item.bar,static_cast<DWORD>(OBJID_CLIENT),IID_IAccessible,
          reinterpret_cast<void**>(&accessible)))||!accessible)return false;
    VARIANT child{};child.vt=VT_I4;child.lVal=item.index;
    BSTR label=nullptr;
    const bool valid=accessible->get_accName(child,&label)==S_OK&&label&&item.label==label;
    SysFreeString(label);
    const bool ok=valid&&accessible->accDoDefaultAction(child)==S_OK;
    accessible->Release();
    return ok;
}
inline DWORD WallpaperProcess(const Item& item) {
    constexpr wchar_t label[]=L"Wallpaper Engine";
    constexpr auto length=static_cast<int>(ARRAYSIZE(label)-1);
    if(item.label.size()<length||
       CompareStringOrdinal(item.label.c_str(),length,label,length,TRUE)!=CSTR_EQUAL)return false;
    const HWND owner=FindWindowW(L"WPETrayWindow",nullptr);
    DWORD pid=0;
    if(!owner||!GetWindowThreadProcessId(owner,&pid)||!pid)return false;
    const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process)return false;
    wchar_t path[MAX_PATH+1]{};DWORD count=ARRAYSIZE(path);
    const bool ok=QueryFullProcessImageNameW(process,0,path,&count)!=FALSE;
    CloseHandle(process);
    const wchar_t* filename=wcsrchr(path,L'\\');
    if(!ok||!filename)return false;
    return (!_wcsicmp(filename+1,L"wallpaper32.exe")||!_wcsicmp(filename+1,L"wallpaper64.exe"))?pid:0;
}
inline bool DoubleActivation(const std::wstring& label,bool toggle=false){
    static std::mutex guard;
    static std::set<std::wstring> preferences;
    std::lock_guard<std::mutex> lock(guard);
    if(toggle && !preferences.erase(label))preferences.insert(label);
    return preferences.count(label)!=0;
}
// Explorer's classic toolbar exposes a button's private data pointer. Treat
// the known classic notification record prefix as optional: validate the
// actual toolbar hit, registered icon rectangle, callback layout and owner
// before dispatching. Never send mouse coordinates back to the toolbar,
// whose hot item can change while a hidden taskbar is being transitioned.
struct TrayEndpoint {
    HWND owner=nullptr;
    DWORD pid=0;
    UINT id=0,message=0,version=0;
    POINT anchor{};
};
inline std::optional<TrayEndpoint> UniqueVerifiedMessengerEndpoint(const std::vector<TrayEndpoint>& matches){
    std::optional<TrayEndpoint> result;
    for(const auto& match:matches){
        if(!result){result=match;continue;}
        if(result->owner!=match.owner||result->pid!=match.pid||result->id!=match.id||
           result->message!=match.message||result->version!=match.version)return std::nullopt;
    }
    return result; // The same native icon may appear in both tray toolbars.
}
struct CallbackWords {WPARAM w=0;LPARAM l=0;};
inline bool SupportedCallback(UINT version,UINT id,UINT message){
    return (version==0||version==NOTIFYICON_VERSION||version==NOTIFYICON_VERSION_4)&&
           (version!=NOTIFYICON_VERSION_4||id<=0xffffu)&&message>=WM_USER&&message<=0xffffu;
}
inline CallbackWords EncodeCallback(const TrayEndpoint& target,UINT event){
    if(target.version==NOTIFYICON_VERSION_4)
        return {MAKEWPARAM(target.anchor.x,target.anchor.y),MAKELPARAM(event,target.id)};
    return {target.id,static_cast<LPARAM>(event)};
}
// The classic tray can have a valid accessible item but no usable
// screen hit. Permit its stable button record only for the already verified
// messenger chat frame and its exact Qt/Electron notification window.
inline bool HiddenMessengerGeometry(HWND tray,const Item& item,HWND verifiedFrame){
    if(!verifiedFrame||!IsWindow(verifiedFrame)||!MessengerIcon(item.label))return false;
    return TrayGeometryHidden(tray,item.bar);
}
inline bool ExactMessengerTrayWindow(HWND trayWindow,HWND verifiedFrame,int kind){
    DWORD framePid=0,ownerPid=0;
    const auto frameThread=GetWindowThreadProcessId(verifiedFrame,&framePid);
    const auto ownerThread=GetWindowThreadProcessId(trayWindow,&ownerPid);
    if(!framePid||framePid!=ownerPid||!frameThread||!ownerThread||
       trayWindow==verifiedFrame||IsWindowVisible(trayWindow)||GetWindow(trayWindow,GW_OWNER))return false;
    wchar_t name[96]{};
    if(!GetClassNameW(trayWindow,name,ARRAYSIZE(name)))return false;
    if(kind==2)return wcscmp(name,L"Electron_NotifyIconHostWindow")==0;
    const std::wstring_view type{name},suffix=L"WxTrayIconMessageWindowClass";
    return kind==1&&frameThread==ownerThread&&type.substr(0,2)==L"Qt"&&type.size()>suffix.size()&&type.substr(type.size()-suffix.size())==suffix;
}
inline bool SameAccessibleTrayLabel(const std::wstring& expected,const wchar_t* name){
    if(!name)return false;
    std::wstring normalized{name};
    // Gather() replaces tooltip line breaks with spaces. Revalidate the
    // same normalized label (QQ exposes a multiline notification tooltip).
    for(auto& ch:normalized)if(ch<L' ')ch=L' ';
    return normalized==expected;
}
inline bool ExactQqTrayWindow(HWND trayWindow,const std::function<bool(DWORD)>& expectedOwner){
    DWORD pid=0;
    if(!expectedOwner||!IsWindow(trayWindow)||!GetWindowThreadProcessId(trayWindow,&pid)||!pid||
       IsWindowVisible(trayWindow)||GetWindow(trayWindow,GW_OWNER))return false;
    wchar_t cls[96]{};
    return GetClassNameW(trayWindow,cls,ARRAYSIZE(cls))&&wcscmp(cls,L"Electron_NotifyIconHostWindow")==0&&expectedOwner(pid);
}
inline std::optional<TrayEndpoint> ResolveEndpoint(const Item& item,HWND verifiedMessengerFrame=nullptr,
    const std::function<bool(DWORD)>& verifiedQqOwner={}){
    wchar_t cls[64]{};
    const auto tray=FindWindowW(L"Shell_TrayWnd",nullptr);
    const auto area=tray?FindWindowExW(tray,nullptr,L"TrayNotifyWnd",nullptr):nullptr;
    const auto overflow=FindWindowW(L"NotifyIconOverflowWindow",nullptr);
    if(!tray||!item.bar||!GetClassNameW(item.bar,cls,ARRAYSIZE(cls))||
       wcscmp(cls,L"ToolbarWindow32")||GetDlgCtrlID(item.bar)!=1504||
       (!(area&&IsChild(area,item.bar))&&!(overflow&&IsChild(overflow,item.bar))))return std::nullopt;
    DWORD pid=0,explorer=0;GetWindowThreadProcessId(item.bar,&pid);GetWindowThreadProcessId(tray,&explorer);
    if(!pid||pid!=explorer)return std::nullopt;
    // Revalidate the accessible item before reading the toolbar record.
    IAccessible* acc=nullptr;
    if(FAILED(AccessibleObjectFromWindow(item.bar,static_cast<DWORD>(OBJID_CLIENT),IID_IAccessible,
          reinterpret_cast<void**>(&acc)))||!acc)return std::nullopt;
    VARIANT child{};child.vt=VT_I4;child.lVal=item.index;
    BSTR label=nullptr;LONG x=0,y=0,w=0,h=0,count=0;
    const int messengerKind=MessengerIcon(item.label);
    const bool exactMessenger=verifiedMessengerFrame&&IsWindow(verifiedMessengerFrame)&&messengerKind;
    const bool exactQq=messengerKind==2&&static_cast<bool>(verifiedQqOwner);
    const bool stableRecord=exactMessenger||exactQq;
    const bool hiddenGeometry=(exactQq&&TrayGeometryHidden(tray,item.bar))||HiddenMessengerGeometry(tray,item,verifiedMessengerFrame);
    const bool located=SUCCEEDED(acc->accLocation(&x,&y,&w,&h,child))&&w>0&&h>0;
    const bool valid=acc->get_accName(child,&label)==S_OK&&SameAccessibleTrayLabel(item.label,label)&&
        (located||(exactQq&&hiddenGeometry))&&SUCCEEDED(acc->get_accChildCount(&count));
    SysFreeString(label);acc->Release();
    if(!valid||item.index<1||item.index>count)return std::nullopt;
    POINT screen{x+w/2,y+h/2},point=screen;
    if(!located){
        point=item.center;screen=point;
        if(!ClientToScreen(item.bar,&screen))return std::nullopt;
    }else if(!ScreenToClient(item.bar,&point))return std::nullopt;
    const auto exactOwner=[&](HWND owner){
        return (!exactMessenger||ExactMessengerTrayWindow(owner,verifiedMessengerFrame,messengerKind))&&
            (!exactQq||ExactQqTrayWindow(owner,verifiedQqOwner));
    };
    const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_READ|PROCESS_VM_WRITE,FALSE,pid);
    if(!process)return std::nullopt;
    BOOL localWow=FALSE,remoteWow=FALSE;
    if(!IsWow64Process(GetCurrentProcess(),&localWow)||!IsWow64Process(process,&remoteWow)||localWow!=remoteWow){
        CloseHandle(process);return std::nullopt;
    }
    // A timed-out cross-process message may still consume its scratch buffer.
    // Keep that one tiny allocation until Explorer exits and stop using the
    // private toolbar metadata on that Explorer process rather than risking UAF.
    static std::atomic<DWORD> timedOutPid{};
    if(timedOutPid.load()==pid){CloseHandle(process);return std::nullopt;}
    const auto memory=VirtualAllocEx(process,nullptr,sizeof(TBBUTTON)>sizeof(POINT)?sizeof(TBBUTTON):sizeof(POINT),
        MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if(!memory){CloseHandle(process);return std::nullopt;}
    bool timeout=false;
    const auto send=[&](UINT msg,WPARAM wp,LPARAM lp,DWORD_PTR& value){
        if(SendMessageTimeoutW(item.bar,msg,wp,lp,SMTO_ABORTIFHUNG|SMTO_BLOCK,200,&value))return true;
        timeout=true;timedOutPid.store(pid);return false;
    };
    std::optional<TrayEndpoint> result;
    DWORD_PTR buttons=0,hit=0,retrieved=0;
    SIZE_T copied=0;
    TBBUTTON button{};
    // Known prefix of the classic tray data. No arbitrary memory scans.
    struct TrayRecord {HWND owner;UINT id,message;DWORD state,version;};
    TrayRecord record{};
    if(stableRecord)hit=static_cast<DWORD_PTR>(item.index-1);
    if(send(TB_BUTTONCOUNT,0,0,buttons)&&buttons==static_cast<DWORD_PTR>(count)&&
       (stableRecord||(WriteProcessMemory(process,memory,&point,sizeof(point),&copied)&&copied==sizeof(point)&&
       send(TB_HITTEST,0,reinterpret_cast<LPARAM>(memory),hit)&&hit==static_cast<DWORD_PTR>(item.index-1)))&&
       send(TB_GETBUTTON,hit,reinterpret_cast<LPARAM>(memory),retrieved)&&retrieved&&
       ReadProcessMemory(process,memory,&button,sizeof(button),&copied)&&copied==sizeof(button)&&
       button.dwData&&ReadProcessMemory(process,reinterpret_cast<const void*>(button.dwData),&record,sizeof(record),&copied)&&copied==sizeof(record)&&
       IsWindow(record.owner)&&SupportedCallback(record.version,record.id,record.message)){
        DWORD ownerPid=0,session=0,ownerSession=0;
        GetWindowThreadProcessId(record.owner,&ownerPid);
        NOTIFYICONIDENTIFIER id{};id.cbSize=sizeof(id);id.hWnd=record.owner;id.uID=record.id;
        RECT icon{};
        if(ownerPid&&ProcessIdToSessionId(GetCurrentProcessId(),&session)&&ProcessIdToSessionId(ownerPid,&ownerSession)&&
           session==ownerSession){
            const bool iconRect=SUCCEEDED(Shell_NotifyIconGetRect(&id,&icon))&&!IsRectEmpty(&icon);
            if(!stableRecord){
                if(iconRect&&PtInRect(&icon,screen))
                    result=TrayEndpoint{record.owner,ownerPid,record.id,record.message,record.version,screen};
            }else if((iconRect||hiddenGeometry)&&exactOwner(record.owner)){
                // Re-read the same index and its accessible label to reject
                // tray reordering or a stale button when coordinates are stale.
                DWORD_PTR countAgain=0,retrievedAgain=0;
                TBBUTTON again{};TrayRecord recordAgain{};
                if(send(TB_BUTTONCOUNT,0,0,countAgain)&&countAgain==buttons&&
                   send(TB_GETBUTTON,hit,reinterpret_cast<LPARAM>(memory),retrievedAgain)&&retrievedAgain&&
                   ReadProcessMemory(process,memory,&again,sizeof(again),&copied)&&copied==sizeof(again)&&
                   again.dwData==button.dwData&&again.idCommand==button.idCommand&&
                   ReadProcessMemory(process,reinterpret_cast<const void*>(again.dwData),&recordAgain,sizeof(recordAgain),&copied)&&copied==sizeof(recordAgain)&&
                   recordAgain.owner==record.owner&&recordAgain.id==record.id&&
                   recordAgain.message==record.message&&recordAgain.version==record.version&&
                   exactOwner(recordAgain.owner)){
                    IAccessible* fresh=nullptr;
                    if(SUCCEEDED(AccessibleObjectFromWindow(item.bar,static_cast<DWORD>(OBJID_CLIENT),IID_IAccessible,
                          reinterpret_cast<void**>(&fresh)))&&fresh){
                        BSTR name=nullptr;
                        const bool sameLabel=fresh->get_accName(child,&name)==S_OK&&SameAccessibleTrayLabel(item.label,name);
                        SysFreeString(name);fresh->Release();
                        if(sameLabel){
                            if(iconRect)screen={(icon.left+icon.right)/2,(icon.top+icon.bottom)/2};
                            result=TrayEndpoint{record.owner,ownerPid,record.id,record.message,record.version,screen};
                        }
                    }
                }
            }
        }
    }
    if(!timeout)VirtualFreeEx(process,memory,0,MEM_RELEASE);
    CloseHandle(process);
    return result;
}
inline bool DeliverCallback(const TrayEndpoint& endpoint,UINT event){
    DWORD pid=0;GetWindowThreadProcessId(endpoint.owner,&pid);
    if(!pid||pid!=endpoint.pid||!SupportedCallback(endpoint.version,endpoint.id,endpoint.message))return false;
    const auto words=EncodeCallback(endpoint,event);
    return PostMessageW(endpoint.owner,endpoint.message,words.w,words.l)!=FALSE;
}
inline bool ProcessMatchesMessenger(DWORD pid,int kind){
    const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process)return false;
    std::wstring path(32768,L'\0');DWORD size=static_cast<DWORD>(path.size());
    const bool queried=QueryFullProcessImageNameW(process,0,path.data(),&size)!=FALSE;
    CloseHandle(process);if(!queried)return false;path.resize(size);
    const auto file=std::filesystem::path(path).filename().wstring();
    if(kind==2)return !_wcsicmp(file.c_str(),L"QQ.exe")||!_wcsicmp(file.c_str(),L"QQNT.exe");
    if(kind!=1||(_wcsicmp(file.c_str(),L"Weixin.exe")&&_wcsicmp(file.c_str(),L"WeChat.exe")))return false;
    const auto parent=std::filesystem::path(path).parent_path();
    return std::any_of(parent.begin(),parent.end(),[](const auto& p){return !_wcsicmp(p.c_str(),L"Tencent");});
}
// Electron QQ uses a native single-click release; Qt Weixin uses one double-click.
template<typename Deliver>
bool MessengerActivationEvents(int kind,Deliver deliver){
    if(kind==2)return deliver(WM_LBUTTONDOWN)&&deliver(WM_LBUTTONUP);
    return kind==1&&deliver(WM_LBUTTONDBLCLK);
}
inline bool ActivateVerifiedMessenger(const Item& selected,const std::function<bool(DWORD)>& expectedOwner){
    const auto items=Read();
    if(std::count_if(items.begin(),items.end(),[&](const auto& item){return item.label==selected.label;})!=1)return false;
    for(const auto& item:items)if(item.label==selected.label){
        const auto target=ResolveEndpoint(item);
        if(!target||!expectedOwner||!expectedOwner(target->pid))return false;
        AllowSetForegroundWindow(target->pid);
        return MessengerActivationEvents(MessengerIcon(item.label),[&](UINT event){return DeliverCallback(*target,event);});
    }
    return false;
}
// Keep the existing explicit tray-menu gestures, unrelated to automatic
// Dock messenger recovery. Only messenger activation uses verified callbacks.
inline bool PostActivation(HWND toolbar,LPARAM pt,bool right,bool twice){
    const WPARAM button=right?MK_RBUTTON:MK_LBUTTON;
    const UINT down=right?WM_RBUTTONDOWN:twice?WM_LBUTTONDBLCLK:WM_LBUTTONDOWN;
    const UINT up=right?WM_RBUTTONUP:WM_LBUTTONUP;
    return PostMessageW(toolbar,WM_MOUSEMOVE,0,pt)&&PostMessageW(toolbar,down,button,pt)&&
           PostMessageW(toolbar,WM_MOUSEMOVE,button,pt)&&PostMessageW(toolbar,up,0,pt)&&
           PostMessageW(toolbar,WM_MOUSELEAVE,0,0);
}
inline bool Activate(const Item& selected,bool right,bool twice=false,POINT* shellAnchor=nullptr) {
    // Shell buttons can be reordered while the panel is open. Never use stale coordinates.
    const auto items=Read();
    const auto unique=std::count_if(items.begin(),items.end(),[&](const auto& i){return i.label==selected.label;})==1;
    for(const auto& item:items) {
        if(item.label!=selected.label||(!unique&&(item.bar!=selected.bar||item.index!=selected.index)))continue;
        const auto pt=MAKELPARAM(item.center.x,item.center.y);
        if(shellAnchor){*shellAnchor=item.center;ClientToScreen(item.bar,shellAnchor);}
        DWORD pid=0;GetWindowThreadProcessId(item.bar,&pid);
        if(pid)AllowSetForegroundWindow(pid);
        if(!right&&!twice&&OpenExistingClashMainWindow(item))return true;
        if(right)return PostActivation(item.bar,pt,true,false);
        // The explicit own entry in Ayu's flyout is an intentional open,
        // unlike an Explorer coordinate-based callback from another icon.
        if(unique&&item.label==L"阿虞桌面"){
            const auto own=FindWindowW(lume::window_ids::TrayClass,nullptr);
            DWORD ownerPid=0;GetWindowThreadProcessId(own,&ownerPid);
            if(own&&ownerPid==GetCurrentProcessId())
                return PostMessageW(own,lume::window_ids::TrayOpenMessage,0,0)!=FALSE;
        }
        if(const auto kind=MessengerIcon(item.label))
            return ActivateVerifiedMessenger(item,[kind](DWORD pid){return ProcessMatchesMessenger(pid,kind);});
        // Tray-only apps commonly implement double-click but ignore single
        // activation. Never forward a second action after a successful invoke.
        if(twice||WallpaperProcess(item)||LabelStarts(item.label,L"Steam")||
           LabelStarts(item.label,L"Epic Games Launcher")||LabelStarts(item.label,L"阿虞桌面"))
            return PostActivation(item.bar,pt,false,true);
        if(DefaultAction(item))return true;
        return PostActivation(item.bar,pt,false,false);
    }
    return false;
}

inline constexpr wchar_t FlyoutClass[]=L"QingyuTrayMenu117";
inline constexpr UINT_PTR OutsideTimer=1;
inline std::atomic<HWND> flyoutWindow{};
inline bool CloseFlyout(){
    const auto window=flyoutWindow.load();
    return window&&PostMessageW(window,WM_CLOSE,0,0)!=FALSE;
}

struct Flyout {
    std::vector<Item> items;
    MenuArtwork artwork;
    std::vector<HBITMAP> bitmaps;
    HWND window=nullptr,list=nullptr;
    HFONT font=nullptr;
    WNDPROC listProc=nullptr;
    int rowHeight=27, headerHeight=31, padding=8, pressed=-1, rightPressed=-1;
    bool contextOpen=false,leftDown=false;
    ULONGLONG contextStarted=0;
    POINT menuAnchor{},shellAnchor{};
    bool menuAligned=false;
    DWORD knownMenuOwner=0;
    HWND movedPopup=nullptr;
    unsigned moveAttempts=0;
    std::vector<HWND> existingMenus;
    void PaintRow(const DRAWITEMSTRUCT& d) const {
        if(d.itemID>=items.size())return;
        const bool selected=(d.itemState&ODS_SELECTED)!=0;
        FillRect(d.hDC,&d.rcItem,GetSysColorBrush(selected?COLOR_HIGHLIGHT:COLOR_MENU));
        const auto bitmap=bitmaps[d.itemID];
        if(bitmap){
            BITMAP shape{};
            if(GetObjectW(bitmap,sizeof(shape),&shape)){
                const auto source=CreateCompatibleDC(d.hDC);
                if(source){
                    const auto before=SelectObject(source,bitmap);
                    if(before&&before!=HGDI_ERROR){
                        const int side=std::min(rowHeight-4,padding*2+2);
                        const int x=d.rcItem.left+padding,y=(d.rcItem.top+d.rcItem.bottom-side)/2;
                        StretchBlt(d.hDC,x,y,side,side,source,0,0,shape.bmWidth,shape.bmHeight,SRCCOPY);
                        SelectObject(source,before);
                    }
                    DeleteDC(source);
                }
            }
        }
        if(font)SelectObject(d.hDC,font);
        SetBkMode(d.hDC,TRANSPARENT);
        SetTextColor(d.hDC,GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_MENUTEXT));
        RECT text=d.rcItem;text.left+=padding*4;text.right-=padding;
        if(DoubleActivation(items[d.itemID].label)){
            RECT badge=text;badge.left=badge.right-padding*4;
            DrawTextW(d.hDC,L"双击",-1,&badge,DT_SINGLELINE|DT_VCENTER|DT_RIGHT);
            text.right=badge.left-padding;
        }
        DrawTextW(d.hDC,items[d.itemID].label.c_str(),-1,&text,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
        if(d.itemState&ODS_FOCUS)DrawFocusRect(d.hDC,&d.rcItem);
    }
    int Hit(LPARAM point) const {
        const auto hit=SendMessageW(list,LB_ITEMFROMPOINT,0,point);
        return HIWORD(hit)||LOWORD(hit)>=items.size()?-1:LOWORD(hit);
    }
    void Choose(int index,bool right,const POINT* screen=nullptr){
        if(index<0||static_cast<size_t>(index)>=items.size())return;
        if(right){
            // Explorer gives the notification owner the foreground for its
            // menu. Don't dismiss this independent flyout on that focus loss.
            contextOpen=true;
            contextStarted=GetTickCount64();
            leftDown=false;menuAligned=false;
            movedPopup=nullptr;moveAttempts=0;
            knownMenuOwner=WallpaperProcess(items[index]);
            if(screen)menuAnchor=*screen;
            else{
                RECT row{};
                SendMessageW(list,LB_GETITEMRECT,index,reinterpret_cast<LPARAM>(&row));
                menuAnchor={row.left+padding,(row.top+row.bottom)/2};
                ClientToScreen(list,&menuAnchor);
            }
            existingMenus.clear();
            EnumWindows([](HWND popup,LPARAM data)->BOOL{
                if(tray_handoff::NativeMenu(popup)&&IsWindowVisible(popup))
                    reinterpret_cast<std::vector<HWND>*>(data)->push_back(popup);
                return TRUE;
            },reinterpret_cast<LPARAM>(&existingMenus));
            tray_handoff::Start(window);
            if(!Activate(items[index],true,false,&shellAnchor)){
                contextOpen=false;
                tray_handoff::Stop(window);
            }
            return;
        }
        const auto& label=items[index].label;
        const bool unique=std::count_if(items.begin(),items.end(),[&](const auto& entry){return entry.label==label;})==1;
        const bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
        const bool twice=unique?DoubleActivation(label,shift):shift;
        if(!Activate(items[index],false,twice))return;
        DestroyWindow(window);
    }
    void AlignNativeMenu(){
        if(menuAligned||moveAttempts>=4||GetTickCount64()-contextStarted>1700)return;
        struct Search { const Flyout& self; HWND menu; RECT bounds; bool atClick; } search{*this,nullptr,{},false};
        // A native popup can have a hidden owner that never became the
        // foreground. Discover only new native menus at the old icon anchor.
        EnumWindows([](HWND popup,LPARAM data)->BOOL{
            if(!tray_handoff::NativeMenu(popup)||!IsWindowVisible(popup))return TRUE;
            auto& s=*reinterpret_cast<Search*>(data);
            const auto& old=s.self.existingMenus;
            if(std::find(old.begin(),old.end(),popup)!=old.end())return TRUE;
            RECT r{};
            if(!GetWindowRect(popup,&r)||IsRectEmpty(&r))return TRUE;
            const int margin=MulDiv(44,static_cast<int>(GetDpiForWindow(popup)),96);
            if(s.self.movedPopup&&s.self.movedPopup!=popup)return TRUE;
            DWORD pid=0;GetWindowThreadProcessId(popup,&pid);
            const bool known=s.self.knownMenuOwner&&pid==s.self.knownMenuOwner;
            if(s.self.knownMenuOwner&&!known)return TRUE;
            auto relation=tray_handoff::ClassifyMenuAnchor(r,s.self.shellAnchor,s.self.menuAnchor,margin);
            if(relation==tray_handoff::MenuAnchor::Unrelated&&!known&&!s.self.movedPopup){
                // Explorer may keep the actual toolbar beyond the work area
                // when the taskbar is hidden. Windows clamps native popups.
                MONITORINFO source{sizeof(source)};
                if(!GetMonitorInfoW(MonitorFromPoint(s.self.shellAnchor,MONITOR_DEFAULTTONEAREST),&source))return TRUE;
                const auto& work=source.rcWork;
                const POINT clipped{std::clamp(s.self.shellAnchor.x,work.left,work.right),
                                    std::clamp(s.self.shellAnchor.y,work.top,work.bottom)};
                relation=tray_handoff::ClassifyMenuAnchor(r,clipped,s.self.menuAnchor,margin);
                if(relation==tray_handoff::MenuAnchor::Unrelated)return TRUE;
            }
            s.atClick=relation==tray_handoff::MenuAnchor::AlreadyThere;
            s.menu=popup;s.bounds=r;return FALSE;
        },reinterpret_cast<LPARAM>(&search));
        if(!search.menu)return;
        tray_handoff::TrackPopup(window,search.menu);
        if(search.atClick){menuAligned=true;return;}
        const auto& r=search.bounds;
        const auto width=r.right-r.left,height=r.bottom-r.top;
        MONITORINFO monitor{sizeof(monitor)};
        if(!GetMonitorInfoW(MonitorFromPoint(menuAnchor,MONITOR_DEFAULTTONEAREST),&monitor))return;
        const auto& work=monitor.rcWork;
        const auto target=tray_handoff::MenuOrigin(menuAnchor,work,width,height);
        const auto x=target.x,y=target.y;
        if(r.left==x&&r.top==y){menuAligned=true;return;}
        movedPopup=search.menu;
        ++moveAttempts;
        // Placement only: do not forward input to, resize, activate, or
        // reorder the application menu.
        SetWindowPos(search.menu,nullptr,x,y,0,0,
            SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOSIZE|SWP_ASYNCWINDOWPOS);
    }
    void WatchContext(){
        if(!contextOpen)return;
        AlignNativeMenu();
        const bool down=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
        const bool pressedOutside=down&&!leftDown;
        leftDown=down;
        if(!pressedOutside || GetTickCount64()-contextStarted<350)return;
        POINT p{};RECT r{};
        if(!GetCursorPos(&p)||!GetWindowRect(window,&r)||PtInRect(&r,p))return;
        GUITHREADINFO state{sizeof(state)};
        if(GetGUIThreadInfo(0,&state)&&(state.flags&(GUI_INMENUMODE|GUI_POPUPMENUMODE|GUI_SYSTEMMENUMODE)))return;
        DestroyWindow(window);
    }
    static LRESULT CALLBACK ListProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
        const auto self=reinterpret_cast<Flyout*>(GetWindowLongPtrW(GetParent(hwnd),GWLP_USERDATA));
        if(!self||!self->listProc)return DefWindowProcW(hwnd,msg,wp,lp);
        switch(msg){
        case WM_LBUTTONDOWN:
            self->pressed=self->Hit(lp);
            if(self->pressed>=0){
                SetFocus(hwnd);SetCapture(hwnd);SendMessageW(hwnd,LB_SETCURSEL,self->pressed,0);
            }
            return 0;
        case WM_LBUTTONUP:{
            const int row=self->Hit(lp),previous=self->pressed;
            self->pressed=-1;
            if(GetCapture()==hwnd)ReleaseCapture();
            if(row==previous)self->Choose(row,false);
            return 0;
        }
        case WM_CAPTURECHANGED:self->pressed=self->rightPressed=-1;break;
        case WM_RBUTTONDOWN:
            self->rightPressed=self->Hit(lp);
            return 0;
        case WM_RBUTTONUP:{
            const int row=self->Hit(lp),previous=self->rightPressed;
            self->rightPressed=-1;
            if(row<0||row!=previous)return 0;
            SendMessageW(hwnd,LB_SETCURSEL,row,0);
            POINT screen{static_cast<short>(LOWORD(lp)),static_cast<short>(HIWORD(lp))};
            if(ClientToScreen(hwnd,&screen))self->Choose(row,true,&screen);
            else self->Choose(row,true);
            return 0;
        }
        case WM_CONTEXTMENU: // Keyboard context menu (Shift+F10 or menu key).
            if(lp==static_cast<LPARAM>(-1))self->Choose(static_cast<int>(SendMessageW(hwnd,LB_GETCURSEL,0,0)),true);
            return 0;
        case WM_KEYDOWN:
            if(wp==VK_ESCAPE){DestroyWindow(self->window);return 0;}
            if(wp==VK_RETURN||wp==VK_SPACE){
                self->Choose(static_cast<int>(SendMessageW(hwnd,LB_GETCURSEL,0,0)),false);return 0;
            }
            break;
        }
        return CallWindowProcW(self->listProc,hwnd,msg,wp,lp);
    }
    static LRESULT CALLBACK Owner(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
        auto self=reinterpret_cast<Flyout*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<Flyout*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->window=hwnd;
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(!self)return DefWindowProcW(hwnd,msg,wp,lp);
        switch(msg){
        case WM_MEASUREITEM:reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=self->rowHeight;return TRUE;
        case WM_DRAWITEM:self->PaintRow(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT paint{};BeginPaint(hwnd,&paint);RECT client{};GetClientRect(hwnd,&client);
            FillRect(paint.hdc,&client,GetSysColorBrush(COLOR_MENU));
            if(self->font)SelectObject(paint.hdc,self->font);
            SetBkMode(paint.hdc,TRANSPARENT);SetTextColor(paint.hdc,GetSysColor(COLOR_MENUTEXT));
            RECT text{self->padding,0,client.right-self->padding,self->headerHeight};
            DrawTextW(paint.hdc,L"系统托盘   右键菜单 · Shift+左键切换双击",-1,&text,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
            EndPaint(hwnd,&paint);return 0;
        }
        case WM_ACTIVATE:
            if(LOWORD(wp)==WA_INACTIVE&&!self->contextOpen&&self->list&&IsWindowVisible(hwnd))
                PostMessageW(hwnd,WM_CLOSE,0,0);
            return 0;
        case WM_SETFOCUS:if(self->list)SetFocus(self->list);return 0;
        case WM_TIMER:if(wp==OutsideTimer)self->WatchContext();return 0;
        case WM_CLOSE:DestroyWindow(hwnd);return 0;
        case WM_NCDESTROY:
            tray_handoff::Stop(hwnd);
            flyoutWindow.store(nullptr);self->window=nullptr;
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
            break;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
};
inline bool Show(POINT at,UINT align){
    Flyout state;
    state.items=Read();
    if(state.items.empty())return false;
    // Keep ownership of the exact artwork for every row for the whole flyout.
    for(const auto& item:state.items)state.bitmaps.push_back(state.artwork.Bitmap(item));
    MONITORINFO mon{sizeof(mon)};
    if(!GetMonitorInfoW(MonitorFromPoint(at,MONITOR_DEFAULTTONEAREST),&mon))return false;
    WNDCLASSW wc{};wc.lpfnWndProc=Flyout::Owner;wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=FlyoutClass;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
    const auto window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,wc.lpszClassName,L"\u7cfb\u7edf\u6258\u76d8",
        WS_POPUP|WS_BORDER,at.x,at.y,1,1,nullptr,nullptr,wc.hInstance,&state);
    if(!window)return false;
    const auto dpi=GetDpiForWindow(window);
    const auto px=[dpi](int n){return MulDiv(n,static_cast<int>(dpi?dpi:96),96);};
    state.rowHeight=px(27);state.headerHeight=px(32);state.padding=px(8);
    state.font=CreateFontW(-px(13),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    const auto& work=mon.rcWork;
    const int rows=std::max(1,std::min(14,(static_cast<int>(work.bottom-work.top)-state.headerHeight-4)/state.rowHeight));
    const int clientWidth=std::min(px(306),std::max(2,static_cast<int>(work.right-work.left)-4));
    const int listHeight=std::min(rows,static_cast<int>(state.items.size()))*state.rowHeight;
    state.list=CreateWindowExW(0,L"LISTBOX",nullptr,WS_CHILD|WS_VISIBLE|WS_VSCROLL|LBS_NOTIFY|
        LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT|LBS_DISABLENOSCROLL,
        0,state.headerHeight,clientWidth,listHeight,window,nullptr,wc.hInstance,nullptr);
    if(!state.list){DestroyWindow(window);if(state.font)DeleteObject(state.font);return false;}
    state.listProc=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(state.list,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(Flyout::ListProc)));
    if(state.font)SendMessageW(state.list,WM_SETFONT,reinterpret_cast<WPARAM>(state.font),FALSE);
    SendMessageW(state.list,LB_SETITEMHEIGHT,0,state.rowHeight);
    for(const auto& item:state.items)SendMessageW(state.list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.label.c_str()));
    SendMessageW(state.list,LB_SETCURSEL,0,0);
    RECT frame{0,0,clientWidth,state.headerHeight+listHeight};
    AdjustWindowRectExForDpi(&frame,WS_POPUP|WS_BORDER,FALSE,WS_EX_TOOLWINDOW|WS_EX_TOPMOST,dpi?dpi:96);
    const int width=frame.right-frame.left,height=frame.bottom-frame.top;
    const int x=align&TPM_CENTERALIGN?at.x-width/2:align&TPM_RIGHTALIGN?at.x-width:at.x;
    const int y=align&TPM_VCENTERALIGN?at.y-height/2:align&TPM_BOTTOMALIGN?at.y-height:at.y;
    flyoutWindow.store(window);
    SetWindowPos(window,HWND_TOPMOST,std::clamp(x,static_cast<int>(work.left),std::max(static_cast<int>(work.left),static_cast<int>(work.right)-width)),
        std::clamp(y,static_cast<int>(work.top),std::max(static_cast<int>(work.top),static_cast<int>(work.bottom)-height)),width,height,SWP_SHOWWINDOW);
    SetForegroundWindow(window);SetFocus(state.list);
    SetTimer(window,OutsideTimer,40,nullptr);
    MSG message{};
    while(state.window&&GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
    if(state.window)DestroyWindow(state.window);
    if(state.font)DeleteObject(state.font);
    return true;
}
}
