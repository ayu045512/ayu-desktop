#include "apps/shell/organizer_session.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/organizer/organizer_view.h"
#include "platform/windows/organizer/organizer_icons.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/widget_ui/widget_layer_order.h"
#include "platform/windows/lume_window_ids.h"
#include "unique_test_directory.h"
#include "vendor/nlohmann/json.hpp"
#include <objbase.h>
#include "platform/windows/organizer/desktop_archive.h"
#include <windowsx.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <system_error>
#include <string>
#include <vector>

namespace {
using namespace lume;
using namespace platform::windows;
using ui::PageCommand;
constexpr int StripWidth=260,StripHeight=44;

void Check(bool value,const char* description){
    if(!value)throw std::runtime_error(description);
}
struct Files final:settings::IFileStore {
    std::map<std::string,std::string> values;
    bool failWrites=false;
    DWORD writeDelay=0;
    bool Read(const std::string& path,std::string& out)const override{
        const auto found=values.find(path);if(found==values.end())return false;out=found->second;return true;
    }
    bool Exists(const std::string& path)const override{return values.count(path)!=0;}
    bool Write(const std::string& path,const std::string& value)override{
        if(writeDelay)Sleep(writeDelay);
        if(failWrites)return false;values[path]=value;return true;
    }
    bool Rename(const std::string& from,const std::string& to)override{
        if(failWrites||!Exists(from))return false;values[to]=values[from];values.erase(from);return true;
    }
    bool Remove(const std::string& path)override{values.erase(path);return true;}
};
void Pump(){
    MSG message{};
    while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
}
void PumpFor(DWORD milliseconds){
    const auto deadline=GetTickCount64()+milliseconds;
    while(GetTickCount64()<deadline){Pump();Sleep(20);}
    Pump();
}
void WaitForIcons(){
    const auto deadline=GetTickCount64()+8000;
    while(OrganizerIconCache::ActiveWorkers()!=0&&GetTickCount64()<deadline){
        Pump();MsgWaitForMultipleObjects(0,nullptr,FALSE,20,QS_ALLINPUT);
    }
    Pump();Check(OrganizerIconCache::ActiveWorkers()==0,"isolated organizer icon workers shut down");
}
void Size(HWND window,int width,int height,const char* description){
    RECT bounds{};Check(window&&GetWindowRect(window,&bounds),"organizer window exists");
    const auto dpi=static_cast<int>(GetDpiForWindow(window));
    const int actualWidth=MulDiv(bounds.right-bounds.left,96,dpi?dpi:96);
    const int actualHeight=MulDiv(bounds.bottom-bounds.top,96,dpi?dpi:96);
    if(actualWidth!=width||actualHeight!=height){
        std::cerr<<description<<": expected "<<width<<'x'<<height<<", got "<<actualWidth<<'x'<<actualHeight<<'\n';
        Check(false,description);
    }
}
const organizer::Collection& Host(const shell::OrganizerSession& session){
    const auto* host=organizer::Find(session.Snapshot(),organizer::DefaultCollectionId);
    Check(host!=nullptr,"default collection remains present");return *host;
}
void WaitForStrip(HWND window){
    const auto deadline=GetTickCount64()+1500;
    const auto height=MulDiv(StripHeight,GetDpiForWindow(window),96);
    RECT rect{};
    while(GetClientRect(window,&rect)&&rect.bottom!=height&&GetTickCount64()<deadline)PumpFor(16);
    Size(window,StripWidth,StripHeight,"the closing transition settles at the compact HWND size");
}
nlohmann::json Snapshot(const shell::OrganizerSession& session){return nlohmann::json::parse(OrganizerUtf8(session.State()));}
void Command(HWND window,UINT command){SendMessageW(window,WM_COMMAND,command,0);Pump();}
LPARAM Point(HWND window,float x,float y){
    const auto dpi=static_cast<int>(GetDpiForWindow(window));
    return MAKELPARAM(MulDiv(static_cast<int>(x),dpi?dpi:96,96),MulDiv(static_cast<int>(y),dpi?dpi:96,96));
}
void Click(HWND window,float x,float y,bool focus=true){
    if(focus)SetFocus(window);
    const auto point=Point(window,x,y);
    SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,point);
    SendMessageW(window,WM_LBUTTONUP,0,point);Pump();
}
void Wheel(HWND window,float x,float y,int detents){
    const auto client=Point(window,x,y);POINT screen{GET_X_LPARAM(client),GET_Y_LPARAM(client)};
    ClientToScreen(window,&screen);
    SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(WHEEL_DELTA*detents)),MAKELPARAM(screen.x,screen.y));Pump();
}
void LoseFocus(HWND window){
    // Exercise the actual focus-loss handler without moving the system cursor
    // or activating any existing user application.
    SetFocus(nullptr);SendMessageW(window,WM_KILLFOCUS,0,0);Pump();WaitForStrip(window);
}
void ClickStripPart(shell::OrganizerSession& session,OrganizerHit::Kind kind,bool focus=true){
    const auto& collection=Host(session);
    for(int y=2;y<StripHeight-2;y+=3)for(int x=2;x<StripWidth-2;x+=3){
        if(HitOrganizer(StripWidth,StripHeight,collection,static_cast<float>(x),static_cast<float>(y)).kind==kind){
            Click(session.Handle(),static_cast<float>(x),static_cast<float>(y),focus);return;
        }
    }
    Check(false,"collapsed strip exposes the expected title/header hit area");
}
organizer::State Seed(const std::filesystem::path& item,int width,int height){
    auto state=organizer::Defaults();auto& collection=state.collections.front();collection.enabled=true;
    collection.bounds=organizer::Bounds{80,80,width,height};
    collection.items.push_back({"12345678-1234-1234-1234-123456789001",item.u8string(),organizer::DisplayName(item.u8string(),organizer::ItemKind::File),organizer::ItemKind::File});
    return state;
}
void SaveSeed(Files& files,const std::string& path,const organizer::State& state){
    Check(organizer::Encode(state,files.values[path]),"isolated organizer seed encodes");
}
void CheckStored(Files& files,const std::string& path,organizer::Mode mode,int width,int height){
    organizer::Store reader(files,OrganizerPathKey);const auto loaded=reader.Load(path);
    const auto* collection=organizer::Find(loaded.value,organizer::DefaultCollectionId);
    Check(loaded.state==organizer::LoadState::Loaded&&collection&&collection->mode==mode&&collection->bounds&&
        collection->bounds->width==width&&collection->bounds->height==height,
        "stored mode and original expanded dimensions survive the strip transition");
}
// Read the submitted layered foreground, including its one-alpha hit pane.
// The HWND already occupies its final bounds throughout the reveal.
int PaintedHeight(HWND window){
    RECT r{};Check(GetClientRect(window,&r)!=FALSE,"read organizer client");
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=r.right;info.bmiHeader.biHeight=-r.bottom;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    void* bits=nullptr;const auto dc=CreateCompatibleDC(nullptr);
    const auto dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    Check(dc&&dib&&bits,"allocate organizer frame readback");
    const auto old=SelectObject(dc,dib);
    SendMessageW(window,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);GdiFlush();
    const auto* pixels=static_cast<const std::uint32_t*>(bits);
    int height=r.bottom;
    while(height>0&&(pixels[(height-1)*r.right+r.right/3]>>24)==0)--height;
    SelectObject(dc,old);DeleteObject(dib);DeleteDC(dc);
    return height;
}
std::vector<unsigned char> HeaderInk(HWND window,const RECT* screenCrop=nullptr){
    RECT r{};Check(GetClientRect(window,&r)!=FALSE,"read organizer header client");
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=r.right;info.bmiHeader.biHeight=-r.bottom;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    void* bits=nullptr;const auto dc=CreateCompatibleDC(nullptr);
    const auto dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    Check(dc&&dib&&bits,"allocate header frame readback");
    const auto old=SelectObject(dc,dib);
    SendMessageW(window,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);GdiFlush();
    const auto* pixels=static_cast<const std::uint32_t*>(bits);
    const int dpi=GetDpiForWindow(window);
    POINT origin{};ClientToScreen(window,&origin);
    const auto width=screenCrop?screenCrop->right-screenCrop->left:std::min(r.right,static_cast<LONG>(MulDiv(210,dpi,96)));
    const auto height=screenCrop?screenCrop->bottom-screenCrop->top:std::min(r.bottom,static_cast<LONG>(MulDiv(44,dpi,96)));
    const auto ox=screenCrop?screenCrop->left-origin.x:0L,oy=screenCrop?screenCrop->top-origin.y:0L;
    std::vector<unsigned char> ink;ink.reserve(width*height);
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){
        const auto px=x+ox,py=y+oy;
        const auto p=px>=0&&px<r.right&&py>=0&&py<r.bottom?pixels[py*r.right+px]:0;
        ink.push_back((p>>24)>180&&(p&255)>180&&((p>>8)&255)>180&&((p>>16)&255)>180);
    }
    SelectObject(dc,old);DeleteObject(dib);DeleteDC(dc);return ink;
}
void UnfoldFrames(const std::filesystem::path& item){
    Files files;const std::string path="unfold-frames.json";auto state=Seed(item,420,392);
    state.collections.front().title=u8"桌面";
    const std::string tab="12345678-1234-1234-1234-123456789002";
    Check(organizer::CreateCollection(state,tab,u8"文件")==organizer::Change::Changed&&
        organizer::MergeGroup(state,tab,organizer::DefaultCollectionId)==organizer::Change::Changed,
        "native fold frame fixture uses two real groups");
    organizer::ActivateTab(state,organizer::DefaultCollectionId,organizer::DefaultCollectionId);
    for(auto& c:state.collections)c.mode=organizer::Mode::Collapsed;
    SaveSeed(files,path,state);
    shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files);
    Check(session.Restore(),"unfold frame fixture restores");const auto window=session.Handle();
    Check((GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_NOACTIVATE)!=0,"organizer shelf opts out of implicit native activation");
    const int compact=PaintedHeight(window);
    const auto foldedInk=HeaderInk(window);
    const auto saved=files.values.at(path);
    BOOL animations=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
    SendMessageW(window,WM_KEYDOWN,VK_SPACE,0);
    RECT expanded{};GetClientRect(window,&expanded);
    const int first=PaintedHeight(window);
    if(animations){
        Check(first==compact,"opening starts with only the folded strip painted and interactive");
        const auto firstInk=HeaderInk(window);Check(firstInk.size()==foldedInk.size(),"header crop remains same size");
        std::size_t difference=0,inkCount=0;
        for(std::size_t i=0;i<firstInk.size();++i){difference+=firstInk[i]!=foldedInk[i];inkCount+=foldedInk[i]!=0;}
        std::fprintf(stderr,"Header ink=%zu delta=%zu limit=%zu\n",inkCount,difference,std::max<std::size_t>(30,inkCount/12));
        const int sampleW=std::min<LONG>(expanded.right,MulDiv(210,GetDpiForWindow(window),96));
        auto extent=[&](const auto& ink){int n=0,l=10000,t=10000,r=0,b=0;for(size_t k=0;k<ink.size();++k)if(ink[k]){
            ++n;const int x=static_cast<int>(k)%sampleW,y=static_cast<int>(k)/sampleW;l=std::min(l,x);t=std::min(t,y);r=std::max(r,x);b=std::max(b,y);}
            std::fprintf(stderr,"Ink pixels %d extent %d,%d-%d,%d\n",n,l,t,r,b);};
        extent(foldedInk);extent(firstInk);
        Check(inkCount>20&&difference<=std::max<std::size_t>(30,inkCount/12),
              "real grouped header glyphs do not jump on the first expansion frame");
        bool intermediate=false;const auto deadline=GetTickCount64()+1500;
        while(GetTickCount64()<deadline){
            Pump();const int current=PaintedHeight(window);
            if(current>compact&&current<expanded.bottom)intermediate=true;
            if(current==expanded.bottom)break;
            Sleep(8);
        }
        Check(intermediate,"opening presents an intermediate body size");
    }else Check(first==expanded.bottom,"reduced motion immediately presents the final body");
    Check(PaintedHeight(window)==expanded.bottom&&files.values.at(path)==saved,
        "temporary animation reaches full height without a preference write");
    SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);
    if(animations){
        Check(PaintedHeight(window)==expanded.bottom,"closing starts from the presented full panel");
        int middle=expanded.bottom;const auto deadline=GetTickCount64()+1500;
        do{PumpFor(16);middle=PaintedHeight(window);}while(middle==expanded.bottom&&GetTickCount64()<deadline);
        Check(middle>compact&&middle<expanded.bottom,"closing renders an intermediate frame");
        SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);
        Check(PaintedHeight(window)==middle,"reopening mid-close retains the presented frame");
        SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);
        Check(PaintedHeight(window)==middle,"reversing an opening starts at its current frame");
    }else Check(PaintedHeight(window)==compact,"reduced motion immediately closes the panel");
    WaitForStrip(window);
    Check(PaintedHeight(window)==compact,"an interrupted opening stays folded after queued ticks");
    SetFocus(nullptr);Pump(); // Drain the previous interaction's posted CheckFocus before the new click.
    ClickStripPart(session,OrganizerHit::Kind::Title,false);
    Check(GetFocus()!=window,"ordinary title mouse click opens without claiming desktop keyboard focus");
    PumpFor(420);
    Check(PaintedHeight(window)==expanded.bottom,"passive mouse opening still reaches full size");
    SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);WaitForStrip(window);
    files.writeDelay=380; // Slower than the entire fold animation, without touching real storage.
    SendMessageW(window,WM_COMMAND,5,0);
    files.writeDelay=0;
    Check(PaintedHeight(window)==(animations?compact:expanded.bottom),"persistent unfold uses the same reveal");
    CheckStored(files,path,organizer::Mode::Expanded,420,392);
    if(animations){
        constexpr UINT_PTR MotionTimer=43105;
        SendMessageW(window,WM_TIMER,MotionTimer,0);
        const auto afterSlowSave=PaintedHeight(window);
        Check(afterSlowSave>compact&&afterSlowSave<expanded.bottom,"slow save does not skip the reveal");
        Sleep(380); // Simulate a blocked UI after the first animation frame as well.
        SendMessageW(window,WM_TIMER,MotionTimer,0);
        const auto afterPause=PaintedHeight(window);
        Check(afterPause>afterSlowSave&&afterPause<expanded.bottom,"a delayed tick resumes rather than skipping the reveal");
    }
    PumpFor(500);
    SendMessageW(window,WM_COMMAND,4,0);
    CheckStored(files,path,organizer::Mode::Collapsed,420,392);
    Check(PaintedHeight(window)==(animations?expanded.bottom:compact),"menu fold follows the same return transition");
    WaitForStrip(window);
    session.Shutdown();WaitForIcons();
}

