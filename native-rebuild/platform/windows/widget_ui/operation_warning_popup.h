#pragma once
#include <windows.h>
#include <algorithm>
#include <deque>
#include <string>
#include <utility>

namespace lume::platform::windows {
// Notification, not confirmation: an ownerless modeless no-activate window.
// A desktop component, the manager and Explorer remain enabled and keep their
// active/focus state. No nested message loop and no synthetic mouse/focus events.
class OperationWarningPopup final {
public:
    OperationWarningPopup()=default;
    ~OperationWarningPopup(){Close();}
    OperationWarningPopup(const OperationWarningPopup&)=delete;
    OperationWarningPopup& operator=(const OperationWarningPopup&)=delete;

    bool Show(HWND anchor,std::wstring details,std::wstring title,std::wstring button=L"\u786e\u5b9a"){
        Notice notice{anchor,std::move(details),std::move(title),std::move(button)};
        if(window_){
            if(Same(current_,notice))return true;
            if(std::any_of(queue_.begin(),queue_.end(),[&](const auto& queued){return Same(queued,notice);}))return true;
            // Coalesce repeats and bound queued user-operation alerts.
            if(queue_.size()<16)queue_.push_back(std::move(notice));
            return true;
        }
        return Present(std::move(notice));
    }
    HWND Handle()const{return window_;}
    bool PreservedActivation()const{return preservedActivation_;}
    void Close(){
        queue_.clear();
        if(window_)DestroyWindow(window_);
        current_={};
    }
private:
    struct Notice{HWND anchor=nullptr;std::wstring details,title,button;};
    static bool Same(const Notice& a,const Notice& b){
        return a.details==b.details&&a.title==b.title&&a.button==b.button;
    }
    static constexpr wchar_t ClassName[]=L"AyuOperationWarningPopup";
    HWND window_=nullptr;
    Notice current_;
    std::deque<Notice> queue_;
    UINT dpi_=96;
    bool preservedActivation_=true;
    int bodyHeight_=0,scroll_=0,scrollLimit_=0;
    int Scale(int value)const{return MulDiv(value,static_cast<int>(dpi_),96);}
    HFONT Font(int size,int weight)const{
        return CreateFontW(-Scale(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l){
        auto* self=reinterpret_cast<OperationWarningPopup*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<OperationWarningPopup*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));self->window_=hwnd;
        }
        if(!self)return DefWindowProcW(hwnd,msg,w,l);
        switch(msg){
        case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:self->Paint();return 0;
        case WM_LBUTTONDOWN:return 0; // no capture, focus or activation
        case WM_LBUTTONUP:{
            RECT box=self->ButtonRect();POINT pt{static_cast<short>(LOWORD(l)),static_cast<short>(HIWORD(l))};
            if(PtInRect(&box,pt))self->Dismiss();return 0;
        }
        case WM_MOUSEWHEEL:{
            self->scroll_=std::clamp(self->scroll_-GET_WHEEL_DELTA_WPARAM(w)/WHEEL_DELTA*self->Scale(48),0,self->scrollLimit_);
            InvalidateRect(hwnd,nullptr,FALSE);return 0;
        }
        case WM_CLOSE:self->Dismiss();return 0;
        case WM_NCDESTROY:
            self->window_=nullptr;SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);break;
        }
        return DefWindowProcW(hwnd,msg,w,l);
    }
    bool Present(Notice notice){
        const auto activeBefore=GetActiveWindow(),focusBefore=GetFocus(),foregroundBefore=GetForegroundWindow();
        current_=std::move(notice);scroll_=0;scrollLimit_=0;
        const auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW cls{};cls.lpfnWndProc=Proc;cls.hInstance=instance;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.lpszClassName=ClassName;
        if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        RECT work{};MONITORINFO monitor{sizeof(monitor)};
        POINT cursor{};GetCursorPos(&cursor);
        const bool haveAnchor=IsWindow(current_.anchor)!=FALSE;
        const auto display=haveAnchor?MonitorFromWindow(current_.anchor,MONITOR_DEFAULTTONEAREST):MonitorFromPoint(cursor,MONITOR_DEFAULTTONEAREST);
        if(GetMonitorInfoW(display,&monitor))work=monitor.rcWork;else SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
        dpi_=haveAnchor?GetDpiForWindow(current_.anchor):GetDpiForSystem();if(!dpi_)dpi_=96;
        const int width=(std::min)(Scale(520),(std::max)(Scale(240),static_cast<int>(work.right-work.left)-Scale(32)));
        const int pad=Scale(22);
        RECT measure{0,0,width-2*pad,0};
        if(const auto dc=GetDC(nullptr)){
            const auto font=Font(15,FW_NORMAL);
            HGDIOBJ old=font?SelectObject(dc,font):nullptr;
            DrawTextW(dc,current_.details.c_str(),-1,&measure,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX|DT_EDITCONTROL);
            if(old)SelectObject(dc,old);if(font)DeleteObject(font);ReleaseDC(nullptr,dc);
        }
        bodyHeight_=(std::max)(Scale(44),static_cast<int>(measure.bottom));
        const int room=(std::max)(Scale(44),static_cast<int>(work.bottom-work.top)-Scale(160));
        const int bodyVisible=(std::min)(bodyHeight_,room);
        scrollLimit_=(std::max)(0,bodyHeight_-bodyVisible);
        const int height=bodyVisible+Scale(120);
        const int x=work.left+(work.right-work.left-width)/2,y=work.top+(work.bottom-work.top-height)/2;
        // A window owner would couple this dialog to a desktop widget's
        // foreground/Z-order. Do not supply one, even for a visible manager.
        const auto hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST,
            ClassName,current_.title.c_str(),WS_POPUP|WS_BORDER,x,y,width,height,nullptr,nullptr,instance,this);
        if(!hwnd){current_={};return false;}
        SetWindowPos(hwnd,HWND_TOPMOST,x,y,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        preservedActivation_=GetActiveWindow()==activeBefore&&GetFocus()==focusBefore&&GetForegroundWindow()==foregroundBefore;
        return true;
    }
    RECT ButtonRect()const{
        RECT rc{};GetClientRect(window_,&rc);
        return {rc.right-Scale(110),rc.bottom-Scale(52),rc.right-Scale(20),rc.bottom-Scale(16)};
    }
    void Paint(){
        PAINTSTRUCT ps{};const auto dc=BeginPaint(window_,&ps);
        RECT r{};GetClientRect(window_,&r);const int pad=Scale(20);
        auto fill=[&](RECT box,COLORREF color){const auto brush=CreateSolidBrush(color);if(brush){FillRect(dc,&box,brush);DeleteObject(brush);}};
        fill(r,RGB(27,29,34));SetBkMode(dc,TRANSPARENT);
        auto draw=[&](const std::wstring& text,RECT box,int size,int weight,COLORREF color,UINT flags){
            const auto font=Font(size,weight);const auto old=font?SelectObject(dc,font):nullptr;
            SetTextColor(dc,color);DrawTextW(dc,text.c_str(),-1,&box,flags|DT_NOPREFIX);
            if(old)SelectObject(dc,old);if(font)DeleteObject(font);
        };
        RECT title{pad,Scale(16),r.right-pad,Scale(45)};
        draw(current_.title,title,18,FW_SEMIBOLD,RGB(244,245,248),DT_SINGLELINE|DT_END_ELLIPSIS);
        RECT body{pad,Scale(52),r.right-pad,r.bottom-Scale(64)};
        const int saved=SaveDC(dc);
        IntersectClipRect(dc,body.left,body.top,body.right,body.bottom);
        RECT text{body.left,body.top-scroll_,body.right,body.top-scroll_+bodyHeight_+Scale(4)};
        draw(current_.details,text,15,FW_NORMAL,RGB(220,222,230),DT_WORDBREAK|DT_EDITCONTROL);
        RestoreDC(dc,saved);
        if(scrollLimit_){
            RECT hint{pad,r.bottom-Scale(45),r.right-Scale(120),r.bottom-Scale(14)};
            draw(current_.button==L"OK"?L"Scroll for more":L"\u6eda\u8f6e\u67e5\u770b\u5b8c\u6574\u5185\u5bb9",hint,12,FW_NORMAL,RGB(159,166,181),DT_SINGLELINE|DT_END_ELLIPSIS);
        }
        const auto button=ButtonRect();fill(button,RGB(82,109,222));
        draw(current_.button,button,15,FW_SEMIBOLD,RGB(255,255,255),DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        EndPaint(window_,&ps);
    }
    void Dismiss(){
        if(window_)DestroyWindow(window_);current_={};
        if(!queue_.empty()){auto notice=std::move(queue_.front());queue_.pop_front();Present(std::move(notice));}
    }
};
inline OperationWarningPopup& DesktopOperationWarning(){
    static thread_local OperationWarningPopup popup;
    return popup;
}
} // namespace lume::platform::windows
