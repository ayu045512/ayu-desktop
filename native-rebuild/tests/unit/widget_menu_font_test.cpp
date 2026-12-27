#include "platform/windows/widget_ui/StdAfx.h"
#include "platform/windows/widget_ui/ui_font.h"
#include <iostream>
#include <filesystem>

// Reproduce a Windows 10 machine without the Windows 11 variable family,
// without installing/removing fonts or changing the user's Windows settings.
namespace Gdiplus {
class MissingVariableFamily : public FontFamily {
public:
    explicit MissingVariableFamily(const WCHAR* name)
        : FontFamily(wcscmp(name, L"Segoe UI Variable Text") == 0
            ? L"Lume deliberately missing font 96342" : name) {}
};
}
#define FontFamily MissingVariableFamily
#include "platform/windows/widget_ui/LumeWidgetMenu.cpp"
#undef FontFamily

namespace {
bool MenuGhostRegression(){
    // Use precisely the menu's production paint entry, on an invisible HWND
    // and DIB. No activation, mouse input or real desktop state changes.
    for(const double scale:{1.0,1.25,1.5,2.0}){
        MenuState state;
        state.kind=MenuKind::Root;state.compact=true;state.scale=scale;
        state.rowHeight=30;state.width=Scale(&state,176);
        state.items={
            {L"\u6253\u5f00\u8bbe\u7f6e",11},
            {L"\u9501\u5b9a\u4f4d\u7f6e",12},
            {L"\u8c03\u6574\u5c42\u7ea7",0,MenuKind::LayerOrder,MenuIcon::Position},
            {L"\u5173\u95ed\u7ec4\u4ef6",1}
        };
        state.visibleRows=static_cast<int>(state.items.size());
        state.height=ContentHeight(&state);
        state.window=CreateWindowExW(0,L"STATIC",L"menu-repaint-fixture",WS_POPUP,
            0,0,state.width,state.height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        HDC dc=CreateCompatibleDC(nullptr);
        BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),state.width,-state.height,1,32,BI_RGB};
        void* bits=nullptr;HBITMAP dib=dc?CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0):nullptr;
        if(!state.window||!dc||!dib||!bits){
            if(dib)DeleteObject(dib);if(dc)DeleteDC(dc);if(state.window)DestroyWindow(state.window);return false;
        }
        auto old=SelectObject(dc,dib);
        const auto count=static_cast<size_t>(state.width)*state.height;
        auto* pixels=static_cast<DWORD*>(bits);
        const auto snapshot=[&]{
            GdiFlush();std::vector<DWORD> result;result.reserve(count);
            for(size_t i=0;i<count;++i)result.push_back(pixels[i]&0xffffffu);
            return result;
        };
        std::fill_n(pixels,count,0xff234567u);
        state.hover=-1;DrawMenu(&state,dc);const auto regular=snapshot();
        state.hover=2;DrawMenu(&state,dc);const auto transitioned=snapshot();
        std::fill_n(pixels,count,0xff765432u);
        DrawMenu(&state,dc);const auto fresh=snapshot();
        const auto compare=[&](const std::vector<DWORD>& actual,const std::vector<DWORD>& expected,const char* stage){
            size_t differences=0;size_t first=0;
            for(size_t i=0;i<count;++i)if(actual[i]!=expected[i]){
                if(!differences)first=i;
                ++differences;
            }
            if(differences)std::cerr<<"FAIL "<<stage<<" at scale "<<scale
                <<" pixels="<<differences<<" first=("<<first%state.width<<','<<first/state.width
                <<") actual=0x"<<std::hex<<actual[first]<<" expected=0x"<<expected[first]
                <<std::dec<<'\n';
            return differences==0;
        };
        bool equal=regular!=fresh&&compare(transitioned,fresh,"hover transition vs fresh");
        // Compact text begins exactly where the optional icon would be painted.
        // Layer-order's injected Position icon must never overlap its first glyph.
        state.items[2].icon=MenuIcon::None;
        DrawMenu(&state,dc);
        equal=compare(snapshot(),fresh,"compact icon must not overlap text")&&equal;
        state.items[2].icon=MenuIcon::Position;
        for(unsigned iteration=0;iteration<10&&equal;++iteration){
            state.hover=-1;DrawMenu(&state,dc);equal=compare(snapshot(),regular,"normal repeated repaint");
            state.hover=2;DrawMenu(&state,dc);equal=compare(snapshot(),fresh,"hover repeated repaint")&&equal;
        }
        SelectObject(dc,old);DeleteObject(dib);DeleteDC(dc);DestroyWindow(state.window);
        if(!equal){std::cerr<<"FAIL menu hover repaint differs from fresh frame at scale "<<scale<<'\n';return false;}
    }
    std::cout<<"PASS menu normal->hover repaint of layer-order label equals fresh highlighted DIB at all four DPIs\n";
    return true;
}
}
int main(int argc,char** argv) {
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;
    if(argc==2&&std::string_view(argv[1])=="--ghost-only"){
        const bool ok=MenuGhostRegression();Gdiplus::GdiplusShutdown(token);return ok?0:1;
    }
    int failures = MenuGhostRegression()?0:1;
    for (const double scale : {1.0, 1.25, 1.5, 2.0}) {
        for (const auto kind : {MenuKind::Root, MenuKind::Size, MenuKind::Position,
                MenuKind::Material, MenuKind::CalendarTheme, MenuKind::TimeStyle}) {
            MenuState state;
            state.kind = kind;
            state.scale = scale;
            state.width = Scale(&state, kind==MenuKind::Root?kRootWidth:
                IsActionSubmenu(kind)?190:kSubmenuWidth);
            state.rowHeight = kind == MenuKind::Root ? 42 : 32;
            switch(kind){
            case MenuKind::Root:AddRootItems(&state);break;
            case MenuKind::Size:AddSizeItems(&state);break;
            case MenuKind::Position:AddPositionItems(&state);break;
            case MenuKind::Material:AddMaterialItems(&state);break;
            case MenuKind::CalendarTheme:AddCalendarThemeItems(&state);break;
            case MenuKind::TimeStyle:AddTimeStyleItems(&state);break;
            }
            state.visibleRows = static_cast<int>(state.items.size());
            state.height = ContentHeight(&state);
            state.window = CreateWindowExW(0, L"STATIC", L"font-test", WS_POPUP,
                0, 0, state.width, state.height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            HDC dc = CreateCompatibleDC(nullptr);
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), state.width, -state.height, 1, 32, BI_RGB};
            void* bits = nullptr;
            HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (!state.window || !dc || !bitmap) return 2;
            const auto previous = SelectObject(dc, bitmap);
            DrawMenu(&state, dc);
            GdiFlush();
            if(argc==2){
                const auto output=std::filesystem::path(argv[1]);std::filesystem::create_directories(output);
                Gdiplus::Bitmap preview(state.width,state.height,state.width*4,PixelFormat32bppRGB,static_cast<BYTE*>(bits));
                const CLSID bmpEncoder{0x557cf400,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
                const auto path=output/("menu-"+std::to_string(static_cast<int>(kind))+"-"+std::to_string(static_cast<int>(scale*96))+".bmp");
                if(preview.Save(path.c_str(),&bmpEncoder)!=Gdiplus::Ok)++failures;
            }
            for (int row = 0; row < state.visibleRows; ++row) {
                if(state.items[row].separator)continue;
                const auto rect = ItemRect(&state, row);
                unsigned ink = 0;
                for (int y = rect.top; y < rect.bottom; ++y)
                    for (int x = Scale(&state, 47); x < state.width - Scale(&state, 23); ++x) {
                        const auto pixel = static_cast<const DWORD*>(bits)[y * state.width + x];
                        if ((pixel & 255) != ((pixel >> 8) & 255) || (pixel & 255) != ((pixel >> 16) & 255)) {
                            std::cerr << "FAIL colored text fringe\n";
                            ++failures;
                            break;
                        }
                        if ((pixel & 255) < 160 && ((pixel >> 8) & 255) < 160 && ((pixel >> 16) & 255) < 160) ++ink;
                    }
                if (ink < 20) {
                    std::cerr << "FAIL menu label ink: scale=" << scale << " row=" << row << '\n';
                    ++failures;
                }
            }
            SelectObject(dc, previous);
            DeleteObject(bitmap);
            DeleteDC(dc);
            DestroyWindow(state.window);
        }
    }
    {
        MenuState state;
        state.items = {{L"禁用", 9, MenuKind::Root, MenuIcon::None, false, false, false},
            {L"", 0, MenuKind::Root, MenuIcon::None, true}, {L"复制", 2}, {L"关闭", 3}};
        state.visibleRows = 4;
        state.window = CreateWindowExW(0, L"STATIC", L"menu-keys", WS_POPUP,
            0, 0, 250, 180, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        SetWindowLongPtrW(state.window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
        if (HitTest(&state, POINT{50, 20}) != -1) ++failures;
        WindowProc(state.window, WM_KEYDOWN, VK_DOWN, 0);
        if (state.hover != 2) ++failures;
        WindowProc(state.window, WM_KEYDOWN, VK_RETURN, 0);
        if (!state.done || state.result != 2) ++failures;
        DestroyWindow(state.window);
    }
    Gdiplus::GdiplusShutdown(token);
    if (failures) return 1;
    std::cout << "PASS root and all five submenu families at 96/120/144/192 DPI\n";
    return 0;
}