// Observe every size commit *inside* the native resize notification, rather
// than only after Configure() has returned and repaired a displaced bitmap.
struct EdgeFoldProbe{
    HWND hwnd{};WNDPROC previous{};RECT crop{};std::vector<unsigned char> expected;
    unsigned commits=0,wrong=0;
    static EdgeFoldProbe* instance;
    explicit EdgeFoldProbe(HWND h):hwnd(h){
        GetWindowRect(h,&crop);const auto dpi=GetDpiForWindow(h);
        crop.right=crop.left+MulDiv(210,dpi,96);crop.bottom=crop.top+MulDiv(44,dpi,96);
        expected=HeaderInk(h,&crop);
        instance=this;previous=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(h,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(Procedure)));
        Check(previous!=nullptr,"observe organizer native size commits");
    }
    ~EdgeFoldProbe(){if(IsWindow(hwnd))SetWindowLongPtrW(hwnd,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(previous));instance=nullptr;}
    static LRESULT CALLBACK Procedure(HWND h,UINT msg,WPARAM w,LPARAM l){
        const auto p=instance;
        if(msg==WM_SIZE&&p&&p->hwnd==h){
            // The new rectangle is live when WM_SIZE arrives. The header
            // must already have been rendered relative to its new origin.
            ++p->commits;
            const auto ink=HeaderInk(h,&p->crop);
            std::size_t diff=0,count=0;
            for(std::size_t i=0;i<ink.size();++i){diff+=ink[i]!=p->expected[i];count+=p->expected[i]!=0;}
            if(count<20||diff>std::max<std::size_t>(30,count/12))++p->wrong;
        }
        return CallWindowProcW(p->previous,h,msg,w,l);
    }
};
EdgeFoldProbe* EdgeFoldProbe::instance=nullptr;
void EdgeFoldFrames(const std::filesystem::path& item){
    Files files;const std::string path="edge-fold-frames.json";auto state=Seed(item,420,392);
    const std::string tab="12345678-1234-1234-1234-123456789002";
    state.collections.front().title=u8"\u684c\u9762";
    Check(organizer::CreateCollection(state,tab,u8"\u6587\u4ef6")==organizer::Change::Changed&&
          organizer::MergeGroup(state,tab,organizer::DefaultCollectionId)==organizer::Change::Changed,"edge fixture groups");
    organizer::ActivateTab(state,organizer::DefaultCollectionId,organizer::DefaultCollectionId);
    MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
    Check(GetMonitorInfoW(MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY),&monitor)!=FALSE,"edge fixture workarea");
    for(auto& c:state.collections){
        c.mode=organizer::Mode::Collapsed;
        c.bounds=organizer::Bounds{monitor.rcWork.right-StripWidth,monitor.rcWork.bottom-StripHeight,420,392};
    }
    SaveSeed(files,path,state);
    shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files);
    Check(session.Restore(),"edge fixture restores");const auto h=session.Handle();
    BOOL animations=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
    if(animations){
        EdgeFoldProbe probe(h);
        const auto checkInk=[&]{
            const auto ink=HeaderInk(h,&probe.crop);
            std::size_t diff=0,count=0;
            for(std::size_t i=0;i<ink.size();++i){diff+=ink[i]!=probe.expected[i];count+=probe.expected[i]!=0;}
            Check(count>20&&diff<=std::max<std::size_t>(30,count/12),"screen crop header stays at its original location at each boundary");
        };
        for(int i=0;i<3;++i){
            SendMessageW(h,WM_COMMAND,5,0);
            RECT expanded{};GetWindowRect(h,&expanded);
            Check(expanded.left<probe.crop.left&&expanded.top<probe.crop.top,"expanded HWND must move left and up to fit the work area");
            checkInk();
            PumpFor(400);
            SendMessageW(h,WM_COMMAND,4,0);
            WaitForStrip(h);
            checkInk();
        }
        std::cout<<"edge size notifications "<<probe.commits<<", displaced header frames "<<probe.wrong<<'\n';
        // UpdateLayeredWindow may commit the geometry without WM_SIZE. In
        // that case the boundary crop and rectangle checks above still run.
        Check(probe.wrong==0,"no standalone resize exposed an old header bitmap");
    }
    session.Shutdown();WaitForIcons();
}
void SingleCollection(const std::filesystem::path& item,int width,int height){
    Files files;const std::string path="single-"+std::to_string(width)+".json";
    SaveSeed(files,path,Seed(item,width,height));unsigned opened=0;
    const auto open=[&](HWND,const std::wstring&){++opened;return true;};
    {
        shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files,open);
        Check(session.Restore()&&session.Running(),"custom-size organizer restores");
        const HWND window=session.Handle();Size(window,width,height,"existing custom dimensions stay unchanged");
        const auto expandedLayout=LayoutOrganizer(static_cast<float>(width),static_cast<float>(height),Host(session),{});
        Check(expandedLayout.filters.size()==5,"category row");
        const auto game=expandedLayout.filters[3];
        Check(HitOrganizer(static_cast<float>(width),static_cast<float>(height),Host(session),game.x+3,game.y+4,{}).kind==OrganizerHit::Kind::Category,"game filter hit");
        const auto fold=expandedLayout.fold;
        Check(fold.x>expandedLayout.search.x+expandedLayout.search.width,"fold separated from search");
        Click(window,fold.x+14,fold.y+14);WaitForStrip(window);
        Check(Host(session).mode==organizer::Mode::Collapsed,"chevron click folds collection");
        ClickStripPart(session,OrganizerHit::Kind::FoldButton);PumpFor(500);
        Check(Host(session).mode==organizer::Mode::Expanded,"second click restores collection");
        Size(window,width,height,"chevron restores saved size");
        Command(window,4);WaitForStrip(window);
        Check(Host(session).mode==organizer::Mode::Collapsed,"command 4 enables folding");
        Size(window,StripWidth,StripHeight,"folding uses a 260 by 44 title strip");
        session.DropHoverForTest(organizer::DefaultCollectionId,POINT{24,20},true);
        session.DropHoverForTest(organizer::DefaultCollectionId,POINT{24,20},false);
        PumpFor(550);
        Size(window,StripWidth,StripHeight,"quick drop enter/leave cancels pending expansion");
        SetFocus(nullptr);const auto priorFocus=GetFocus();
        session.DropHoverForTest(organizer::DefaultCollectionId,POINT{24,20},true);
        PumpFor(200);
        Size(window,StripWidth,StripHeight,"short drop hover does not expand the compact strip");
        PumpFor(400);
        Size(window,width,height,"sustained drop hover temporarily expands the compact strip");
        Check(GetFocus()==priorFocus,"drop hover expansion does not take keyboard focus");
        session.DropHoverForTest(organizer::DefaultCollectionId,POINT{24,20},false);
        Pump();WaitForStrip(window);
        Size(window,StripWidth,StripHeight,"leaving a drop hover refolds the temporary strip");
        const auto state=Snapshot(session);
        Check(state.at("mode")=="collapsed"&&state.at("width")==StripWidth&&state.at("height")==StripHeight,
            "host snapshot reports the exact collapsed geometry");
        CheckStored(files,path,organizer::Mode::Collapsed,width,height);
        const auto saved=files.values.at(path);
        for(const auto part:{OrganizerHit::Kind::Title,OrganizerHit::Kind::Header}){
            ClickStripPart(session,part);
            Size(window,width,height,"clicking the strip temporarily restores saved expanded dimensions");
            Check(Host(session).mode==organizer::Mode::Collapsed&&files.values.at(path)==saved,
                "temporary opening does not persist an expanded mode or overwrite geometry");
            LoseFocus(window);Size(window,StripWidth,StripHeight,"focus loss refolds the temporary window");
        }
        files.failWrites=true;Command(window,5);
        Check(Host(session).mode==organizer::Mode::Collapsed&&Snapshot(session).at("error")=="save"&&files.values.at(path)==saved,
            "failed unfolding save rolls back stored mode and file");
        Size(window,StripWidth,StripHeight,"failed unfolding also restores actual collapsed size");
        files.failWrites=false;Command(window,5);
        Check(Host(session).mode==organizer::Mode::Expanded,"command 5 disables folding");
        Size(window,width,height,"unfolding restores the custom dimensions");
        const auto expandedSaved=files.values.at(path);
        files.failWrites=true;Command(window,4);
        Check(Host(session).mode==organizer::Mode::Expanded&&files.values.at(path)==expandedSaved&&Snapshot(session).at("error")=="save",
            "failed folding save rolls back to expanded state");
        Size(window,width,height,"failed folding also restores actual expanded dimensions");
        files.failWrites=false;
        const auto oldScale=Host(session).iconScale;
        for(const auto command:{150u,160u,200u,220u})Command(window,command);
        Check(Host(session).iconScale==oldScale&&files.values.at(path)==expandedSaved,"removed context-menu icon-size commands are inert");
        const auto scale=static_cast<PageCommand>(static_cast<int>(PageCommand::OrganizerIconScaleFirst)+23);
        const auto reply=session.HandlePage(scale);
        Check(reply&&nlohmann::json::parse(OrganizerUtf8(*reply)).value("saved",false)&&Host(session).iconScale==73,
            "the settings-page icon-size command remains functional");
        const auto savedWithoutMarker=files.values.at(path);
        Command(window,234);
        Check(files.values.at(path)==savedWithoutMarker,"retired color commands are inert");
        Command(window,6);Command(window,4);
        Check(Host(session).layout==organizer::Layout::List&&Host(session).mode==organizer::Mode::Collapsed,"folding preserves list mode");
        Command(window,7);
        Check(Host(session).layout==organizer::Layout::Icons&&Host(session).mode==organizer::Mode::Collapsed,"choosing icons preserves folding");
        Command(window,5);
        Check(Host(session).layout==organizer::Layout::Icons&&Host(session).mode==organizer::Mode::Expanded,"unfolding preserves icon layout");
        Command(window,4);CheckStored(files,path,organizer::Mode::Collapsed,width,height);
        session.Shutdown();WaitForIcons();Check(!IsWindow(window),"single organizer releases its window");
    }
    {
        shell::OrganizerSession reopened(GetModuleHandleW(nullptr),path,{},[]{},&files,open);
        Check(Host(reopened).mode==organizer::Mode::Collapsed&&reopened.Restore(),"folding remains enabled after session recreation");
        Size(reopened.Handle(),StripWidth,StripHeight,"recreated session restores the title strip");
        Command(reopened.Handle(),5);Size(reopened.Handle(),width,height,"recreated session restores the saved expanded size");
        Check(Host(reopened).items.size()==1&&Host(reopened).iconScale==73&&Host(reopened).accent==organizer::Accent::None,
            "folding and restart retain contents, settings-page icon scale and marker color");
        reopened.Shutdown();WaitForIcons();
    }
    Check(opened==0,"title-strip interactions never launch the referenced file");
}
OrganizerViewState GroupView(const organizer::State& state){
    OrganizerViewState view;const auto tabs=organizer::Tabs(state,organizer::DefaultCollectionId);
    const auto* active=organizer::ActiveTab(state,organizer::DefaultCollectionId);
    for(std::size_t index=0;index<tabs.size();++index){view.tabs.push_back(OrganizerWide(tabs[index]->title));if(tabs[index]==active)view.activeTab=index;}
    return view;
}
unsigned organizerLayerMenuCount=0,organizerLayerChoice=0;
LRESULT CALLBACK OrganizerLayerMenuFixture(int code,WPARAM wp,LPARAM lp){
    if(code==HCBT_CREATEWND){
        const auto created=reinterpret_cast<const CBT_CREATEWNDW*>(lp);
        const auto cls=created&&created->lpcs?created->lpcs->lpszClass:nullptr;
        if(cls&&!IS_INTRESOURCE(cls)&&lstrcmpW(cls,window_ids::WidgetMenuClass)==0){
            const auto menu=reinterpret_cast<HWND>(wp);
            PostMessageW(menu,WM_KEYDOWN,VK_HOME,0);
            if(++organizerLayerMenuCount==1){
                // Normal host menu: display, create, material, settings, lock,
                // layer, close, archive operations and create group.
                for(unsigned i=0;i<5;++i)PostMessageW(menu,WM_KEYDOWN,VK_DOWN,0);
                PostMessageW(menu,WM_KEYDOWN,VK_RIGHT,0);
            }else{
                for(unsigned i=0;i<organizerLayerChoice;++i)PostMessageW(menu,WM_KEYDOWN,VK_DOWN,0);
                PostMessageW(menu,WM_KEYDOWN,VK_RETURN,0);
            }
        }
    }
    return CallNextHookEx(nullptr,code,wp,lp);
}
void CALLBACK CancelOrganizerLayerMenu(HWND,UINT,UINT_PTR,DWORD){
    EnumThreadWindows(GetCurrentThreadId(),[](HWND h,LPARAM)->BOOL{
        wchar_t c[80]{};GetClassNameW(h,c,80);
        if(lstrcmpW(c,window_ids::WidgetMenuClass)==0)PostMessageW(h,WM_KEYDOWN,VK_ESCAPE,0);
        return TRUE;
    },0);
}
void CheckOrganizerLayerMenu(HWND window){
    using namespace widget_layers;
    auto allowed=std::move(menuAllowed);auto apply=std::move(menuApply);
    struct RestoreHooks{
        std::function<bool(HWND)> allowed;std::function<bool(HWND,UINT)> apply;
        ~RestoreHooks(){menuAllowed=std::move(allowed);menuApply=std::move(apply);}
    } reset{std::move(allowed),std::move(apply)};
    menuAllowed=[&](HWND owner){return owner==window&&AdjustableLegacy(owner,2);};
    UINT observed=0;menuApply=[&](HWND owner,UINT command){if(owner!=window)return false;observed=command;return true;};
    RECT r{};GetWindowRect(window,&r);
    const UINT commands[]{Up,Down,Top,Bottom};
    for(unsigned i=0;i<4;++i){
        organizerLayerMenuCount=0;organizerLayerChoice=i;observed=0;
        const HHOOK hook=SetWindowsHookExW(WH_CBT,OrganizerLayerMenuFixture,nullptr,GetCurrentThreadId());
        Check(hook!=nullptr,"install private basket menu keyboard fixture");
        const auto timer=SetTimer(nullptr,0,1200,CancelOrganizerLayerMenu);
        const auto result=LumeWidgetMenu::ShowOrganizer(window,{r.left+10,r.top+12},false,false,false,false);
        if(timer)KillTimer(nullptr,timer);UnhookWindowsHookEx(hook);
        Check(result==0&&observed==commands[i]&&organizerLayerMenuCount==2,"real Organizer layer submenu dispatches each of four commands");
    }
}
void GroupAndNewCollection(const std::filesystem::path& item){
    Files files;const std::string path="groups.json";auto state=Seed(item,520,400);
    state.collections.front().title="Tab 1";
    for(unsigned index=2;index<=8;++index){
        const auto id="12345678-1234-1234-1234-12345678900"+std::to_string(index);
        Check(organizer::CreateCollection(state,id,"Tab "+std::to_string(index))==organizer::Change::Changed,"group fixture creates tabs");
        Check(organizer::MergeGroup(state,id,organizer::DefaultCollectionId)==organizer::Change::Changed,"group fixture joins tabs without cursor input");
    }
    organizer::ActivateTab(state,organizer::DefaultCollectionId,organizer::DefaultCollectionId);
    SaveSeed(files,path,state);unsigned opened=0;
    shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files,[&](HWND,const std::wstring&){++opened;return true;});
    Check(session.Restore()&&session.Running(),"tab group restores");
    const auto window=session.Handle();Command(window,4);WaitForStrip(window);
    Check(std::all_of(session.Snapshot().collections.begin(),session.Snapshot().collections.end(),[](const auto& collection){
        return collection.mode==organizer::Mode::Collapsed;
    }),"folding mode propagates to grouped tabs");
    auto view=GroupView(session.Snapshot());
    auto layout=LayoutOrganizer(StripWidth,StripHeight,*organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId),view);
    Check(layout.tabs.size()==8&&layout.maxTabScroll>0&&layout.cells.empty(),"folded groups render scrollable tabs without item cells");
    const auto second=layout.tabs[1];
    const float secondX=std::min(second.x+second.width/2,layout.tabStrip.x+layout.tabStrip.width-4);
    const float tabY=layout.tabStrip.y+layout.tabStrip.height/2;
    Check(HitOrganizer(StripWidth,StripHeight,*organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId),secondX,tabY,view).kind==OrganizerHit::Kind::Tab,
        "second compact tab has a visible hit region");
    const auto secondId=organizer::Tabs(session.Snapshot(),organizer::DefaultCollectionId)[1]->id;
    Click(window,secondX,tabY);
    Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==secondId,"single compact-tab click activates the selected tab");
    Size(window,520,400,"compact-tab click also temporarily expands the group");
    LoseFocus(window);Size(window,StripWidth,StripHeight,"group folds again after focus leaves");
    const auto hoverPosition=Point(window,layout.tabs[0].x+30,tabY);
    session.DropHoverForTest(organizer::DefaultCollectionId,POINT{GET_X_LPARAM(hoverPosition),GET_Y_LPARAM(hoverPosition)},true);
    PumpFor(600);
    Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==organizer::DefaultCollectionId,
        "drop hover over another compact tab selects that target");
    Size(window,520,400,"drop hover over a compact tab opens its saved expanded dimensions");
    session.DropHoverForTest(organizer::DefaultCollectionId,{},false);Pump();WaitForStrip(window);
    Size(window,StripWidth,StripHeight,"leaving the tab drop target refolds the group");
    const auto selectedBefore=organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id;
    Wheel(window,layout.tabStrip.x+30,tabY,-8);
    Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==selectedBefore,
        "scrolling compact tabs alone preserves the active tab");
    Size(window,StripWidth,StripHeight,"tab-wheel scrolling does not expand the strip");
    Click(window,layout.tabStrip.x+30,tabY);
    Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id!=organizer::DefaultCollectionId,
        "wheel scrolling exposes a later tab at the left edge");
    Size(window,520,400,"a scrolled compact tab still expands to the saved group size");
    LoseFocus(window);Command(window,5);
    const auto originalCount=session.Snapshot().collections.size();Command(window,3);
    Check(session.Snapshot().collections.size()==originalCount+1,"new collection command creates one box");
    const auto& created=session.Snapshot().collections.back();
    Check(created.parent.empty()&&created.mode==organizer::Mode::Expanded&&created.bounds&&created.bounds->width==260&&created.bounds->height==680,
        "new boxes default to 260 by 680 expanded geometry");
    Size(session.Handle(created.id),260,680,"new collection window uses the new defaults");
    Size(window,520,400,"creating a box does not resize the existing customized group");
    Check(Host(session).items.size()==1&&opened==0,"group folding, scrolling and creation retain original items without opening them");
    namespace layers=widget_layers;
    const auto newWindow=session.Handle(created.id);
    Check(newWindow&&newWindow!=window&&layers::Scope(window)==glass_scope::ForInstance(glass_scope::Organizer,static_cast<uint32_t>(Host(session).glassSlot))&&
        layers::Scope(newWindow)==glass_scope::ForInstance(glass_scope::Organizer,static_cast<uint32_t>(created.glassSlot))&&
        layers::Scope(window)!=layers::Scope(newWindow)&&layers::AdjustableLegacy(window,2)&&layers::AdjustableLegacy(newWindow,2),
        "actual independent basket hosts receive distinct persistent adjustable shelf scopes");
    const auto beforeLayerMenu=files.values;
    CheckOrganizerLayerMenu(newWindow);
    Check(files.values==beforeLayerMenu&&Host(session).items.size()==1&&opened==0&&std::filesystem::is_regular_file(item),
        "component layer menu never modifies archive, collection preferences or fixture files");
    session.Shutdown();WaitForIcons();
}
unsigned requestedMenuRow=1;
LRESULT CALLBACK ConfirmGroupDeletion(int code,WPARAM wp,LPARAM lp){
    const auto window=reinterpret_cast<HWND>(wp);
    if(code==HCBT_CREATEWND){
        const auto created=reinterpret_cast<const CBT_CREATEWNDW*>(lp);
        const auto cls=created&&created->lpcs?created->lpcs->lpszClass:nullptr;
        if(cls&&!IS_INTRESOURCE(cls)&&lstrcmpW(cls,window_ids::WidgetMenuClass)==0){
            // The inactive tab opens its existing two-row group menu.
            PostMessageW(window,WM_KEYDOWN,VK_HOME,0);
            for(unsigned i=0;i<requestedMenuRow;++i)PostMessageW(window,WM_KEYDOWN,VK_DOWN,0);
            PostMessageW(window,WM_KEYDOWN,VK_RETURN,0);
            PostMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);
        }
    }else if(code==HCBT_ACTIVATE){
        wchar_t cls[32]{};
        if(GetClassNameW(window,cls,32)&&lstrcmpW(cls,L"#32770")==0)
            PostMessageW(window,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(window,IDOK)));
    }
    return CallNextHookEx(nullptr,code,wp,lp);
}
void RenameAndDragGroup(const std::filesystem::path& item){
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: seed\n";
    Files files;const std::string path="groups-management.json";auto state=Seed(item,520,400);
    state.collections.front().title="Tab one";
    const std::string two="12345678-1234-1234-1234-123456789002",three="12345678-1234-1234-1234-123456789003";
    for(const auto& id:{two,three})Check(organizer::CreateCollection(state,id,id==two?"Tab two":"Tab three")==organizer::Change::Changed&&
        organizer::MergeGroup(state,id,organizer::DefaultCollectionId)==organizer::Change::Changed,"merge three tabs for group management");
    organizer::ActivateTab(state,organizer::DefaultCollectionId,organizer::DefaultCollectionId);
    // Deletion must preserve the file reference from a nonempty group.
    auto entry=state.collections.front().items.front();state.collections.front().items.clear();
    organizer::Find(state,three)->items.push_back(entry);
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: encode\n";
    SaveSeed(files,path,state);
    {
        shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files,[](HWND,const std::wstring&){return true;});
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: restore\n";
        Check(session.Restore(),"group management fixture restores");const auto window=session.Handle();
        const auto view=GroupView(session.Snapshot());
        const auto layout=LayoutOrganizer(520,400,*organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId),view);
        Check(layout.tabs.size()==3,"three visible draggable tabs");
        const auto tabY=layout.tabStrip.y+layout.tabStrip.height/2;
        const auto from=Point(window,layout.tabs[2].x+layout.tabs[2].width/2,tabY);
        const auto to=Point(window,layout.tabs[1].x+layout.tabs[1].width/5,tabY);
        RECT before{},after{};GetWindowRect(window,&before);
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: drag down\n";
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,from);
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: drag move\n";
        SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,to);
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: drag up\n";
        SendMessageW(window,WM_LBUTTONUP,0,to);
        GetWindowRect(window,&after);
        Check(EqualRect(&before,&after),"dragging a tab does not move the organizer window");
        auto tabs=organizer::Tabs(session.Snapshot(),organizer::DefaultCollectionId);
        Check(tabs.size()==3&&tabs[1]->id==three&&tabs[2]->id==two,"immediate drag reorders tabs without a long press");
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: rename command\n";
        Command(window,LumeWidgetMenu::OrganizerRenameGroup);
        const auto editor=GetFocus();
        Check(editor&&GetWindow(editor,GW_OWNER)==window&&GetPropW(editor,L"LumeOrganizerEditor"),"rename command opens native edit control");
        SendMessageW(editor,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"Renamed tab"));
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: rename commit\n";
        SendMessageW(editor,WM_KEYDOWN,VK_RETURN,0);Pump();
        Check(organizer::Find(session.Snapshot(),organizer::DefaultCollectionId)->title=="Renamed tab","rename saves title");
        session.Shutdown();WaitForIcons();
    }
    {
        shell::OrganizerSession reopened(GetModuleHandleW(nullptr),path,{},[]{},&files,[](HWND,const std::wstring&){return true;});
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: reopen\n";
        Check(reopened.Restore(),"group management fixture reopens");
        const auto tabs=organizer::Tabs(reopened.Snapshot(),organizer::DefaultCollectionId);
        Check(tabs.size()==3&&tabs[0]->title=="Renamed tab"&&tabs[1]->id==three&&tabs[2]->id==two,
            "group title and order both persist across reopening");
        const auto hwnd=reopened.Handle();const auto view=GroupView(reopened.Snapshot());
        const auto layout=LayoutOrganizer(520,400,*organizer::ActiveTab(reopened.Snapshot(),organizer::DefaultCollectionId),view);
        const auto tab=layout.tabs[1];const auto click=Point(hwnd,tab.x+tab.width*.5f,tab.y+tab.height*.5f);
        POINT screen{GET_X_LPARAM(click),GET_Y_LPARAM(click)};
        Check(ClientToScreen(hwnd,&screen)!=FALSE,"map inactive tab to existing context menu coordinates");
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: install dialog hook\n";
        const auto hook=SetWindowsHookExW(WH_CBT,ConfirmGroupDeletion,nullptr,GetCurrentThreadId());
        Check(hook!=nullptr,"observe organizer confirmation dialog");
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: delete command\n";
        SendMessageW(hwnd,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(screen.x,screen.y));
        if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"group test: delete returned\n";
        UnhookWindowsHookEx(hook);
        const auto& retained=organizer::Find(reopened.Snapshot(),organizer::DefaultCollectionId)->items;
        Check(!organizer::Find(reopened.Snapshot(),three)&&retained.size()==1&&retained.front().path==item.u8string()&&
            std::filesystem::is_regular_file(item),"existing tab menu deletes the inactive group and retains its reference and original file");
        reopened.Shutdown();WaitForIcons();
    }
    std::cout<<"PASS group rename, immediate drag reorder, persistence and non-destructive deletion\n";
}
void FilterManagement(const std::filesystem::path& item){
    Files files;const std::string path="filter-management.json";auto state=Seed(item,420,392);
    const std::string other="12345678-1234-1234-1234-123456789099";
    Check(organizer::CreateCollection(state,other,"Second")==organizer::Change::Changed&&
          organizer::MergeGroup(state,other,organizer::DefaultCollectionId)==organizer::Change::Changed,"attach second tab");
    organizer::ActivateTab(state,organizer::DefaultCollectionId,organizer::DefaultCollectionId);
    SaveSeed(files,path,state);
    shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files);
    Check(session.Restore(),"restore lower filter fixture");const auto window=session.Handle();
    RECT bounds{};Check(GetWindowRect(window,&bounds)!=FALSE,"read actual lower filter window bounds");
    const auto dpi=static_cast<int>(GetDpiForWindow(window));
    const auto width=MulDiv(bounds.right-bounds.left,96,dpi?dpi:96),height=MulDiv(bounds.bottom-bounds.top,96,dpi?dpi:96);
    const auto layout=[&]{ OrganizerViewState view;view.filterGroups=Host(session).filterGroups;return LayoutOrganizer(static_cast<float>(width),static_cast<float>(height),Host(session),view); };
    const auto point=[&](const auto& r){return Point(window,r.x+r.width*.5f,r.y+r.height*.5f);};
    const auto menu=[&](std::size_t slot,unsigned row){
        const auto at=point(layout().filters.at(slot));POINT screen{GET_X_LPARAM(at),GET_Y_LPARAM(at)};
        Check(ClientToScreen(window,&screen)!=FALSE,"map lower filter context menu position");
        requestedMenuRow=row;
        const auto hook=SetWindowsHookExW(WH_CBT,ConfirmGroupDeletion,nullptr,GetCurrentThreadId());
        Check(hook!=nullptr,"observe lower filter popup");
        SendMessageW(window,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(window),MAKELPARAM(screen.x,screen.y));
        UnhookWindowsHookEx(hook);requestedMenuRow=1;
    };
    const auto drag=[&](LPARAM from,LPARAM to){
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,from);
        SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,to);
        SendMessageW(window,WM_LBUTTONUP,0,to);
    };
    auto initial=layout();
    Check(HitOrganizer(static_cast<float>(width),static_cast<float>(height),Host(session),initial.filterMenu.x+4,initial.filterMenu.y+4).kind==
          OrganizerHit::Kind::FilterMenu,"visible management button on the lower row");
    Check(initial.filters.size()==5,"original lower filter row is present");
    drag(point(initial.filters[3]),point(initial.filters[1]));
    Check(Host(session).filterGroups.front().id==3,"drag moves Games to the first editable lower filter position");
    menu(0,0);
    Check(Host(session).filterGroups.size()==5,"right-click All and choose New group");
    const auto editor=GetFocus();Check(editor&&GetPropW(editor,L"LumeOrganizerEditor"),"new lower filter opens name editor");
    SendMessageW(editor,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"Projects"));
    SendMessageW(editor,WM_KEYDOWN,VK_RETURN,0);Pump();
    const auto custom=Host(session).filterGroups.back().id;
    Check(custom>4&&Host(session).filterGroups.back().title=="Projects","lower group name commit");
    auto after=layout();Check(after.cells.size()==1&&after.filters.size()==6,"new lower group visible with original file untouched");
    drag(point(after.cells.front().bounds),point(after.filters.back()));
    Check(Host(session).items.front().filterGroup==custom&&Host(session).items.front().category==0,"drop onto custom lower group preserves archive taxonomy");
    const auto tabs=LayoutOrganizer(static_cast<float>(width),static_cast<float>(height),Host(session),GroupView(session.Snapshot())).tabs;
    Check(tabs.size()==2,"second large tab present");
    Click(window,tabs[1].x+tabs[1].width/2,tabs[1].y+tabs[1].height/2);
    Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==other,"switch owner");
    drag(point(initial.filters[2]),point(initial.filters[1]));
    const auto second=organizer::Find(session.Snapshot(),other);
    Check(second&&second->filterGroups.size()==4&&second->filterGroups.front().id==2&&
        Host(session).filterGroups.size()==5&&Host(session).filterGroups.front().id==3,"separate orders and definitions per tab");
    Click(window,tabs[0].x+tabs[0].width/2,tabs[0].y+tabs[0].height/2);
    menu(5,2);
    Check(Host(session).filterGroups.size()==4&&Host(session).items.front().filterGroup==0&&std::filesystem::is_regular_file(item),
        "delete from lower group menu keeps the original file visible in All");
    session.Shutdown();WaitForIcons();
    std::cout<<"PASS lower filters drag reorder, native create/name/delete menu and safe item reassignment\n";
}
void ScrollPreservation(const std::filesystem::path& root){
    Files files;const std::string path="scroll.json";auto state=organizer::Defaults();
    auto& collection=state.collections.front();collection.enabled=true;collection.layout=organizer::Layout::List;
    collection.bounds=organizer::Bounds{90,100,420,392};
    for(unsigned index=0;index<48;++index){
        const auto name="scroll-"+std::to_string(index)+".txt";const auto item=root/OrganizerWide(name);
        {std::ofstream file(item,std::ios::binary);file<<"isolated scroll fixture\n";Check(file.good(),"write harmless scroll fixture");}
        const auto suffix=std::to_string(index);
        collection.items.push_back({"12345678-1234-1234-1234-"+std::string(12-suffix.size(),'0')+suffix,
            item.u8string(),name,organizer::ItemKind::File});
    }
    const std::string other="12345678-1234-1234-1234-123456789003";
    Check(organizer::CreateCollection(state,other,"Other")==organizer::Change::Changed&&
        organizer::MergeGroup(state,other,organizer::DefaultCollectionId)==organizer::Change::Changed,
        "scroll fixture creates another tab without duplicating its references");
    organizer::ActivateTab(state,organizer::DefaultCollectionId,organizer::DefaultCollectionId);
    SaveSeed(files,path,state);std::vector<std::wstring> opened;
    shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files,[&](HWND,const std::wstring& item){opened.push_back(item);return true;});
    Check(session.Restore(),"scroll fixture restores");const auto window=session.Handle();
    RECT original{};Check(GetWindowRect(window,&original)!=FALSE,"capture original scroll fixture position");
    const auto layout=LayoutOrganizer(420,392,Host(session),{});
    Check(layout.maxScroll>0,"scroll fixture has content below its viewport");
    const auto cell=std::find_if(layout.cells.begin(),layout.cells.end(),[&](const auto& value){
        return value.bounds.y>=layout.viewport.y&&value.bounds.y+value.bounds.height<=layout.viewport.y+layout.viewport.height;
    });
    Check(cell!=layout.cells.end(),"scrolled list exposes a whole item row");
    const float x=cell->bounds.x+cell->bounds.width/2,y=cell->bounds.y+cell->bounds.height/2;
    const auto openAt=[&]{
        const auto before=opened.size();SendMessageW(window,WM_LBUTTONDBLCLK,MK_LBUTTON,Point(window,x,y));Pump();
        Check(opened.size()==before+1,"visible row reaches the injected target opener once");return opened.back();
    };
    const auto beforeScroll=openAt();Wheel(window,x,y,-3);const auto afterScroll=openAt();
    Check(afterScroll!=beforeScroll,"wheel input actually changes the visible item");
    Click(window,layout.search.x+layout.search.width/2,layout.search.y+layout.search.height/2);
    const auto editor=GetFocus();
    Check(editor&&GetWindow(editor,GW_OWNER)==window&&GetPropW(editor,L"LumeOrganizerEditor"),
        "scroll regression opens the real search editor");
    SetWindowTextW(editor,L"scroll-");Pump();
    SendMessageW(editor,WM_KEYDOWN,VK_ESCAPE,0);Pump();
    Check(!IsWindow(editor)&&openAt()==afterScroll,"closing search restores its original scroll position once");
    Wheel(window,x,y,-2);const auto afterSearchScroll=openAt();
    Check(afterSearchScroll!=afterScroll,"scrolling after closing search establishes a different visible row");
    Command(window,4);WaitForStrip(window);
    for(int attempt=0;attempt<2;++attempt){
        ClickStripPart(session,OrganizerHit::Kind::Title);Size(window,420,392,"temporary opening retains expanded dimensions while scrolled");
        RECT bounds{};Check(GetWindowRect(window,&bounds)&&bounds.left==original.left&&bounds.top==original.top,
            "temporary opening retains the original position");
        Check(openAt()==afterSearchScroll,"temporary opening keeps newer scrolling after the search editor was destroyed");
        LoseFocus(window);Size(window,StripWidth,StripHeight,"scrolled temporary view refolds on focus loss");
    }
    Command(window,5);Check(openAt()==afterSearchScroll,"disabling folding retains the same content scroll position");
    const auto grouped=LayoutOrganizer(420,392,Host(session),GroupView(session.Snapshot()));
    Check(grouped.tabs.size()==2,"search scroll regression retains both group tabs");
    Click(window,grouped.tabs[1].x+grouped.tabs[1].width/2,grouped.tabs[1].y+grouped.tabs[1].height/2);
    Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==other,
        "scroll regression switches to the other tab");
    Click(window,grouped.tabs[0].x+grouped.tabs[0].width/2,grouped.tabs[0].y+grouped.tabs[0].height/2);
    Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==organizer::DefaultCollectionId&&
        openAt()==afterSearchScroll,"switching tabs preserves newer scrolling instead of restoring an already-closed search");
    session.Shutdown();WaitForIcons();
}
void HoverLifecycleAndSelectedReset(const std::filesystem::path& item){
    constexpr UINT_PTR HoverTimer=43107;
    {
        Files files;const std::string path="hover-restart.json";auto state=Seed(item,420,392);
        state.collections.front().mode=organizer::Mode::Collapsed;SaveSeed(files,path,state);
        shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files,[](HWND,const std::wstring&){return true;});
        Check(session.Restore(),"hover lifecycle fixture restores");
        session.DropHoverForTest(organizer::DefaultCollectionId,POINT{24,20},true);
        const auto stopped=session.HandlePage(PageCommand::OrganizerDisable);Pump();
        Check(stopped&&nlohmann::json::parse(OrganizerUtf8(*stopped)).value("saved",false)&&!session.Running(),
            "module disables while compact hover expansion is pending");
        const auto restored=session.HandlePage(PageCommand::OrganizerEnable);Pump();
        Check(restored&&nlohmann::json::parse(OrganizerUtf8(*restored)).value("saved",false)&&session.Running(),
            "same session enables again after pending hover");
        Size(session.Handle(),StripWidth,StripHeight,"reenabled collection starts folded");
        session.DropHoverForTest(organizer::DefaultCollectionId,POINT{24,20},true);
        PumpFor(600);
        Size(session.Handle(),420,392,"same target hover arms a new timer after disable and enable");
        session.DropHoverForTest(organizer::DefaultCollectionId,{},false);Pump();WaitForStrip(session.Handle());
        Size(session.Handle(),StripWidth,StripHeight,"reenabled hover still refolds on leave");
        session.Shutdown();WaitForIcons();
    }
    {
        Files files;const std::string path="hover-cancel-reset.json";auto state=Seed(item,520,400);
        state.collections.front().title="A";
        const std::string other="12345678-1234-1234-1234-123456789002";
        Check(organizer::CreateCollection(state,other,"B")==organizer::Change::Changed&&
            organizer::MergeGroup(state,other,organizer::DefaultCollectionId)==organizer::Change::Changed,
            "hover cancellation fixture creates a tab group");
        organizer::ActivateTab(state,organizer::DefaultCollectionId,organizer::DefaultCollectionId);
        state.collections.front().accent=organizer::Accent::Blue;
        organizer::Find(state,other)->accent=organizer::Accent::Rose;SaveSeed(files,path,state);
        shell::OrganizerSession session(GetModuleHandleW(nullptr),path,{},[]{},&files,[](HWND,const std::wstring&){return true;});
        Check(session.Restore(),"expanded hover cancellation fixture restores");const auto window=session.Handle();
        const auto view=GroupView(session.Snapshot());const auto layout=LayoutOrganizer(520,400,Host(session),view);
        const auto pointFor=[&](std::size_t index){
            const auto& rect=layout.tabs[index];const auto point=Point(window,rect.x+rect.width/2,rect.y+rect.height/2);
            return POINT{GET_X_LPARAM(point),GET_Y_LPARAM(point)};
        };
        const auto a=pointFor(0),b=pointFor(1);
        session.DropHoverForTest(organizer::DefaultCollectionId,b,true);
        SendMessageW(window,WM_TIMER,HoverTimer,0);
        Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==organizer::DefaultCollectionId,
            "an early queued hover timer cannot switch tabs before its deadline");
        session.DropHoverForTest(organizer::DefaultCollectionId,a,true);
        PumpFor(600);SendMessageW(window,WM_TIMER,HoverTimer,0);Pump();
        Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==organizer::DefaultCollectionId,
            "returning to the active tab cancels hover and ignores a stale timer after its old deadline");
        session.DropHoverForTest(organizer::DefaultCollectionId,{},false);
        Click(window,layout.tabs[1].x+layout.tabs[1].width/2,layout.tabs[1].y+layout.tabs[1].height/2);
        Check(organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==other&&
            organizer::Find(session.Snapshot(),other)->accent==organizer::Accent::Rose,
            "selected child tab has its own marker before reset");
        Command(window,10);
        Check(organizer::Find(session.Snapshot(),other)->accent==organizer::Accent::None&&Host(session).accent==organizer::Accent::Blue&&
            organizer::ActiveTab(session.Snapshot(),organizer::DefaultCollectionId)->id==other,
            "native reset clears the selected child tab marker while retaining the active tab");
        Check(Host(session).mode==organizer::Mode::Expanded&&Host(session).layout==organizer::Layout::Icons&&Host(session).iconScale==70&&
            Host(session).items.size()==1&&organizer::Tabs(session.Snapshot(),organizer::DefaultCollectionId).size()==2,
            "selected-tab reset preserves the existing host reset and group contents");
        organizer::Store reader(files,OrganizerPathKey);const auto stored=reader.Load(path);
        const auto* savedTab=organizer::Find(stored.value,other);
        const auto* savedHost=organizer::Find(stored.value,organizer::DefaultCollectionId);
        Check(stored.state==organizer::LoadState::Loaded&&savedTab&&savedTab->accent==organizer::Accent::None&&
            savedHost&&savedHost->accent==organizer::Accent::Blue,
            "selected child marker reset is persisted");
        session.Shutdown();WaitForIcons();
    }
}
}

