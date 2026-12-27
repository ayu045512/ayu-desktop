#pragma once
#include <windows.h>
#include <atomic>
#include <memory>
#include <thread>
#include <utility>

namespace lume::platform::windows {
// Only an expanded folder preview owns this observer. No mouse moves,
// keystrokes, or input is stored or suppressed. The hook thread never calls
// the feature synchronously; it posts one generation-tagged dismissal.
inline UINT CanvasPreviewDismissMessage(){
    static const UINT message=RegisterWindowMessageW(L"Lume.CanvasPreviewDismiss.v1");
    return message;
}
class PreviewDismissWatch final {
    struct State {
        std::atomic<HWND> owner{nullptr};
        HWND baseline=nullptr;
        HDESK desktop=nullptr;
        ULONG_PTR generation=0;
        std::atomic<DWORD> threadId{0};
        std::atomic_bool stop{false},posted{false};
    };
    inline static std::atomic<ULONG_PTR> nextGeneration{0};
    inline static thread_local State* watching=nullptr;
    std::shared_ptr<State> state_;
    std::thread worker_;
    static bool Belongs(HWND owner,HWND candidate){
        if(!candidate)return false;
        if(candidate==owner||IsChild(owner,candidate))return true;
        if((GetWindowLongPtrW(owner,GWL_STYLE)&WS_CHILD)!=0){
            const auto popup=GetAncestor(candidate,GA_ROOT);DWORD ownerPid=0,popupPid=0;
            GetWindowThreadProcessId(owner,&ownerPid);GetWindowThreadProcessId(popup,&popupPid);
            if(ownerPid&&ownerPid==popupPid&&GetPropW(popup,L"AyuDesktopMountedMenuOwner")==owner)return true;
        }
        auto root=GetAncestor(candidate,GA_ROOT);
        for(unsigned i=0;root&&i<12;++i){
            if(root==owner)return true;
            const auto next=GetWindow(root,GW_OWNER);
            if(next==root)break;
            root=next;
        }
        return false;
    }
    static bool Contains(HWND hwnd,POINT point){
        RECT bounds{};
        return hwnd&&IsWindowVisible(hwnd)&&GetWindowRect(hwnd,&bounds)&&PtInRect(&bounds,point);
    }
    static void Dismiss(State& state){
        const auto hwnd=state.owner.load();
        if(!state.stop&&hwnd&&!state.posted.exchange(true))
            PostMessageW(hwnd,CanvasPreviewDismissMessage(),state.generation,0);
    }
    static LRESULT CALLBACK Mouse(int code,WPARAM message,LPARAM data){
        if(code>=0&&data&&watching&&!watching->stop&&
           (message==WM_LBUTTONDOWN||message==WM_RBUTTONDOWN)){
            const auto owner=watching->owner.load();
            const auto point=reinterpret_cast<const MSLLHOOKSTRUCT*>(data)->pt;
            const auto focus=GetForegroundWindow();
            // Owned right-click popup can receive a click outside the main
            // card. Its settings command can explicitly close the preview.
            if(owner&&!Contains(owner,point)&&!(Belongs(owner,focus)&&Contains(focus,point))){if((GetWindowLongPtrW(owner,GWL_STYLE)&WS_CHILD)&&Belongs(owner,WindowFromPoint(point)))return CallNextHookEx(nullptr,code,message,data);Dismiss(*watching);}
        }
        return CallNextHookEx(nullptr,code,message,data);
    }
    static void CALLBACK Foreground(HWINEVENTHOOK,DWORD,HWND hwnd,LONG,LONG,DWORD,DWORD){
        if(!watching||watching->stop)return;
        const auto active=GetForegroundWindow(),owner=watching->owner.load();
        // Ignore delayed notifications, transient NULL foreground and a
        // popup belonging to the card. Actual focus on another app closes.
        if(owner&&active&&active==hwnd&&active!=watching->baseline&&!Belongs(owner,active))Dismiss(*watching);
    }
public:
    PreviewDismissWatch()=default;
    PreviewDismissWatch(const PreviewDismissWatch&)=delete;
    PreviewDismissWatch& operator=(const PreviewDismissWatch&)=delete;
    ~PreviewDismissWatch(){Stop();}
    bool Accept(ULONG_PTR generation)const{return state_&&generation==state_->generation;}
    void Start(HWND owner){
        if(!owner||(state_&&state_->owner.load()==owner))return;
        Stop();
        auto state=std::make_shared<State>();state->owner=owner;state->baseline=GetForegroundWindow();
        state->desktop=GetThreadDesktop(GetWindowThreadProcessId(owner,nullptr));
        state->generation=++nextGeneration;
        state_=state;
        try {
            worker_=std::thread([state]{
                if(!state->desktop||!SetThreadDesktop(state->desktop))return;
                MSG message{};PeekMessageW(&message,nullptr,WM_USER,WM_USER,PM_NOREMOVE);
                state->threadId=GetCurrentThreadId();
                if(state->stop)return;
                watching=state.get();
                const auto mouse=SetWindowsHookExW(WH_MOUSE_LL,Mouse,GetModuleHandleW(nullptr),0);
                const auto focus=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Foreground,0,0,WINEVENT_OUTOFCONTEXT);
                if(mouse||focus)while(!state->stop&&GetMessageW(&message,nullptr,0,0)>0){
                    TranslateMessage(&message);DispatchMessageW(&message);
                }
                if(focus)UnhookWinEvent(focus);
                if(mouse)UnhookWindowsHookEx(mouse);
                watching=nullptr;
            });
        }catch(...){state_.reset();}
    }
    void Stop(){
        if(const auto state=std::exchange(state_,{})){
            state->stop=true;state->owner=nullptr;
            if(const auto id=state->threadId.load())PostThreadMessageW(id,WM_QUIT,0,0);
        }
        if(worker_.joinable())worker_.join();
    }
};
}