namespace {
void VerifyArchiveChoice(const std::filesystem::path& root){
    Files files;const auto destination=root/L"Chosen Archive";
    shell::OrganizerSession session(GetModuleHandleW(nullptr),"archive-choose.json",{},[]{},&files);
    Check(session.Restore()&&!session.ArchiveDirectorySelected(),"a proposed default is not explicit user selection");
    unsigned picks=0;
    session.SetArchiveDirectoryChooser([&](HWND){++picks;return false;});
    Check(!session.EnsureArchiveDirectory(nullptr)&&picks==1&&!session.ArchiveDirectorySelected()&&
        archive::Missing(destination)&&!files.Exists("archive-choose.json"),"cancel creates no library and no preference file");
    session.SetArchiveDirectoryChooser([&](HWND){++picks;return session.SetArchiveDirectory(destination.wstring());});
    Check(session.EnsureArchiveDirectory(nullptr)&&picks==2&&session.ArchiveDirectorySelected()&&
        archive::Recognized(destination)&&session.ExistingArchiveDirectory()==destination.wstring(),"explicit choice alone creates selected archive and persists option");
    Check(session.EnsureArchiveDirectory(nullptr)&&picks==2,"reuse selected directory without another prompt");
    session.Shutdown();
    shell::OrganizerSession restored(GetModuleHandleW(nullptr),"archive-choose.json",{},[]{},&files);
    Check(restored.ArchiveDirectorySelected()&&restored.EnsureArchiveDirectory(nullptr)&&
        restored.ExistingArchiveDirectory()==destination.wstring(),"initial choice persists across a session restart");
    std::cout<<"PASS cancel creates no folder, first archive choice persists and does not prompt again\n";
}
// Own only the single, explicitly reserved cross-volume test fixture. Do not
// discover or remove prior AyuArchiveTest directories. Holding each directory
// handle without FILE_SHARE_DELETE prevents path replacement during traversal;
// FILE_FLAG_OPEN_REPARSE_POINT ensures links are unlinked, never followed.
class RealCrossDriveFixture {
    std::filesystem::path path_;
    HANDLE root_=INVALID_HANDLE_VALUE;
    static HANDLE Open(const std::filesystem::path& path){
        return CreateFileW(path.c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
            nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    }
    static bool Dispose(const std::filesystem::path& path,HANDLE entry,unsigned depth=0){
        if(depth>64)return false;
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(entry,&info))return false;
        if((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)){
            // Reopen the listing after each deletion so enumeration cannot
            // skip a remaining child as the directory changes.
            for(;;){
                WIN32_FIND_DATAW found{};
                HANDLE search=FindFirstFileW((path/L"*").c_str(),&found);
                if(search==INVALID_HANDLE_VALUE){
                    if(GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
                    break;
                }
                bool hasChild=false;
                std::filesystem::path child;
                DWORD end=ERROR_SUCCESS;
                try{
                    do{
                        if(wcscmp(found.cFileName,L".")==0||wcscmp(found.cFileName,L"..")==0)continue;
                        child=path/found.cFileName;hasChild=true;break;
                    }while(FindNextFileW(search,&found));
                    if(!hasChild)end=GetLastError();
                }catch(...){FindClose(search);throw;}
                FindClose(search);
                if(!hasChild){
                    if(end!=ERROR_NO_MORE_FILES)return false;
                    break;
                }
                const HANDLE handle=Open(child);
                if(handle==INVALID_HANDLE_VALUE)return false;
                bool removed=false;
                try{removed=Dispose(child,handle,depth+1);}
                catch(...){CloseHandle(handle);throw;}
                CloseHandle(handle);
                if(!removed)return false;
            }
        }
        FILE_DISPOSITION_INFO disposition{TRUE};
        return SetFileInformationByHandle(entry,FileDispositionInfo,&disposition,sizeof(disposition))!=FALSE;
    }
public:
    explicit RealCrossDriveFixture(const std::filesystem::path& target):path_(target){
        Check(path_.is_absolute()&&path_==path_.lexically_normal()&&
            archive::Same(path_.parent_path(),L"D:\\")&&
            path_.filename().wstring().rfind(L"AyuArchiveTest-{",0)==0&&
            path_.filename().wstring().size()==53&&path_.filename().wstring().back()==L'}',
            "cross-drive cleanup target is the expected D-root GUID fixture");
        // CreateDirectoryW is exclusive: no existing directory can become our
        // fixture even if a path appeared between the missing check and creation.
        Check(archive::Missing(path_)&&CreateDirectoryW(path_.c_str(),nullptr),
            "reserve a newly created dedicated D fixture");
        root_=Open(path_);
        if(root_==INVALID_HANDLE_VALUE){
            // No recursive cleanup without an owned handle. Only undo the
            // immediately-created empty ordinary reservation.
            if(archive::Directory(path_))RemoveDirectoryW(path_.c_str());
            Check(false,"open owned D fixture");
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(root_,&info)||!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
            (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)){
            CloseHandle(root_);root_=INVALID_HANDLE_VALUE;
            Check(false,"owned D fixture must be a regular directory");
        }
    }
    RealCrossDriveFixture(const RealCrossDriveFixture&)=delete;
    RealCrossDriveFixture& operator=(const RealCrossDriveFixture&)=delete;
    bool Remove(){
        if(root_==INVALID_HANDLE_VALUE)return archive::Missing(path_);
        if(!Dispose(path_,root_))return false;
        CloseHandle(root_);root_=INVALID_HANDLE_VALUE;
        return archive::Missing(path_);
    }
    ~RealCrossDriveFixture(){
        // Check throws, so failed test assertions use this cleanup as well.
        if(root_!=INVALID_HANDLE_VALUE){
            try{if(Remove())return;}catch(...){}
            if(root_!=INVALID_HANDLE_VALUE){CloseHandle(root_);root_=INVALID_HANDLE_VALUE;}
            std::cerr<<"FAIL could not remove owned cross-drive test fixture\n";
        }
    }
};
void VerifyRealCrossDrive(const std::filesystem::path& root){
    namespace fs=std::filesystem;
    Check(archive::Same(root.root_path(),L"C:\\")&&GetDriveTypeW(L"D:\\")==DRIVE_FIXED,"cross-drive fixture requires local C and D");
    DWORD cVolume=0,dVolume=0;
    Check(GetVolumeInformationW(L"C:\\",nullptr,0,&cVolume,nullptr,nullptr,nullptr,0)&&
        GetVolumeInformationW(L"D:\\",nullptr,0,&dVolume,nullptr,nullptr,nullptr,0)&&cVolume!=dVolume,"C and D are distinct fixed volumes");
    GUID guid{};wchar_t suffix[40]{};
    Check(SUCCEEDED(CoCreateGuid(&guid))&&StringFromGUID2(guid,suffix,40)>0,"new unique cross-drive fixture ID");
    const auto target=fs::path(L"D:\\")/(std::wstring(L"AyuArchiveTest-")+suffix);
    const auto desktop=root/L"Desktop";fs::create_directory(desktop);
    RealCrossDriveFixture cleanup(target);
    Check(archive::PrepareRoot(target,desktop),"create only dedicated D fixture directory");
    archive::Plan plan(desktop,{},root,target);
    const auto file=desktop/L"file.txt";
    {std::ofstream out(file,std::ios::binary);out<<std::string(153000,'v');}
    const auto lnk=desktop/L"fixture.lnk";
    Microsoft::WRL::ComPtr<IShellLinkW> link;Microsoft::WRL::ComPtr<IPersistFile> persist;
    Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))&&
        SUCCEEDED(link->SetPath(file.c_str()))&&SUCCEEDED(link->SetArguments(L"--test"))&&
        SUCCEEDED(link.As(&persist))&&SUCCEEDED(persist->Save(lnk.c_str(),TRUE)),"create temporary real C shortcut");
    std::vector<std::string> additions;
    Check(archive::ImportBasket(plan,{file.u8string(),lnk.u8string()},[&](const auto& items,const auto&){additions=items;return true;})&&
        archive::Missing(file)&&archive::Missing(lnk)&&additions.size()==2,"C desktop fixture files are actually moved to D, not merely copied");
    for(std::size_t i=0;i<additions.size();++i){
        const auto stored=fs::u8path(additions[i]),from=i==0?file:lnk;
        auto receipt=archive::Row{from,stored,archive::Identity(stored)};
        Check(archive::AtOrBelow(stored,target)&&plan.Receipt(receipt,false),"D new identity has durable original-name restore receipt");
        {std::ofstream collision(from);collision<<"do not overwrite";}
        Check(!plan.Move(receipt,true)&&fs::is_regular_file(stored),"cross-drive restore refuses a C collision");
        Check(fs::remove(from)&&plan.Move(receipt,true)&&archive::Missing(stored)&&fs::is_regular_file(from),"restore verified D receipt back to C");
    }
    Check(fs::file_size(file)==153000,"file payload survives C-to-D-to-C roundtrip");
    const auto folder=desktop/L"Nested folder";
    const auto nested=fs::path(L"one")/L"two"/L"data.bin";
    fs::create_directories((folder/nested).parent_path());
    fs::create_directories(folder/L"empty");
    {std::ofstream content(folder/nested,std::ios::binary);content<<std::string(167890,'g');}
    {std::ofstream content(folder/L"hidden.txt");content<<"keep hidden contents";}
    Check(SetFileAttributesW((folder/L"hidden.txt").c_str(),FILE_ATTRIBUTE_HIDDEN)!=FALSE,"seed hidden nested file");
    const auto archiveFolder=target/archive::groups[1]/folder.filename();
    Check(plan.Ensure(archiveFolder.parent_path()),"create only isolated D test bucket");
    auto folderId=archive::Identity(folder);
    Check(!archive::MoveDirectoryAcrossVolumes(folder,archiveFolder,folderId,[](const auto&){return false;})&&
        archive::Missing(archiveFolder)&&fs::file_size(folder/nested)==167890&&fs::is_directory(folder/L"empty"),
        "failed folder receipt restores C complete source and removes only owned D staging data");
    fs::create_directory(archiveFolder);
    {std::ofstream existing(archiveFolder/L"keep.txt");existing<<"never overwrite this folder";}
    const archive::Row collisionFolder{folder,archiveFolder,folderId};
    Check(!plan.Move(collisionFolder,false)&&fs::is_regular_file(archiveFolder/L"keep.txt")&&fs::is_regular_file(folder/nested),
        "D folder collision neither moves the source nor overwrites existing content");
    const auto symlink=folder/L"unsafe-link";
    if(CreateSymbolicLinkW(symlink.c_str(),file.c_str(),SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)){
        const auto newName=archiveFolder.parent_path()/L"must not exist";
        Check(!archive::MoveDirectoryAcrossVolumes(folder,newName,folderId,[](const auto&){return true;})&&
            archive::Missing(newName)&&fs::is_symlink(symlink)&&fs::is_regular_file(file),"reparse child rejects move without following its target");
        Check(fs::remove(symlink),"remove test symlink only");
    }
    const auto second=desktop/L"Roundtrip folder";fs::rename(folder,second);
    const auto destination=archiveFolder.parent_path()/second.filename();
    const archive::Row receiptFolder{second,destination,archive::Identity(second)};
    Check(plan.Move(receiptFolder,false)&&archive::Missing(second)&&fs::file_size(destination/nested)==167890&&
        fs::is_directory(destination/L"empty")&&plan.Receipt(receiptFolder,false),
        "move complete directory from C to D, verify nested and empty contents and store new identity receipt");
    Check(plan.Move(receiptFolder,true)&&archive::Missing(destination)&&fs::file_size(second/nested)==167890&&
        (GetFileAttributesW((second/L"hidden.txt").c_str())&FILE_ATTRIBUTE_HIDDEN)!=0,
        "restore complete directory to C and preserve hidden child attributes");
    const auto numberedIdeal=plan.DefaultDestination(4)/file.filename();
    Check(plan.Ensure(numberedIdeal.parent_path()),"prepare numbered D file destination");
    std::ofstream(numberedIdeal)<<"existing D file";
    const auto numbered=archive::AutomaticDestination(numberedIdeal,false);
    Check(numbered==numberedIdeal.parent_path()/L"file (2).txt","C-to-D automatic name allocation");
    archive::Row numberedRow{file,numbered,archive::Identity(file)};
    Check(archive::AutomaticMove(plan,numberedRow)&&archive::Missing(file)&&
          fs::file_size(numbered)==153000&&fs::file_size(numberedIdeal)==15,"numbered auto move across disks preserves both files");
    archive::Row numberedRestore{desktop/numbered.filename(),numbered,archive::Identity(numbered)};
    Check(plan.Move(numberedRestore,true)&&archive::Missing(numbered)&&fs::file_size(numberedRestore.original)==153000,
          "normal receipt restores numbered file back to C");
    fs::create_directory(destination);std::ofstream(destination/L"keep.txt")<<"existing D folder";
    const auto numberedFolder=archive::AutomaticDestination(destination,true);
    archive::Row numberedFolderRow{second,numberedFolder,archive::Identity(second)};
    Check(archive::AutomaticMove(plan,numberedFolderRow)&&archive::Missing(second)&&
          fs::file_size(numberedFolder/nested)==167890&&fs::exists(destination/L"keep.txt"),
          "numbered folder moves C-to-D without overwriting occupied folder");
    archive::Row numberedFolderRestore{desktop/numberedFolder.filename(),numberedFolder,archive::Identity(numberedFolder)};
    Check(plan.Move(numberedFolderRestore,true)&&fs::file_size(numberedFolderRestore.original/nested)==167890&&
          archive::Missing(numberedFolder),"restore numbered folder and nested data across drives");
    Check(cleanup.Remove(),"only the owned D test fixture was removed");
    std::cout<<"PASS distinct C and D volumes: files, shortcuts, nested folders, numbered collisions, receipts, rollback and restore verified; fixture removed\n";
}
void VerifyArchiveHierarchy(const std::filesystem::path& root){
    namespace fs=std::filesystem;
    const auto desktop=root/L"Desktop",base=root/L"Archive",external=root/L"External";
    fs::create_directory(desktop);fs::create_directory(external);
    archive::Plan plan(desktop,{},root,base);
    organizer::State state;state.collections.resize(3);
    auto& apps=state.collections[0]; apps.id="standard-apps";apps.title=u8"\u684c\u9762";apps.desktopRole=organizer::DesktopRole::Applications;
    auto& files=state.collections[1];files.id="standard-files";files.title=u8"\u6587\u4ef6";files.desktopRole=organizer::DesktopRole::Files;
    auto& custom=state.collections[2];custom.id="custom-group";custom.title=u8"\u5de5\u4f5c";
    custom.filterGroups.push_back({7,u8"\u9879\u76ee"});
    const auto app=desktop/L"app.exe";std::ofstream(app)<<"test";
    apps.items.push_back({"app",app.u8string(),"app",organizer::ItemKind::File});
    const auto folder=desktop/L"Private folder",nested=folder/L"child.txt";
    fs::create_directory(folder);std::ofstream(nested)<<"folder bytes";
    files.items.push_back({"folder",folder.u8string(),"folder",organizer::ItemKind::Folder});
    Check(!fs::exists(base),"no planning write before location selection");
    plan.Build(state,false);
    Check(plan.rows.size()==2&&plan.rows[0].stored==base/archive::DesktopGroup/archive::groups[2]/app.filename()&&
          plan.rows[1].stored==base/archive::FilesGroup/archive::groups[1]/folder.filename(),
          "classified native batch uses desktop/software and files/folders");
    const auto stored=plan.rows[1].stored;
    Check(plan.Move(plan.rows[1],false)&&archive::Missing(folder)&&fs::is_regular_file(stored/nested.filename()),
          "real folder is stored as a single payload with children intact");
    const auto actual=base/L"Unmanaged folder";fs::create_directory(actual);std::ofstream(actual/L"untouched.txt")<<"fixture";
    const auto foreign=external/L"Foreign folder";fs::create_directory(foreign);
    Check(!archive::NeedsBasketDestination(plan,{foreign.u8string()}),"foreign directory stays as a reference");
    const auto dropped=desktop/L"Dropped folder";fs::create_directory(dropped);std::ofstream(dropped/L"data.txt")<<"fixture";
    std::string imported;
    Check(archive::NeedsBasketDestination(plan,{dropped.u8string()})&&
          archive::ImportBasket(plan,{dropped.u8string()},[&](const auto& items,const auto&){imported=items.front();return true;},
              [&](auto item){item.filterGroup=7;return plan.Destination(state,custom,item);})&&
          fs::u8path(imported)==base/L"\u5de5\u4f5c"/L"\u9879\u76ee"/dropped.filename()&&archive::Missing(dropped),
          "real desktop drag moves a folder into the selected custom subgroup");
    const auto legacy=base/archive::groups[2]/app.filename();
    const archive::Row flat{app,legacy,archive::Identity(app)};
    Check(plan.Move(flat,false),"seed genuine flat .14 restore receipt");
    apps.items.front().path=legacy.u8string();
    archive::Changes changes;
    const auto list=plan.LegacyMoves(state);
    Check(list.size()==1&&!plan.Migrate(list,[](const auto&){return false;})&&fs::exists(legacy),
          "failed remap rolls back the legacy entry without overwrite");
    Check(plan.Migrate(list,[&](const auto& paths){changes=paths;return true;})&&archive::Missing(legacy)&&
          changes.at(legacy.u8string())==plan.rows[0].stored.u8string(),"legacy item and path references follow nested remap");
    std::vector<std::string> catalog;
    const auto present=[&](const auto& path){return std::find(catalog.begin(),catalog.end(),path.u8string())!=catalog.end();};
    Check(plan.Catalog(catalog)&&present(stored)&&present(actual)&&!present(stored/nested.filename())&&
          !present(actual/L"untouched.txt")&&!present(base/archive::FilesGroup),"catalog hides structure but never flattens payload directories");
    apps.items.front().path=plan.rows[0].stored.u8string();
    apps.title=u8"\u6211\u7684\u684c\u9762";
    Check(organizer::RenameFilterGroup(apps,2,u8"\u6211\u7684\u8f6f\u4ef6"),"rename existing UI subgroup");
    const auto renamed=plan.LegacyMoves(state);
    const auto expected=base/L"\u6211\u7684\u684c\u9762"/L"\u6211\u7684\u8f6f\u4ef6"/app.filename();
    Check(renamed.size()==1&&renamed.front().to==expected&&
          plan.Migrate(renamed,[](const auto&){return true;})&&fs::exists(expected)&&!fs::exists(plan.rows[0].stored),
          "explicit reorganization applies renamed major and small groups without invalidating the receipt");
    archive::Plan restore(desktop,{},root,base);restore.Build({},true);
    Check(restore.rows.size()==3&&std::all_of(restore.rows.begin(),restore.rows.end(),[&](const auto& row){return restore.Move(row,true);})&&
          fs::exists(app)&&fs::exists(folder/L"child.txt")&&fs::exists(dropped/L"data.txt"),
          "all new and migrated receipts independently restore original files and folder contents");
    // The real auto move uses the same archive safety and restore receipts.
    const auto automatic=desktop/L"automatic.txt";
    std::ofstream(automatic)<<"new payload";
    const auto destination=plan.DefaultDestination(4)/automatic.filename();
    Check(plan.Ensure(destination.parent_path()),"create controlled automatic destination");
    archive::Row autoRow{automatic,destination,archive::Identity(automatic)};
    {std::ofstream duplicate(destination);duplicate<<"keep collision";}
    Check(!archive::AutomaticMove(plan,autoRow)&&fs::exists(automatic)&&fs::file_size(destination)==14,
          "automatic move leaves both files when destination collides");
    Check(fs::remove(destination),"remove only fixture collision");
    const auto locked=CreateFileW(automatic.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    Check(locked!=INVALID_HANDLE_VALUE&&!archive::AutomaticMove(plan,autoRow)&&fs::exists(automatic),
          "automatic move does not force open files");
    CloseHandle(locked);
    Check(archive::AutomaticMove(plan,autoRow)&&!fs::exists(automatic)&&fs::exists(destination),
          "unlocked newly created file really moves");
    archive::Row autoRestore{automatic,destination,archive::Identity(destination)};
    Check(plan.Move(autoRestore,true)&&fs::exists(automatic),"automatic file has normal restore receipt");
    // Collision numbering never touches either existing payload. A second
    // collision of a numbered Windows name continues the numeric suffix.
    const auto numberedDir=plan.DefaultDestination(4);
    const auto collision=numberedDir/L"automatic.txt";
    std::ofstream(collision)<<"original archive file";
    std::ofstream(numberedDir/L"automatic (2).txt")<<"second archive file";
    const auto numbered=archive::AutomaticDestination(collision,false);
    Check(numbered==numberedDir/L"automatic (3).txt"&&
        archive::AutomaticDestination(numberedDir/L"automatic (2).txt",false)==numbered,
        "numbering continues Windows-style suffix and respects existing files");
    archive::Row numberedRow{automatic,numbered,archive::Identity(automatic)};
    Check(archive::AutomaticMove(plan,numberedRow)&&!fs::exists(automatic)&&fs::exists(numbered)&&
        fs::file_size(collision)==21&&fs::file_size(numberedDir/L"automatic (2).txt")==19&&fs::file_size(numbered)==11,
        "numbered auto move preserves all three distinct payloads");
    const auto numberedDesktop=desktop/numbered.filename();
    archive::Row numberedRestore{numberedDesktop,numbered,archive::Identity(numbered)};
    Check(plan.Move(numberedRestore,true)&&fs::exists(numberedDesktop)&&!fs::exists(numbered),"numbered file has normal restore receipt");
    const auto numberedSource=desktop/L"Notes.v1";
    fs::create_directory(numberedSource);std::ofstream(numberedSource/L"child.txt")<<"folder bytes";
    const auto folderDir=plan.DefaultDestination(1);
    Check(plan.Ensure(folderDir),"prepare folder numbering destination");
    fs::create_directory(folderDir/L"Notes.v1");std::ofstream(folderDir/L"Notes.v1"/L"keep.txt")<<"keep";
    const auto numberedFolder=archive::AutomaticDestination(folderDir/L"Notes.v1",true);
    Check(numberedFolder==folderDir/L"Notes.v1 (2)","folder numbering preserves dots in the folder name");
    archive::Row folderRow{numberedSource,numberedFolder,archive::Identity(numberedSource)};
    Check(archive::AutomaticMove(plan,folderRow)&&!fs::exists(numberedSource)&&
        fs::exists(numberedFolder/L"child.txt")&&fs::exists(folderDir/L"Notes.v1"/L"keep.txt"),
        "numbered folder actually moves without overwriting existing folder");
    archive::Row folderRestore{desktop/numberedFolder.filename(),numberedFolder,archive::Identity(numberedFolder)};
    Check(plan.Move(folderRestore,true)&&fs::exists(folderRestore.original/L"child.txt"),"numbered folder restores with contents");
    // Deleting a major or small empty group retires just its managed structure;
    // occupied, unmarked, and still configured directories survive.
    auto before=organizer::DesktopDefaults();
    Check(organizer::CreateCollection(before,"11111111-1111-4111-8111-111111111111","Empty group")==organizer::Change::Changed&&
          organizer::CreateCollection(before,"22222222-2222-4222-8222-222222222222","Occupied group")==organizer::Change::Changed,
          "create pruning groups");
    const auto cleanup=root/L"Cleanup archive";archive::Plan pruning(desktop,{},root,cleanup);
    pruning.EnsureLayout(before);
    const auto empty=pruning.Top(before,*organizer::Find(before,"11111111-1111-4111-8111-111111111111"));
    const auto occupied=pruning.Top(before,*organizer::Find(before,"22222222-2222-4222-8222-222222222222"));
    const auto busyBucket=pruning.Bucket(before,*organizer::Find(before,"22222222-2222-4222-8222-222222222222"),1);
    const auto removedSmall=pruning.Bucket(before,before.collections[1],1);
    const auto keptSmall=pruning.Bucket(before,before.collections[1],4);
    Check(archive::Structural(empty)&&archive::Structural(occupied)&&archive::Structural(removedSmall),"managed test directories exist");
    std::ofstream(busyBucket/L"payload.txt")<<"do not delete";
    fs::create_directory(cleanup/L"Unmanaged blank folder");
    auto after=before;
    Check(organizer::DeleteFilterGroup(after.collections[1],1)&&
          organizer::DeleteTab(after,"11111111-1111-4111-8111-111111111111")==organizer::Change::Changed&&
          organizer::DeleteTab(after,"22222222-2222-4222-8222-222222222222")==organizer::Change::Changed,
          "delete selected major and small groups");
    pruning.PruneRemovedEmptyGroups(before,after);
    Check(archive::Missing(empty)&&archive::Missing(removedSmall)&&fs::exists(keptSmall)&&
          fs::exists(busyBucket/L"payload.txt")&&fs::exists(cleanup/L"Unmanaged blank folder"),
          "only deleted and empty managed groups are pruned; real files and unrelated folders are intact");
    std::cout<<"PASS hierarchy, automatic physical move/locked/collision/restore, empty group pruning, legacy migration and receipt roundtrip\n";
}
void VerifyArchiveMapping(const std::filesystem::path& root){
    namespace fs=std::filesystem;
    const auto desktop=root/L"Desktop",other=root/L"External";
    fs::create_directory(desktop);fs::create_directory(other);
    const auto original=root/L"Library",relocated=root/L"Relocated Library";
    Check(archive::PrepareRoot(original,desktop),"prepare safe, temporary archive");
    archive::Plan plan(desktop,{},root,original);
    const auto copyFrom=desktop/L"cross-drive.txt",copyTo=original/L"cross-drive.txt";
    {std::ofstream out(copyFrom,std::ios::binary);out<<std::string(140000,'x');}
    auto crossId=archive::Identity(copyFrom);const auto priorCrossId=crossId;
    Check(!archive::MoveAcrossVolumes(copyFrom,copyTo,crossId,[](const auto&){return false;})&&
        fs::is_regular_file(copyFrom)&&archive::Missing(copyTo)&&crossId==priorCrossId,
        "cross-volume receipt failure preserves the original and removes only the owned copy");
    Check(archive::MoveAcrossVolumes(copyFrom,copyTo,crossId,[&](const auto& identity){
        return !identity.empty()&&identity!=priorCrossId&&fs::file_size(copyTo)==140000;
    })&&archive::Missing(copyFrom)&&fs::is_regular_file(copyTo)&&archive::Identity(copyTo)==crossId,
        "cross-volume transaction verifies all chunks and new identity before releasing original");
    Check(archive::MoveAcrossVolumes(copyTo,copyFrom,crossId,[](const auto&){return true;})&&
        archive::Missing(copyTo)&&fs::file_size(copyFrom)==140000,"cross-volume transaction can reverse without clobbering data");
    const auto program=root/L"Fixture.exe";std::ofstream(program)<<"fixture target, never executed";
    const auto name=L"\u963f\u865e\u684c\u9762.lnk";
    const auto source=desktop/name;
    const auto archived=original/name;
    const auto shortcut=[&](const fs::path& destination,const wchar_t* args){
        Microsoft::WRL::ComPtr<IShellLinkW> link;Microsoft::WRL::ComPtr<IPersistFile> persist;
        Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))&&
            SUCCEEDED(link->SetPath(program.c_str()))&&SUCCEEDED(link->SetArguments(args))&&
            SUCCEEDED(link->SetWorkingDirectory(root.c_str()))&&SUCCEEDED(link.As(&persist))&&
            SUCCEEDED(persist->Save(destination.c_str(),TRUE)),"save equivalent installer-link fixture");
    };
    shortcut(source,L"--fixture");shortcut(archived,L"--fixture");
    Check(archive::EquivalentShortcut(source,archived),"same name, executable, args and working dir are compatible");
    std::string mapped;
    Check(archive::ImportBasket(plan,{source.u8string()},[&](const auto& items,const auto& changes){
        mapped=items.front();return changes.at(source.u8string())==archived.u8string();
    })&&fs::exists(source)&&mapped==archived.u8string(),"duplicate desktop shortcut maps to archived equivalent without cleanup");
    shortcut(other/name,L"--different");
    Check(!archive::EquivalentShortcut(other/name,archived),"different arguments are not treated as equivalent installer links");
    const auto file=desktop/L"Physical file.txt";std::ofstream(file)<<"actual fixture bytes";
    std::string physical;
    Check(archive::ImportBasket(plan,{file.u8string()},[&](const auto& items,const auto&){physical=items.front();return true;})&&
        !fs::exists(file)&&fs::is_regular_file(fs::u8path(physical)),"desktop drag moves a real file into same-volume basket folder");
    const auto collision=desktop/file.filename();std::ofstream(collision)<<"conflicting data";
    Check(!archive::ImportBasket(plan,{collision.u8string()},[](const auto&,const auto&){return true;})&&fs::is_regular_file(collision),
        "a conflicting ordinary file is not overwritten or deleted");
    auto state=organizer::Defaults();state.archiveRoot=original.u8string();
    auto& collection=state.collections.front();collection.enabled=true;collection.bounds=organizer::Bounds{50,50,420,392};
    const auto shortcutName=organizer::DisplayName(mapped,organizer::ItemKind::Shortcut);
    collection.items.push_back({"12345678-1234-1234-1234-123456789001",mapped,shortcutName,organizer::ItemKind::Shortcut,false,3});
    Files files;SaveSeed(files,"archive-map.json",state);
    Check(fs::remove(source)&&fs::exists(archived),"desktop duplicate can be deleted independently of archived shortcut");
    shell::OrganizerSession session(GetModuleHandleW(nullptr),"archive-map.json",{},[]{},&files);
    Check(session.Restore()&&session.Handle(),"restore isolated basket with registered existing shortcut");
    // Explorer can encounter a transient sharing violation while the Shell
    // icon/shortcut preview just started by Restore is reading the fixture.
    // Keep the organizer running; do not relax destination/source checks.
    const auto originalIdentity=archive::Identity(original);
    Check(!originalIdentity.empty()&&archive::Missing(relocated),"known isolated library before Explorer move");
    const auto moveDeadline=GetTickCount64()+6500;
    unsigned retries=0;
    for(;;){
        Check(archive::Identity(original)==originalIdentity&&archive::Missing(relocated),"manual move never replaces an existing destination");
        if(MoveFileExW(original.c_str(),relocated.c_str(),MOVEFILE_WRITE_THROUGH))break;
        const auto failure=GetLastError();
        if((failure!=ERROR_ACCESS_DENIED&&failure!=ERROR_SHARING_VIOLATION&&failure!=ERROR_LOCK_VIOLATION)||
            GetTickCount64()>=moveDeadline)
            throw std::system_error(static_cast<int>(failure),std::system_category(),"temporary Explorer archive move");
        if(!retries&&std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"archive fixture: initial Explorer move win32="<<failure<<'\n';
        ++retries;PumpFor(50);
    }
    if(std::getenv("LUME_ORGANIZER_TRACE"))std::cerr<<"archive fixture: Explorer move retries="<<retries<<'\n';
    Check(archive::Missing(original)&&archive::Identity(relocated)==originalIdentity,"manual move retained the directory identity");
    Check(session.SetArchiveDirectory(relocated.wstring()),"reattach manually moved recognized archive without relying on NTFS identity");
    const auto& retained=session.Snapshot().collections.front().items.front();
    Check(retained.path==(relocated/name).u8string()&&retained.category==3&&retained.id=="12345678-1234-1234-1234-123456789001",
        "recognized reattachment preserves existing group, identity and visual order");
    const auto arrived=relocated/L"From Explorer.txt";std::ofstream(arrived)<<"added directly to Explorer folder";
    const auto contains=[&]{const auto& items=session.Snapshot().collections.front().items;
        return std::any_of(items.begin(),items.end(),[&](const auto& item){return item.path==arrived.u8string();});};
    PumpFor(4900);Check(contains(),"native timer reconciles a direct archive file addition");
    const auto hide=[&]{
        const auto window=session.Handle();const auto& viewItems=session.Snapshot().collections.front().items;
        const auto layout=LayoutOrganizer(420,392,session.Snapshot().collections.front());
        const auto match=std::find_if(layout.cells.begin(),layout.cells.end(),[&](const auto& cell){return viewItems[cell.index].path==arrived.u8string();});
        Check(match!=layout.cells.end(),"locate the archive file in the real visible basket");
        const auto cell=match->bounds;Click(window,cell.x+cell.width*.5f,cell.y+cell.height*.5f);
        SendMessageW(window,WM_COMMAND,LumeWidgetMenu::OrganizerRemoveIcon,0);
        Check(!contains()&&fs::is_regular_file(arrived),"hide-only command preserves the archived file");
    };
    hide();
    SendMessageW(session.Handle(),WM_COMMAND,LumeWidgetMenu::OrganizerRefreshArchive,0);
    Check(!contains()&&session.Snapshot().archiveDismissed.size()==1,"refresh does not undo intentional archive dismissal");
    Check(session.AddPaths({arrived.u8string()})&&contains()&&session.Snapshot().archiveDismissed.empty(),"direct re-add clears archive dismissal");
    hide();
    SendMessageW(session.Handle(),WM_COMMAND,LumeWidgetMenu::OrganizerReorganizeArchive,0);
    Check(contains()&&session.Snapshot().archiveDismissed.empty(),"explicit reorganization restores hidden archive items");
    Check(fs::remove(arrived),"delete only the test Explorer item");
    SendMessageW(session.Handle(),WM_COMMAND,LumeWidgetMenu::OrganizerRefreshArchive,0);
    Check(!contains()&&fs::is_regular_file(relocated/name),"native refresh removes only the missing reference, not archived shortcut");
    session.Shutdown();WaitForIcons();
    std::cout<<"PASS physical basket intake, collision safety, verified shortcut adoption, reattach and archive polling\n";
}
}
int main(int argc,char** argv){
    // The animation fixture owns its own noninteractive desktop. Opening and
    // closing test baskets never covers the actual user's applications.
    if(argc==2&&(std::string(argv[1])=="--unfold-motion"||std::string(argv[1])=="--all-isolated")){
        const auto name=L"LumeOrganizerMotion-"+std::to_wstring(GetCurrentProcessId());
        const auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
        if(!desktop){std::cerr<<"FAIL create isolated organizer desktop\n";return 1;}
        wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);
        auto command=std::wstring(L"\"")+exe+(std::string(argv[1])=="--all-isolated"?L"\" --all-fixture":L"\" --unfold-motion-fixture");
        auto location=std::wstring(L"WinSta0\\")+name;
        STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.lpDesktop=location.data();
        startup.dwFlags=STARTF_USESTDHANDLES;
        startup.hStdInput=GetStdHandle(STD_INPUT_HANDLE);startup.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);startup.hStdError=GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION child{};
        const HANDLE job=CreateJobObjectW(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        DWORD code=1;
        if(job&&SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))&&
           CreateProcessW(exe,command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child)){
            if(AssignProcessToJobObject(job,child.hProcess)){
                ResumeThread(child.hThread);
                if(WaitForSingleObject(child.hProcess,50000)==WAIT_OBJECT_0)GetExitCodeProcess(child.hProcess,&code);
            }else TerminateProcess(child.hProcess,1);
            CloseHandle(child.hThread);CloseHandle(child.hProcess);
        }
        if(job)CloseHandle(job);CloseDesktop(desktop);
        return static_cast<int>(code);
    }
    const auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(com)){std::cerr<<"FAIL COM initialization\n";return 1;}
    int result=0;
    try{
        const auto root=UniqueTestDirectory(std::filesystem::temp_directory_path()/L"LumeOrganizerCollapseTest");
        if(argc==2&&std::string(argv[1])=="--archive-choice"){
            VerifyArchiveChoice(root);
        }else if(argc==2&&std::string(argv[1])=="--archive-cross-drive"){
            VerifyRealCrossDrive(root);
        }else if(argc==2&&std::string(argv[1])=="--archive-hierarchy"){
            VerifyArchiveHierarchy(root);
        }else if(argc==2&&std::string(argv[1])=="--archive-mapping"){
            VerifyArchiveMapping(root);
        }else if(argc==2&&std::string(argv[1])=="--unfold-motion-fixture"){
            const auto item=root/L"unfold-motion fixture.txt";
            {std::ofstream file(item);file<<"harmless motion fixture";Check(file.good(),"write motion fixture");}
            UnfoldFrames(item);
            EdgeFoldFrames(item);
        }else if(argc==2&&std::string(argv[1])=="--group-management"){
            const auto item=root/L"group-management fixture.txt";
            {std::ofstream file(item);file<<"harmless group fixture";Check(file.good(),"write group fixture");}
            RenameAndDragGroup(item);
        }else if(argc==2&&std::string(argv[1])=="--filter-management"){
            const auto item=root/L"filter-management fixture.txt";
            {std::ofstream file(item);file<<"harmless filter fixture";Check(file.good(),"write filter fixture");}
            FilterManagement(item);
        }else{
        {
            const auto desk=root/L"Fake Desktop",local=root/L"Fake LocalAppData";
            std::filesystem::create_directory(desk);std::filesystem::create_directory(local);
            std::filesystem::create_directory(desk/L"folder");
            std::ofstream(desk/L"app.exe")<<"application";
            std::ofstream(desk/L"play.url")<<"[InternetShortcut]\r\nURL=steam://rungameid/100\r\n";
            std::ofstream(desk/L"notes.txt")<<"file";
            std::ofstream(desk/L"outside.txt")<<"not collected";
            organizer::State data;data.collections.emplace_back();
            for(auto name:{L"folder",L"app.exe",L"play.url",L"notes.txt"}){
                organizer::Item entry;entry.path=(desk/name).u8string();entry.name=entry.path;
                entry.kind=std::filesystem::is_directory(desk/name)?organizer::ItemKind::Folder:organizer::ItemKind::File;
                data.collections.front().items.push_back(entry);
            }
            archive::Plan store(desk,{},local);store.Build(data,false);
            Check(store.base==local/archive::AppArchiveName&&!archive::AtOrBelow(store.base,desk),
                "fresh archives use the specified app-data root, not a desktop folder");
            Check(store.rows.size()==4&&!std::filesystem::exists(store.base),"archive dry run");
            for(size_t i=0;i<4;++i){
                Check(store.rows[i].stored.parent_path().filename()==archive::groups[i+1],"classification");
                Check(store.Move(store.rows[i],false),"physical archive");
            }
            Check(std::filesystem::exists(desk/L"outside.txt"),"uncollected unchanged");
            std::ofstream(desk/L"notes.txt")<<"conflict";
            std::ofstream(store.rows[2].stored.parent_path()/L"extra.url")<<"no receipt";
            archive::Plan undo(desk,{},local);undo.Build({},true);
            Check(undo.rows.size()==3&&undo.skipped==2,"conflict and untracked file protected");
            for(const auto& row:undo.rows)Check(undo.Move(row,true),"restore");
            Check(std::filesystem::exists(desk/L"play.url")&&std::filesystem::exists(store.rows[3].stored),"preserve both");
            std::cout<<"PASS archive, filters, collisions and restore\n";
        }
        {
            namespace fs=std::filesystem;
            const auto profile=root/L"Legacy profile",desk=profile/L"Desktop",local=profile/L"LocalData";
            fs::create_directories(desk);fs::create_directories(local);
            const auto old=desk/archive::LegacyName,newBase=local/archive::AppArchiveName;
            fs::create_directories(old/L".ayu-history");
            fs::create_directories(desk/L"Archived folder");
            std::ofstream(desk/L"Archived folder"/L"child.txt")<<"fixture";
            organizer::State data;data.collections.emplace_back();
            organizer::Item entry;
            entry.path=(desk/L"Archived folder").u8string();entry.name="Archived folder";
            entry.kind=organizer::ItemKind::Folder;data.collections.front().items.push_back(entry);
            organizer::Item ownFolder;ownFolder.path=old.u8string();ownFolder.name="Legacy archive";
            ownFolder.kind=organizer::ItemKind::Folder;data.collections.front().items.push_back(ownFolder);
            archive::Plan legacy(desk,{},local);legacy.Build(data,false);
            Check(legacy.base==old&&legacy.managed==newBase&&legacy.rows.size()==1,
                "recognized legacy archive remains readable and is never allowed to archive itself");
            const auto source=legacy.rows.front().stored;
            Check(legacy.Move(legacy.rows.front(),false),"create legacy archive receipt before migration");
            const auto id=archive::Identity(old);
            archive::Changes changes;
            Check(legacy.RelocationMap(newBase,changes),"map old archive references before moving");
            auto nested=(source/L"child.txt").u8string();
            const auto expected=(newBase/source.lexically_relative(old)/L"child.txt").u8string();
            Check(archive::Replace(nested,changes)&&nested==expected,"nested archive references follow relocation");
            fs::create_directory(newBase);
            Check(!archive::MoveLibrary(old,newBase,id)&&archive::Recognized(old),"occupied destination cannot be overwritten");
            fs::remove(newBase);
            Check(!archive::MoveLibrary(old,newBase,id+L"-wrong"),"unexpected source identity cannot be moved");
            Check(archive::MoveLibrary(old,newBase,id)&&archive::Missing(old)&&archive::Identity(newBase)==id,
                "explicit same-volume relocation removes the old desktop folder and preserves identity");
            archive::Plan relocated(desk,{},local);relocated.Build({},true);
            Check(relocated.base==newBase&&relocated.rows.size()==1&&relocated.Move(relocated.rows.front(),true)&&
                fs::is_regular_file(desk/L"Archived folder"/L"child.txt"),
                "original restore receipt and nested contents survive the move");
            std::cout<<"PASS legacy archive migration, collision guard and restore receipts\n";
        }
        const auto item=root/L"collapse fixture.txt";
        {std::ofstream file(item,std::ios::binary);file<<"isolated organizer collapse fixture\n";Check(file.good(),"write harmless local fixture");}
        UnfoldFrames(item);SingleCollection(item,420,392);SingleCollection(item,520,400);GroupAndNewCollection(item);RenameAndDragGroup(item);ScrollPreservation(root);
        HoverLifecycleAndSelectedReset(item);
        std::cout<<"PASS organizer folding, temporary opening, focus, position, scroll, persistence, rollback, tabs, color and new-box defaults\n";
        }
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';result=1;}
    CoUninitialize();return result;
}
