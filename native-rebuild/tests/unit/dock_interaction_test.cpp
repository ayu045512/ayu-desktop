// Regress the user-visible running Dock path, on a private desktop by default.
#include "platform/windows/dock/dock_window.h"
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/control_center/classic_tray.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/dock/dock_attention.h"
#include "platform/windows/dock/dock_handoff_motion.h"
#include "platform/windows/dock/dock_desktop_layer.h"
#include "core/taskbar/edition_lock.h"
#include <cmath>
#include <atomic>
#include <thread>
#include "platform/windows/dock/dock_slots.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include <windowsx.h>
#include <objbase.h>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace lume::platform::windows;
using lume::dock::Item;
using lume::dock::Kind;
namespace {
void Check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); std::fflush(stderr); std::exit(1); }
}
void Pump(DWORD ms) {
    const auto end = GetTickCount64() + ms;
    do {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            // Synthetic mouse input, independent of the user's real cursor.
            if (msg.message == WM_MOUSELEAVE) continue;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        Sleep(2);
    } while (GetTickCount64() < end);
}
// Private-desktop, cross-thread fixture: no user windows, screen capture or GPU.
void RestoreScenario() {
    std::atomic<HWND> published{nullptr};
    std::thread owner([&] {
        WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"AyuRestoreTest";
        cls.lpfnWndProc=[](HWND hwnd,UINT message,WPARAM w,LPARAM l)->LRESULT {
            if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
            return DefWindowProcW(hwnd,message,w,l);
        };
        Check(RegisterClassW(&cls)!=0,"register restore fixture window");
        const auto window=CreateWindowExW(0,cls.lpszClassName,L"Restore fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
            40,40,320,220,nullptr,nullptr,cls.hInstance,nullptr);
        Check(window!=nullptr,"create cross-thread restore fixture");
        published.store(window);
        MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0)DispatchMessageW(&msg);
    });
    const auto wait=[&](auto condition,const char* why) {
        const auto deadline=GetTickCount64()+3000;
        while(!condition()&&GetTickCount64()<deadline)Pump(10);
        Check(condition(),why);
    };
    wait([&]{return published.load()!=nullptr;},"restore fixture starts");
    const auto hwnd=published.load();const auto handle=reinterpret_cast<std::uint64_t>(hwnd);
    // Call the exact request shared by running/pinned activation after
    // foreground selection. This desktop is intentionally never activated.
    dock_sources::MinimizeFromDock(hwnd,false);
    wait([&]{return IsIconic(hwnd)!=FALSE;},"cross-thread Dock normal minimize completed");
    dock_sources::FocusWindow(handle);
    wait([&]{return !IsIconic(hwnd);},"preview activation restores a minimized window");
    Check(!IsZoomed(hwnd),"normal restore preserves normal placement");
    Check(ShowWindowAsync(hwnd,SW_MAXIMIZE)!=FALSE,"request maximize");
    wait([&]{return IsZoomed(hwnd)!=FALSE&&!IsIconic(hwnd);},"fixture maximized");
    dock_sources::MinimizeFromDock(hwnd,true);
    wait([&]{return IsIconic(hwnd)!=FALSE;},"cross-thread Dock animated minimize completed");
    dock_sources::ActivateWindow(handle,true);
    wait([&]{return !IsIconic(hwnd);},"running activation restores a minimized window");
    Check(IsZoomed(hwnd),"restoration preserves previous maximized placement");
    dock_sources::CancelPendingWindowRestore();
    Check(PostMessageW(hwnd,WM_CLOSE,0,0)!=FALSE,"close private fixture");
    owner.join();
    std::puts("PASS cross-thread normal and animated minimize, normal and maximized restore");
}
HWND Find(const wchar_t* name) {
    struct Search { const wchar_t* name; HWND found = nullptr; } search{name};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM data) -> BOOL {
        auto& s = *reinterpret_cast<Search*>(data);
        wchar_t cls[128]{}; GetClassNameW(hwnd, cls, 128);
        if (wcscmp(cls, s.name) == 0) { s.found = hwnd; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}
std::wstring Title(HWND window) {
    wchar_t title[512]{}; GetWindowTextW(window, title, 512); return title;
}
LPARAM At(const DockWindow& dock, std::size_t i) {
    RECT r = dock.IconBounds(i), layer{}; GetWindowRect(dock.Handle(), &layer);
    return MAKELPARAM((r.left + r.right) / 2 - layer.left, (r.top + r.bottom) / 2 - layer.top);
}
LPARAM Move(LPARAM p, int dx, int dy = 0) { return MAKELPARAM(GET_X_LPARAM(p) + dx, GET_Y_LPARAM(p) + dy); }
void Hover(DockWindow& dock, std::size_t i, DWORD settleMs = 600) {
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, 0, At(dock, i)); Pump(settleMs);
}
LPARAM Drag(DockWindow& dock, std::size_t i, int dx, int dy = 0) {
    Hover(dock, i);
    const auto p = At(dock, i);
    SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, p);
    for (int n = 1; n <= 24; ++n) {
        SendMessageW(dock.Handle(), WM_MOUSEMOVE, MK_LBUTTON, Move(p, dx * n / 24, dy * n / 24));
        Pump(16);
    }
    Pump(180);
    return Move(p, dx, dy);
}
void Release(DockWindow& dock, LPARAM p) {
    SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, p);
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0); Pump(650);
}
void CALLBACK ChoosePenultimate(HWND, UINT, UINT_PTR timer, DWORD) {
    const auto menu = Find(L"LumeWidgetMenuWindow");
    if (!menu) return;
    KillTimer(nullptr, timer);
    PostMessageW(menu, WM_KEYDOWN, VK_END, 0);
    PostMessageW(menu, WM_KEYDOWN, VK_UP, 0);
    PostMessageW(menu, WM_KEYDOWN, VK_RETURN, 0);
}
void CALLBACK ChooseFirst(HWND, UINT, UINT_PTR timer, DWORD) {
    const auto menu = Find(L"LumeWidgetMenuWindow");
    if (!menu) return;
    KillTimer(nullptr, timer);
    PostMessageW(menu, WM_KEYDOWN, VK_HOME, 0);
    PostMessageW(menu, WM_KEYDOWN, VK_RETURN, 0);
}
constexpr COLORREF FirstFixtureColor = RGB(223, 238, 250);
constexpr COLORREF SecondFixtureColor = RGB(235, 226, 248);
void PaintFixture(HWND hwnd, HDC dc, RECT rect, COLORREF color) {
    const auto brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(30, 70, 120));
    const auto title = Title(hwnd);
    DrawTextW(dc, title.c_str(), -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
LRESULT CALLBACK FixtureProcedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{}; const auto dc = BeginPaint(hwnd, &paint);
        RECT rect{}; GetClientRect(hwnd, &rect);
        PaintFixture(hwnd, dc, rect, FirstFixtureColor);
        EndPaint(hwnd, &paint); return 0;
    }
    return DefWindowProcW(hwnd, message, w, l);
}
// Publish the content of an owned test window through the normal Dock snapshot
// path so the pixel comparison also runs without a visible DWM desktop.
HANDLE FixtureSnapshot(HWND hwnd, COLORREF color) {
    const auto name = dock_slots::SnapshotName(reinterpret_cast<std::uint64_t>(hwnd));
    const auto mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        0, dock_slots::SnapshotBytes, name.c_str());
    Check(mapping && GetLastError() != ERROR_ALREADY_EXISTS, "own fixture snapshot mapping");
    auto* bytes = static_cast<unsigned char*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, dock_slots::SnapshotBytes));
    Check(bytes != nullptr, "map fixture snapshot pixels");
    auto& header = *reinterpret_cast<dock_slots::SnapshotHeader*>(bytes);
    header.serial = 1;
    header.width = dock_slots::SnapshotSide;
    header.height = header.width * 9 / 16;
    BITMAPINFO info{};
    auto& dib = info.bmiHeader;
    dib.biSize = sizeof(dib);
    dib.biWidth = header.width;
    dib.biHeight = -header.height;
    dib.biPlanes = 1;
    dib.biBitCount = 32;
    dib.biCompression = BI_RGB;
    void* nativePixels = nullptr;
    const auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &nativePixels, nullptr, 0);
    const auto dc = CreateCompatibleDC(nullptr);
    Check(bitmap && nativePixels && dc, "create fixture snapshot surface");
    const auto previous = SelectObject(dc, bitmap);
    PaintFixture(hwnd, dc, {0, 0, header.width, header.height}, color);
    GdiFlush();
    const auto* source = static_cast<const std::uint32_t*>(nativePixels);
    auto* destination = reinterpret_cast<std::uint32_t*>(bytes + sizeof(header));
    for (LONG i = 0; i < header.width * header.height; ++i) destination[i] = source[i] | 0xff000000U;
    SelectObject(dc, previous);
    DeleteDC(dc);
    DeleteObject(bitmap);
    InterlockedExchange(&header.serial, 2);
    UnmapViewOfFile(bytes);
    return mapping;
}
void ExportPreview(const WidgetBitmap& bitmap) {
    const DWORD size = GetEnvironmentVariableW(L"LUME_DOCK_PREVIEW_BMP", nullptr, 0);
    if (!size) return;
    std::wstring path(size, L'\0');
    const DWORD written = GetEnvironmentVariableW(L"LUME_DOCK_PREVIEW_BMP", path.data(), size);
    Check(written && written < size, "read Dock preview export path");

    // Flatten the premultiplied preview over a fixed neutral backdrop.
    auto pixels = bitmap.pixels;
    for (auto& pixel : pixels) {
        const unsigned remaining = 255 - (pixel >> 24);
        pixel = (pixel & 0xffffffU) + ((remaining * 83 / 255) << 16) +
            ((remaining * 94 / 255) << 8) + (remaining * 112 / 255);
    }
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = static_cast<LONG>(bitmap.width);
    info.biHeight = -static_cast<LONG>(bitmap.height);
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biCompression = BI_RGB;
    info.biSizeImage = static_cast<DWORD>(pixels.size() * sizeof(pixels[0]));
    BITMAPFILEHEADER file{};
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(info);
    file.bfSize = file.bfOffBits + info.biSizeImage;
    FILE* stream = nullptr;
    Check(_wfopen_s(&stream, path.c_str(), L"wb") == 0 && stream, "open Dock preview export");
    const bool saved = std::fwrite(&file, sizeof(file), 1, stream) == 1 &&
        std::fwrite(&info, sizeof(info), 1, stream) == 1 &&
        std::fwrite(pixels.data(), sizeof(pixels[0]), pixels.size(), stream) == pixels.size();
    Check(std::fclose(stream) == 0 && saved, "save rendered Dock preview");
}
void AttentionScenario() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768]{}; GetModuleFileNameW(nullptr,path,32768);
    auto cmd=std::wstring(L"\"")+path+L"\" --close-fixture";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION child{};
    Check(CreateProcessW(path,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&child),"create external attention fixture");
    CloseHandle(child.hThread);
    auto title=L"QyCloseFixture-"+std::to_wstring(child.dwProcessId);
    HWND source=nullptr;
    for(unsigned i=0;i<120&&!source;i++){source=FindWindowW(L"STATIC",title.c_str());Pump(15);}
    Check(source!=nullptr,"find external attention window");
    HWND neutral=CreateWindowExW(0,L"STATIC",L"Neutral fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,400,400,300,200,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    SetForegroundWindow(neutral);Pump(100);
    Item app{Kind::Pinned,"C:/test.lnk","Fixture",true};
    app.target=OrganizerUtf8(path);
    Item unrelated{Kind::Pinned,"C:/other.exe","Other",true};
    DockAttention tracker;
    Check(!tracker.Flash(source,source),"ignore flash from already foreground app");
    Check(tracker.Flash(source,neutral)&&tracker.Has(app)&&!tracker.Has(unrelated),"flash keyed to real executable");
    Check(!tracker.Flash(source,neutral),"duplicate flash does not accumulate");
    Check(tracker.Reconcile(source)&&tracker.Empty(),"activating app clears badge");
    Item alias{Kind::Pinned,"C:/launcher.lnk","Alias",true};
    alias.animationWindows={reinterpret_cast<std::uint64_t>(source)};
    Check(tracker.Flash(source,neutral)&&tracker.Has(alias),"running shortcut alias resolves through HWND");
    DockWindowPorts ports; ports.publishSlots=false;
    ports.icon=[](const Item&){auto bitmap=std::make_shared<WidgetBitmap>();bitmap->width=bitmap->height=48;bitmap->pixels.assign(48*48,0xff3388cc);return bitmap;};
    DockWindow dock(GetModuleHandleW(nullptr),ports);
    DockAppearance look;look.transparent=true;
    Check(dock.Show({app,unrelated},look),"show attention fixture Dock");
    Pump(200);
    HWND receiver=Find(L"LumeDockAttentionReceiver");
    Check(receiver!=nullptr,"register hidden shell hook receiver");
    const auto message=RegisterWindowMessageW(L"SHELLHOOK");
    auto red=[&](){
        const auto& bitmap=dock.IconLayerBitmap();
        return std::count_if(bitmap.pixels.begin(),bitmap.pixels.end(),[](auto pixel){return (pixel&0x00ffffff)==0x00ff453a;});
    };
    Check(red()==0,"no badge before attention");
    // Exercise the registered message path with a real cross-process HWND.
    // Private desktops have no Explorer to generate FlashWindowEx notifications.
    FLASHWINFO flash{sizeof(flash),source,FLASHW_TRAY,2,0};
    FlashWindowEx(&flash);Pump(250);
    if (red()>0) std::puts("PASS genuine FlashWindowEx shell delivery on isolated desktop");
    else {
        std::puts("INFO no native flash delivery on private desktop; using registered shell message fixture");
        SendMessageW(receiver,message,HSHELL_FLASH,reinterpret_cast<LPARAM>(source));Pump(100);
    }
    Check(red()>0,"paint red badge on the composited Dock");
    Check(dock.Show({unrelated,app},look),"reorder and refresh with pending attention");Pump(200);
    Check(red()>0,"badge retained across refresh and reorder");
    look.iconScale=55;
    Check(dock.Show({app,unrelated},look),"show compact-scale icon");Pump(200);
    Check(red()>0,"badge survives scaled rendering");
    PostMessageW(source,WM_CLOSE,0,0);
    Check(WaitForSingleObject(child.hProcess,3000)==WAIT_OBJECT_0,"close external attention window");
    Pump(800);
    Check(tracker.Reconcile(neutral)&&tracker.Empty(),"destroyed HWND clears tracked attention");
    Check(red()==0,"closed app clears badge from real Dock surface");
    dock.Stop();Check(!IsWindow(receiver),"receiver removed on Dock stop");
    DestroyWindow(neutral);CloseHandle(child.hProcess);CoUninitialize();
    std::puts("PASS shell attention message, native badge pixels, duplicate, activation, alias, refresh, scaling and cleanup");
}
void HandoffScenario() {
    using lume::taskbar::DockOwner;
    using lume::taskbar::dockOwner;
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    dockOwner=DockOwner::Dock;
    DockAppearance look;look.followTaskbarOwner=true;look.nativeHandoff=true;
    look.hideWhenNativeTaskbarUnlocked=true;look.transparent=true;
    DockWindow dock(GetModuleHandleW(nullptr),{});
    Check(dock.Show({{Kind::Pinned,"fixture.exe","Fixture"}},look),"show real Dock");
    Pump(150);
    const auto signal=[&](DockOwner owner){dockOwner=owner;dock.SyncTaskbarOwner();};
    Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle()),"initial Dock visible");
    const auto plain=dock.IconBounds(0);
    BOOL animations=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
    POINT point{(plain.left+plain.right)/2,(plain.top+plain.bottom)/2};
    ScreenToClient(dock.Handle(),&point);
    if(animations){
        SendMessageW(dock.Handle(),WM_MOUSEMOVE,0,MAKELPARAM(point.x,point.y));
        for(int n=0;n<20;++n){Pump(10);SendMessageW(dock.Handle(),WM_APP+0x7c1,0,0);}
        Check(dock.ScaleOf(0)>1.15f,"native test starts with an actually magnified Dock");
    }
    for(int i=0;i<5;++i){
        signal(DockOwner::Windows);
        Check(!IsWindowVisible(dock.Handle())&&!IsWindowVisible(dock.BarHandle()),"native owner hides both layers immediately");
        signal(DockOwner::Dock);
        Check(std::abs(dock.ScaleOf(0)-1.f)<.002f,"first native reveal uses configured scale, not old hover");
        const auto restored=dock.IconBounds(0);
        Check(restored.right-restored.left==plain.right-plain.left,"first revealed icon width is the configured width");
        Pump(50);
        Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle()),"Dock restored on original direct path");
    }
    signal(DockOwner::Fullscreen);
    Check(!IsWindowVisible(dock.Handle())&&!IsWindowVisible(dock.BarHandle()),"fullscreen immediately suppresses both layers");
    signal(DockOwner::Dock);Pump(50);
    Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle()),"fullscreen exit direct restore");
    dock.Stop();dockOwner=DockOwner::Inactive;CoUninitialize();
    std::puts("PASS legacy direct native ownership, rapid repeated switching and fullscreen");
}
void Scenario(bool visual) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW wc{}; wc.lpfnWndProc = FixtureProcedure; wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"LumeDockInteractionFixture"; wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    RegisterClassW(&wc);
    HWND first = CreateWindowExW(0, wc.lpszClassName, L"文档一 · Lume 预览验证", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        100, 100, 620, 360, nullptr, nullptr, wc.hInstance, nullptr);
    HWND second = CreateWindowExW(0, wc.lpszClassName, L"文档二 · Lume 预览验证", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        180, 140, 620, 360, nullptr, nullptr, wc.hInstance, nullptr);
    Check(first && second, "fixture windows created");
    ShowWindow(first, SW_SHOWNOACTIVATE); ShowWindow(second, SW_SHOWNOACTIVATE);
    UpdateWindow(first); UpdateWindow(second);
    const auto h1 = reinterpret_cast<std::uint64_t>(first), h2 = reinterpret_cast<std::uint64_t>(second);
    std::vector<lume::dock::ProgramWindow> windows{{"C:/A.exe", "文档一", h1, false}};
    std::string activated, contextual, discarded;
    std::uint64_t selected = 0;
    unsigned places = 0, collections = 0, activations = 0;
    DockWindow* view = nullptr;
    DockWindowPorts ports;
    ports.slotsName = L"Local\\LumeDockInteractionSlots-" + std::to_wstring(GetCurrentProcessId());
    ports.icon = [](const Item&) {
        auto image = std::make_shared<WidgetBitmap>(); image->width = image->height = 48;
        image->pixels.assign(48 * 48, 0xff3388cc); return image;
    };
    ports.windowsFor = [&](const Item&) { return windows; };
    ports.focusWindow = [&](std::uint64_t handle) { selected = handle; dock_sources::FocusWindow(handle); };
    ports.activate = [&](std::size_t i) { ++activations; activated = view->ItemAt(i)->path; };
    ports.context = [&](std::size_t i, POINT) { contextual = view->ItemAt(i)->path; };
    ports.place = [&](std::size_t, std::size_t, std::size_t) { ++places; };
    ports.collect = [&](const std::string&, const std::string&) { ++collections; return true; };
    ports.discard = [&](const Item& item) { discarded = item.path; };
    DockWindow dock(wc.hInstance, ports); view = &dock;
    std::vector<Item> items{{Kind::Launchpad}, {Kind::Collection, "collection:fixture", "收纳"},
        {Kind::Pinned, "C:/pin1.exe", "左一", false, 0}, {Kind::Pinned, "C:/pin2.exe", "左二", false, 1},
        {Kind::Separator}, {Kind::Running, "C:/A.exe", "应用 A", true},
        {Kind::Running, "C:/B.exe", "应用 B", true}, {Kind::Running, "C:/C.exe", "应用 C", true}};
    // Only the application area is visible. Observe the real popup moving inward on each edge.
    Item pinned{Kind::Pinned, "C:/A.lnk", "Pinned A", true, 0};
    pinned.target = windows.front().executable;
    for (auto edge : {lume::dock::Edge::Bottom, lume::dock::Edge::Top, lume::dock::Edge::Left, lume::dock::Edge::Right}) {
        DockAppearance look;
        look.edge = edge;
        look.transparent = true;
        Check(dock.Show({pinned, items[3]}, look), "show pinned apps without a running area");
        Pump(300);
        Hover(dock, 1);
        HWND gallery = Find(L"LumeNativeDockPreview");
        Check(!gallery || !IsWindowVisible(gallery), "closed pin has no gallery");
        SendMessageW(dock.Handle(), WM_MOUSEMOVE, 0, At(dock, 0));
        const auto timeout = GetTickCount64() + 220;
        do { Pump(3); gallery = Find(L"LumeNativeDockPreview"); }
        while ((!gallery || !IsWindowVisible(gallery)) && GetTickCount64() < timeout);
        Check(gallery && IsWindowVisible(gallery), "running pin shows the gallery on hover without a long delay");
        RECT start{}, end{};
        GetWindowRect(gallery, &start); Pump(300); GetWindowRect(gallery, &end);
        Check(end.left == start.left && end.top == start.top, "gallery opens at its final position without a slide");
    }
    // Two similar Explorer-style windows: the gallery uses each current HWND
    // caption even when its enumerated entry held an older title.
    DockAppearance leftPreview;
    leftPreview.edge = lume::dock::Edge::Left;
    leftPreview.transparent = true;
    leftPreview.iconScale = 125;
    windows.push_back({"C:/A.exe", "过期的窗口标题", h2, false});
    SetWindowTextW(first, L"主文件夹");
    SetWindowTextW(second, L"jmetter");
    const auto firstSnapshot = FixtureSnapshot(first, FirstFixtureColor);
    const auto secondSnapshot = FixtureSnapshot(second, SecondFixtureColor);
    auto previewItem = items[5];
    previewItem.window = h1;
    Check(dock.Show({previewItem}, leftPreview), "show running preview on an enlarged left Dock");
    Pump(300);
    Hover(dock, 0);
    Pump(250);
    const HWND leftGallery = Find(L"LumeNativeDockPreview");
    RECT leftGalleryBounds{}, leftBarBounds{};
    const auto leftMonitor = MonitorFromWindow(dock.Handle(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO leftMonitorInfo{sizeof(leftMonitorInfo)};
    Check(leftGallery && IsWindowVisible(leftGallery) && GetWindowRect(leftGallery, &leftGalleryBounds) &&
          GetWindowRect(dock.BarHandle(), &leftBarBounds) && GetMonitorInfoW(leftMonitor, &leftMonitorInfo),
          "left gallery and work area are available");
    Check(leftGalleryBounds.left >= leftBarBounds.right && leftGalleryBounds.top >= leftMonitorInfo.rcWork.top &&
          leftGalleryBounds.right <= leftMonitorInfo.rcWork.right && leftGalleryBounds.bottom <= leftMonitorInfo.rcWork.bottom,
          "left gallery stays inside the work area beside the enlarged Dock");
    Check(dock.PreviewCaption(h1) == L"主文件夹" && dock.PreviewCaption(h2) == L"jmetter",
          "every card draws the title of its own current source window");
    const auto& bitmap = dock.PreviewBitmap();
    const auto scale = [dpi = GetDpiForWindow(leftGallery)](int dip) { return MulDiv(dip, static_cast<int>(dpi), 96); };
    const auto width = static_cast<int>(bitmap.width);
    const auto height = static_cast<int>(bitmap.height);
    Check(width == leftGalleryBounds.right - leftGalleryBounds.left &&
        height == leftGalleryBounds.bottom - leftGalleryBounds.top &&
        bitmap.pixels.size() == static_cast<std::size_t>(width) * height &&
        width >= 2 * scale(100) && height > scale(90), "read the two rendered preview cards");
    const auto pixel = [&](int x, int y) { return bitmap.pixels[static_cast<std::size_t>(y) * bitmap.width + x]; };
    const auto alpha = [&](int x, int y) { return pixel(x, y) >> 24; };
    const int firstCenter = width / 4, secondCenter = width * 3 / 4, gap = width / 2;
    for (int y = scale(18); y <= scale(54); ++y) {
        Check(alpha(firstCenter, y) >= 230 && alpha(secondCenter, y) >= 230,
            "a continuous card surface joins each caption and thumbnail");
        Check(alpha(gap, y) == 0, "the space between the two cards stays transparent");
    }
    Check(alpha(0, 0) < 32 && alpha(width - 1, 0) < 32, "outer card corners stay rounded");
    const auto matchesColor = [](std::uint32_t actual, COLORREF expected) {
        return std::abs(static_cast<int>((actual >> 16) & 255) - GetRValue(expected)) <= 3 &&
               std::abs(static_cast<int>((actual >> 8) & 255) - GetGValue(expected)) <= 3 &&
               std::abs(static_cast<int>(actual & 255) - GetBValue(expected)) <= 3;
    };
    Check(matchesColor(pixel(firstCenter, scale(72)), FirstFixtureColor) &&
        matchesColor(pixel(secondCenter, scale(72)), SecondFixtureColor),
        "each card contains pixels from its own source window");
    ExportPreview(bitmap);

    const auto click = [&](int x, int y) {
        const auto point = MAKELPARAM(x, y);
        SendMessageW(leftGallery, WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendMessageW(leftGallery, WM_LBUTTONUP, 0, point);
    };
    click(gap, scale(28));
    Check(!selected && IsWindowVisible(leftGallery), "clicking between cards does not select a window");
    ShowWindow(second,SW_MINIMIZE);
    Check(IsIconic(second),"preview fixture begins with its selected window minimized");
    click(secondCenter, scale(28));
    Check(selected == h2 && !IsWindowVisible(leftGallery), "the former caption gap activates its card's window");
    Pump(150);
    Check(!IsIconic(second),"clicking a real preview card restores the selected window, not just its focus");
    ShowWindow(second,SW_MINIMIZE);
    Check(IsIconic(second),"running activation fixture begins minimized");
    dock_sources::ActivateWindow(h2,true);
    Pump(150);
    Check(!IsIconic(second),"animated running activation also leaves the iconic state");
    CloseHandle(secondSnapshot);
    CloseHandle(firstSnapshot);
    windows.pop_back();

    items[5].window = h1;
    Check(dock.Show(items, false), "running Dock shows"); Pump(650);
    Hover(dock, 5, 180);
    auto popup = Find(L"LumeNativeDockPreview");
    Check(popup && IsWindowVisible(popup) && Title(popup).find(L"1 个窗口") != std::wstring::npos,
        "single running window has a visible preview and count");
    Check(!(GetWindowLongPtrW(popup, GWL_EXSTYLE) & WS_EX_TRANSPARENT), "preview receives clicks");
    Check(dock.SummonTemporarily(), "summon Dock for a preview");
    SendMessageW(dock.Handle(), WM_CANCELMODE, 0, 0);
    Hover(dock, 5); Pump(250);
    RECT popupBounds{}; GetWindowRect(popup, &popupBounds);
    POINT middle{(popupBounds.left + popupBounds.right)/2, (popupBounds.top + popupBounds.bottom)/2};
    Check(IsWindowVisible(popup) && (GetWindowLongPtrW(popup, GWL_EXSTYLE) & WS_EX_TOPMOST) &&
          dock.ContainsPreviewPoint(middle), "summoned preview follows the Dock and receives clicks outside the bar");
    const int unit = static_cast<int>(GetDpiForWindow(popup));
    const auto card = [&](int column) { return MAKELPARAM(MulDiv(110 + column * 224, unit, 96), MulDiv(105, unit, 96)); };
    SendMessageW(popup, WM_LBUTTONDOWN, MK_LBUTTON, card(0));
    SendMessageW(popup, WM_LBUTTONUP, 0, card(0));
    Check(selected == h1 && !IsWindowVisible(popup), "single preview selects its HWND and dismisses");
    dock.RestoreDesktopLayer();
    Check(!dock.ContainsPreviewPoint(middle), "closing a summoned preview releases its click area");
    windows.push_back({"C:/A.exe", "文档二", h2, false});
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0); Hover(dock, 5);
    Check(IsWindowVisible(popup) && Title(popup).find(L"2 个窗口") != std::wstring::npos, "all grouped windows appear");
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0); Pump(150);
    Check(IsWindowVisible(popup), "preview stays visible while crossing the gap");
    SendMessageW(popup, WM_MOUSEMOVE, 0, card(1)); Pump(400);
    Check(IsWindowVisible(popup), "entering the preview cancels its dismissal");
    if (visual) { Pump(45000); }  // Allow a screenshot without racing the gallery timeout.
    SendMessageW(popup, WM_LBUTTONDOWN, MK_LBUTTON, card(1));
    SendMessageW(popup, WM_LBUTTONUP, 0, card(1));
    Check(selected == h2, "second card selects the second HWND");
    {
        wchar_t path[32768]{}; GetModuleFileNameW(nullptr,path,32768);
        auto cmd=std::wstring(L"\"")+path+L"\" --close-fixture";
        STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION child{};
        Check(CreateProcessW(path,cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&child)!=FALSE,"start a disposable second window");
        CloseHandle(child.hThread);
        const auto title=L"QyCloseFixture-"+std::to_wstring(child.dwProcessId);
        HWND other=nullptr;
        for(unsigned i=0;i<120&&!other;i++){other=FindWindowW(L"STATIC",title.c_str());Pump(15);}
        Check(other!=nullptr,"find the isolated external preview source");
        windows.pop_back();
        windows.push_back({"C:/A.exe","Close test",reinterpret_cast<std::uint64_t>(other),false});
        SendMessageW(dock.Handle(),WM_MOUSELEAVE,0,0); Hover(dock,5);
        const auto closePoint=MAKELPARAM(MulDiv(420,unit,96),MulDiv(20,unit,96));
        SendMessageW(popup,WM_LBUTTONDOWN,MK_LBUTTON,closePoint);
        SendMessageW(popup,WM_LBUTTONUP,0,card(0));
        Check(IsWindow(other)&&IsWindowVisible(popup),"release on a different card cancels X");
        SendMessageW(popup,WM_MOUSEMOVE,0,closePoint);
        SendMessageW(popup,WM_LBUTTONDOWN,MK_LBUTTON,closePoint);
        SendMessageW(popup,WM_LBUTTONUP,0,closePoint);
        Check(WaitForSingleObject(child.hProcess,2000)==WAIT_OBJECT_0&&!IsWindow(other)&&IsWindow(first)&&selected==h2,
            "the X closes only its own external window and does not focus another card");
        Pump(260);
        Check(IsWindowVisible(popup) && !dock.PreviewCaption(h1).empty() &&
              dock.PreviewCaption(reinterpret_cast<std::uint64_t>(other)).empty(),
              "closing one window keeps the remaining gallery visible and removes the closed card");
        Check(dock.Show(items, false) && IsWindowVisible(popup),
              "rebuilding the running items keeps the remaining gallery open");
        CloseHandle(child.hProcess);
        windows.pop_back();
        windows.push_back({"C:/A.exe","second",h2,false});
        std::puts("PASS per-window X and drag cancellation");
    }
    Hover(dock, 5);
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0); Pump(450);
    Check(!IsWindowVisible(popup), "leaving the Dock and gallery dismisses it");

    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0); Pump(600);
    const RECT left1 = dock.IconBounds(2), left2 = dock.IconBounds(3);
    const int pitch = dock.IconBounds(6).left - dock.IconBounds(5).left;
    Release(dock, Drag(dock, 5, pitch * 2 + pitch / 3));
    Check(dock.IconBounds(6).left < dock.IconBounds(7).left && dock.IconBounds(7).left < dock.IconBounds(5).left,
        "right icons actually reorder past two neighbours");
    Check(std::abs(dock.IconBounds(2).left - left1.left) <= 2 && std::abs(dock.IconBounds(3).left - left2.left) <= 2,
        "right reorder returns left icons to unchanged positions");
    Check(places == 0 && collections == 0, "right reorder never writes pinned order");
    dock.Show(items, false); Pump(650);
    Check(dock.IconBounds(7).left < dock.IconBounds(5).left, "refresh retains running order");
    SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, At(dock, 5));
    SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, At(dock, 5));
    SendMessageW(dock.Handle(), WM_RBUTTONUP, 0, At(dock, 5));
    Check(activated == "C:/A.exe" && contextual == "C:/A.exe", "reordered click and context keep application identity");
    auto count=activations;
    // Synthetic down does not change GetAsyncKeyState (equivalent to UIPI
    // returning zero), but the native timer must not destroy this press.
    SendMessageW(dock.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,At(dock,5));
    SendMessageW(dock.Handle(),WM_TIMER,0x7c6,0);
    SendMessageW(dock.Handle(),WM_LBUTTONUP,0,At(dock,5));
    Check(activations==++count&&activated=="C:/A.exe","button-up after watch tick activates exactly once");
    SendMessageW(dock.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,At(dock,5));
    Check(dock.Show(items,false),"refresh while button held");
    SendMessageW(dock.Handle(),WM_LBUTTONUP,0,At(dock,5));
    Check(activations==++count&&activated=="C:/A.exe","refresh retains the pressed identity");
    SendMessageW(dock.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,At(dock,5));
    auto reordered=items;std::swap(reordered[5],reordered[6]);
    Check(dock.Show(reordered,false),"model reorders while button held");
    SendMessageW(dock.Handle(),WM_LBUTTONUP,0,At(dock,6));
    Check(activations==++count&&activated=="C:/A.exe","release follows the surviving identity after reorder");
    Check(dock.Show(items,false),"restore model order");
    SendMessageW(dock.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,At(dock,5));
    auto withoutPressed=items;withoutPressed.erase(withoutPressed.begin()+5);
    Check(dock.Show(withoutPressed,false),"refresh removes a pressed icon");
    SendMessageW(dock.Handle(),WM_LBUTTONUP,0,At(dock,5));
    Check(activations==count,"a removed press cannot activate the replacement");
    Check(dock.Show(items,false),"restore click fixture order");Pump(650);
    SendMessageW(dock.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,At(dock,5));
    SendMessageW(dock.Handle(),WM_CANCELMODE,0,0);
    SendMessageW(dock.Handle(),WM_LBUTTONUP,0,At(dock,5));
    Check(activations==count,"explicit cancellation does not click");
    SendMessageW(dock.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,At(dock,5));
    SendMessageW(dock.Handle(),WM_MOUSEMOVE,0,At(dock,5));
    SendMessageW(dock.Handle(),WM_LBUTTONUP,0,At(dock,5));
    Check(activations==count,"a local no-button move recovers a lost release without clicking");
    for(int i=0;i<2;++i){
        SendMessageW(dock.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,At(dock,5));
        SendMessageW(dock.Handle(),WM_LBUTTONUP,0,At(dock,5));
    }
    count+=2;Check(activations==count,"two rapid running clicks are not debounced");

    Drag(dock, 5, left1.left - dock.IconBounds(5).left);
    SendMessageW(dock.Handle(), WM_KEYDOWN, VK_ESCAPE, 0); Pump(650);
    Check(places == 0 && dock.IconBounds(7).left < dock.IconBounds(5).left, "Escape cancels cross-section pinning and restores running order");
    const auto runningPoint = At(dock, 5);
    Drag(dock, 5, left1.left - dock.IconBounds(5).left);
    Release(dock, runningPoint);
    Check(places == 0 && discarded.empty(), "returning to running area before release cancels pinning");
    auto away = Drag(dock, 5, 0, -MulDiv(200, unit, 96));
    const auto ghost = Find(L"LumeNativeDockDragIcon");
    Check(dock.Removing() && ghost && IsWindowVisible(ghost) && Title(ghost) == L"关闭窗口",
        "dragging running icon outside displays close-window feedback");
    if (visual) { Pump(12000); }
    auto back = At(dock, 2);
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, MK_LBUTTON, back); Pump(250);
    Check(!dock.Removing(), "returning to Dock cancels close feedback");
    Release(dock, back);
    Check(discarded.empty() && places == 1 && collections == 0, "dropping back into the apps section pins rather than closing or collecting");
    Check(dock.IconBounds(2).left < dock.IconBounds(3).left && dock.IconBounds(3).left < dock.IconBounds(5).left,
        "left pinned icons remain before all running icons");
    away = Drag(dock, 5, 0, -MulDiv(200, unit, 96));
    auto refreshed = items; refreshed.erase(refreshed.begin() + 6);
    dock.Show(refreshed, false); // refresh while capture is held
    Release(dock, away);
    Check(discarded == "C:/A.exe", "drag-out closes the captured application despite pending refresh");
    Check(dock.IconBounds(2).left < dock.IconBounds(3).left, "drag-out preserves left order");
    SetTimer(nullptr, 0, visual ? 12000 : 30, ChoosePenultimate);
    Check(LumeWidgetMenu::ShowDockItem(dock.Handle(), {300, 300}, true, false, false, true) == 21,
        "left remove action is directly above Close Dock");
    SetTimer(nullptr, 0, visual ? 12000 : 30, ChoosePenultimate);
    Check(LumeWidgetMenu::ShowDockItem(dock.Handle(), {300, 300}, false, false, false, true, false, false, true) == 24,
        "right close-window action is directly above Close Dock");
    SetTimer(nullptr, 0, 30, ChooseFirst);
    Check(LumeWidgetMenu::ShowDockItem(dock.Handle(), {300, 300}, true, false, false, true) == 40,
        "pinned Dock menu starts with new collection instead of open location");
    dock.Stop(); DestroyWindow(first); DestroyWindow(second); CoUninitialize();
    std::puts("PASS single/multiple previews, unified cards on a scaled left Dock, preview selection, gap transition, running reorder/refresh/cancel/identity, drag-out/back, section isolation, bottom menu actions");
}
}
int wmain(int argc, wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if(argc==3&&!wcscmp(argv[1],L"--live-messenger-cycle")){
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"initialize approved real messenger test");
        const auto exe=OrganizerUtf8(argv[2]);
        // Find the real chat-shaped primary frame even when closed to tray,
        // never mistake small sign-in frames or Electron helper windows for it.
        struct Scan {std::wstring path;HWND frame=nullptr;unsigned count=0;long long area=0;DWORD owner=0;bool ambiguous=false;} scan{argv[2]};
        EnumWindows([](HWND h,LPARAM data)->BOOL{
            auto& out=*reinterpret_cast<Scan*>(data);
            DWORD pid=0;GetWindowThreadProcessId(h,&pid);
            if(!pid||GetWindow(h,GW_OWNER)||!IsWindowEnabled(h))return TRUE;
            HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
            if(!process)return TRUE;
            wchar_t path[32768]{};DWORD len=ARRAYSIZE(path);
            bool exact=QueryFullProcessImageNameW(process,0,path,&len)&&!_wcsicmp(path,out.path.c_str());
            CloseHandle(process);if(!exact)return TRUE;
            wchar_t cls[96]{},caption[32]{};GetClassNameW(h,cls,96);GetWindowTextW(h,caption,32);
            RECT bounds{};WINDOWPLACEMENT wp{sizeof(wp)};
            if(IsIconic(h)&&GetWindowPlacement(h,&wp))bounds=wp.rcNormalPosition;else GetWindowRect(h,&bounds);
            if(dock_sources::IsQQChatFrame(cls,caption,bounds,GetDpiForWindow(h))||
               dock_sources::IsWeixinChatFrame(cls,caption,bounds,GetDpiForWindow(h))){
                ++out.count;if(out.owner&&out.owner!=pid)out.ambiguous=true;out.owner=pid;
                const long long area=static_cast<long long>(bounds.right-bounds.left)*(bounds.bottom-bounds.top);
                const bool visible=IsWindowVisible(h)!=FALSE;
                if(!out.frame||(visible&&!IsWindowVisible(out.frame))||
                  (visible==(IsWindowVisible(out.frame)!=FALSE)&&area>out.area)){out.frame=h;out.area=area;}
            }
            return TRUE;
        },reinterpret_cast<LPARAM>(&scan));
        Check(scan.count&&scan.frame&&!scan.ambiguous,"existing messenger primary frame and helpers belong to one process");
        const HWND w=scan.frame;DWORD pid=0;GetWindowThreadProcessId(w,&pid);
        auto exactPids=[&]{
            std::set<DWORD> ids;HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
            if(snap==INVALID_HANDLE_VALUE)return ids;PROCESSENTRY32W e{sizeof(e)};
            for(BOOL ok=Process32FirstW(snap,&e);ok;ok=Process32NextW(snap,&e)){
                if(_wcsicmp(e.szExeFile,L"QQ.exe")&&_wcsicmp(e.szExeFile,L"QQNT.exe")&&_wcsicmp(e.szExeFile,L"Weixin.exe")&&_wcsicmp(e.szExeFile,L"WeChat.exe"))continue;
                HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,e.th32ProcessID);if(!process)continue;
                wchar_t path[32768]{};DWORD len=ARRAYSIZE(path);if(QueryFullProcessImageNameW(process,0,path,&len)&&!_wcsicmp(path,argv[2]))ids.insert(e.th32ProcessID);CloseHandle(process);
            }CloseHandle(snap);return ids;
        };
        auto original=exactPids();Check(!original.empty(),"capture original messenger PIDs");
        using namespace control_center::classic;
        unsigned exactEndpoints=0;
        for(const auto& item:Read())if(MessengerIcon(item.label)){
            const auto e=ResolveEndpoint(item,w);
            if(e&&e->pid==pid)++exactEndpoints;
        }
        Check(exactEndpoints==1,"verified own messenger shell notification endpoint");
        auto active=[&]{return IsWindow(w)&&IsWindowVisible(w)&&!IsIconic(w)&&dock_sources::OwnsForegroundWindow(w,GetForegroundWindow());};
        auto wait=[](auto pred)->bool{const auto end=GetTickCount64()+2500;do{if(pred())return true;Sleep(10);}while(GetTickCount64()<end);return pred();};
        auto responsive=[&]{DWORD_PTR result=0;return SendMessageTimeoutW(w,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,150,&result)!=0&&!IsHungAppWindow(w);};
        // When the real chat is hidden, the same function must awaken it
        // without asking its executable to start again.
        if(!active()){
            const auto start=GetTickCount64();
            Check(dock_sources::ActivatePinnedProgram(exe,exe,true)&&wait(active)&&responsive(),"wake existing chat from tray/minimized state");
            std::printf("MESSENGER initial wake ms=%llu\n",GetTickCount64()-start);
        }
        for(int i=0;i<5;++i){
            Check(dock_sources::ActivatePinnedProgram(exe,exe,true)&&wait([&]{return IsIconic(w);}),"minimize existing messenger window");
            const auto start=GetTickCount64();
            Check(dock_sources::ActivatePinnedProgram(exe,exe,true)&&wait(active)&&responsive(),"same messenger restores and responds");
            DWORD current=0;GetWindowThreadProcessId(w,&current);Check(current==pid,"same original messenger process and HWND");
            std::printf("MESSENGER cycle %d wake ms=%llu\n",i+1,GetTickCount64()-start);
            Sleep(200);
        }
        Check(exactPids()==original,"no additional messenger process started");
        CoUninitialize();std::puts("PASS real messenger window cycles");return 0;
    }
    if(argc==2&&(!wcscmp(argv[1],L"--weixin-tray-probe")||!wcscmp(argv[1],L"--qq-tray-probe"))){
        using namespace control_center::classic;
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"initialize tray probe");
        const int kind=!wcscmp(argv[1],L"--qq-tray-probe")?2:1;unsigned matches=0,exact=0;
        for(const auto& item:Read())if(MessengerIcon(item.label)==kind){
            ++matches;auto endpoint=ResolveEndpoint(item);
            std::printf("Weixin tray item index=%ld center=%ld,%ld bar_visible=%d strict_endpoint=%d\n",
                item.index,item.center.x,item.center.y,IsWindowVisible(item.bar),static_cast<bool>(endpoint));
            if(!endpoint&&kind==2){
                IAccessible* acc=nullptr;
                if(SUCCEEDED(AccessibleObjectFromWindow(item.bar,static_cast<DWORD>(OBJID_CLIENT),IID_IAccessible,reinterpret_cast<void**>(&acc)))&&acc){
                    VARIANT id{};id.vt=VT_I4;id.lVal=item.index;BSTR name=nullptr;LONG count=0,x=0,y=0,w=0,h=0;
                    const auto nameHr=acc->get_accName(id,&name);acc->get_accChildCount(&count);acc->accLocation(&x,&y,&w,&h,id);
                    std::wstring clean=name?name:L"";const bool rawMatch=clean==item.label;for(auto& ch:clean)if(ch<L' ')ch=L' ';
                    DWORD_PTR buttons=0;SendMessageTimeoutW(item.bar,TB_BUTTONCOUNT,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,200,&buttons);
                    std::printf("QQ acc name_hr=%lx raw_match=%d normalized_match=%d count=%ld tb_count=%llu location=%ld,%ld,%ld,%ld\n",
                       nameHr,rawMatch,clean==item.label,count,static_cast<unsigned long long>(buttons),x,y,w,h);
                    SysFreeString(name);acc->Release();
                }
                DWORD explorer=0;GetWindowThreadProcessId(item.bar,&explorer);
                HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_READ|PROCESS_VM_WRITE,FALSE,explorer);
                if(process){
                    auto memory=VirtualAllocEx(process,nullptr,sizeof(TBBUTTON),MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
                    DWORD_PTR result=0;
                    if(memory&&SendMessageTimeoutW(item.bar,TB_GETBUTTON,item.index-1,reinterpret_cast<LPARAM>(memory),SMTO_ABORTIFHUNG|SMTO_BLOCK,200,&result)){
                        TBBUTTON button{};SIZE_T copied=0;
                        struct Record{HWND owner;UINT id,message;DWORD state,version;};Record record{};
                        if(result&&ReadProcessMemory(process,memory,&button,sizeof(button),&copied)&&copied==sizeof(button)&&button.dwData&&
                          ReadProcessMemory(process,reinterpret_cast<void*>(button.dwData),&record,sizeof(record),&copied)&&copied==sizeof(record)){
                            DWORD owner=0;const DWORD thread=GetWindowThreadProcessId(record.owner,&owner);
                            wchar_t cls[96]{};GetClassNameW(record.owner,cls,96);
                            NOTIFYICONIDENTIFIER id{};id.cbSize=sizeof(id);id.hWnd=record.owner;id.uID=record.id;RECT r{};
                            const HRESULT hr=Shell_NotifyIconGetRect(&id,&r);
                            std::printf("QQ raw index=%ld owner=%p pid=%lu tid=%lu id=%u callback=%u version=%u icon_hr=%lx rect=%ld,%ld,%ld,%ld exact_process=%d\n",
                               item.index,record.owner,owner,thread,record.id,record.message,record.version,hr,r.left,r.top,r.right,r.bottom,ProcessMatchesMessenger(owner,2));
                            std::wprintf(L"QQ owner class=%ls\n",cls);
                        }
                        VirtualFreeEx(process,memory,0,MEM_RELEASE);
                    }
                    CloseHandle(process);
                }
            }
            if(endpoint&&ProcessMatchesMessenger(endpoint->pid,kind)){
                ++exact;wchar_t ownerClass[96]{};GetClassNameW(endpoint->owner,ownerClass,96);std::wprintf(L"owner class=%ls hwnd=%p\n",ownerClass,endpoint->owner);std::printf("verified endpoint pid=%lu version=%u id=%u callback=%u\n",
                    endpoint->pid,endpoint->version,endpoint->id,endpoint->message);
            }
        }
        std::printf("matches=%u exact=%u\n",matches,exact);
        CoUninitialize();return exact==1?0:1;
    }
    if(argc>1&&!wcscmp(argv[1],L"--weixin-routing")){
        using dock_sources::IsWeixinChatFrame;
        using dock_sources::AllowWeixinColdLaunch;
        const auto qt=L"Qt51514QWindowIcon";
        const auto caption=L"\u5fae\u4fe1";
        Check(IsWeixinChatFrame(qt,caption,{673,205,1706,923},96),
              "reported Weixin chat frame matches independently of current visibility or Explorer tray");
        Check(!IsWeixinChatFrame(qt,caption,{812,328,1108,716},96),
              "same-class and caption sign-in frame cannot win over a hidden chat");
        Check(!IsWeixinChatFrame(qt,L"Settings",{673,205,1706,923},96)&&
              !IsWeixinChatFrame(L"Other",caption,{673,205,1706,923},96),
              "unrelated caption or class does not qualify for a direct show");
        Check(IsWeixinChatFrame(L"WeChatMainWndForPC",L"",{},96),"classic exact chat class is retained");
        Check(dock_sources::IsQQChatFrame(L"Chrome_WidgetWin_1",L"QQ",{467,147,1482,884},96),"large QQ Electron main window recognized");
        Check(!dock_sources::IsQQChatFrame(L"Chrome_WidgetWin_1",L"QQ",{100,100,430,560},96)&&
            !dock_sources::IsQQChatFrame(L"Electron_NotifyIconHostWindow",L"QQ",{0,0,1000,700},96),"QQ login and tray helper are not chat frames");
        Check(AllowWeixinColdLaunch(false)&&!AllowWeixinColdLaunch(true)&&!AllowWeixinColdLaunch(std::nullopt),
              "cold launch needs confirmed absence, never failed or unknown existing-instance recovery");
        using namespace control_center::classic;
        std::vector<UINT> events;
        auto delivered=[&](UINT event){events.push_back(event);return true;};
        Check(MessengerActivationEvents(2,delivered)&&events==std::vector<UINT>{WM_LBUTTONDOWN,WM_LBUTTONUP},
              "closed QQ tray recovery uses Electron native single-click, not Qt double-click");
        events.clear();
        Check(MessengerActivationEvents(1,delivered)&&events==std::vector<UINT>{WM_LBUTTONDBLCLK},
              "Weixin retains the exact single double-click notification");
        events.clear();
        Check(!MessengerActivationEvents(2,[&](UINT event){events.push_back(event);return false;})&&
              events==std::vector<UINT>{WM_LBUTTONDOWN},"failure cannot send another toggle notification");
        Check(!ExactQqTrayWindow(nullptr,[](DWORD){return true;}),"a missing notification owner is never trusted");
        // The resolver only supplies independently verified endpoints; label
        // duplicates must not block a single exact native icon.
        const TrayEndpoint qqIcon{reinterpret_cast<HWND>(123),42,1,WM_APP+1,4,{10,10}};
        auto duplicate=qqIcon;duplicate.anchor={20,20};
        const auto unique=UniqueVerifiedMessengerEndpoint({qqIcon,duplicate});
        Check(unique&&unique->owner==qqIcon.owner&&unique->anchor.x==10,
              "duplicate tray records for one verified icon produce only one activation");
        auto unrelated=qqIcon;unrelated.owner=reinterpret_cast<HWND>(456);
        Check(!UniqueVerifiedMessengerEndpoint({})&&!UniqueVerifiedMessengerEndpoint({qqIcon,unrelated}),
              "zero or multiple distinct verified icons cannot receive a guessed click");
        unrelated=qqIcon;unrelated.id=2;
        Check(!UniqueVerifiedMessengerEndpoint({qqIcon,unrelated}),"different icon ids are not duplicates");

        return 0;
    }
    if (argc > 1 && !wcscmp(argv[1], L"--packaged-resolver")) {
        Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "initialize package resolver test");
        auto ordinary = dock_sources::ResolvePackagedTarget("C:\\Program Files\\Example\\Example.exe");
        Check(!ordinary.packaged && ordinary.applicationId.empty(), "ordinary Win32 executable is untouched");
        ordinary = dock_sources::ResolvePackagedTarget("C:\\Program Files\\WindowsApps\\not-a-package\\Example.exe");
        Check(!ordinary.packaged && ordinary.applicationId.empty(), "non-package folder is not misidentified");
        if (argc == 4) {
            const auto target = dock_sources::ResolvePackagedTarget(OrganizerUtf8(argv[2]));
            Check(target.packaged && target.applicationId == argv[3], "the installed package executable maps to the expected launchable application");
            std::wprintf(L"PASS registered application: %ls\n", target.applicationId.c_str());
        }
        CoUninitialize();
        std::puts("PASS Windows package resolver preserves ordinary paths; no application launched");
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc > 1 && !wcscmp(argv[1],L"--close-fixture")) {
        const auto title=L"QyCloseFixture-"+std::to_wstring(GetCurrentProcessId());
        const auto testWindow=CreateWindowExW(0,L"STATIC",title.c_str(),WS_OVERLAPPEDWINDOW|WS_VISIBLE,
            30,30,280,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!testWindow)return 2;
        MSG msg{};
        while(IsWindow(testWindow)&&GetMessageW(&msg,nullptr,0,0)>0)DispatchMessageW(&msg);
        return 0;
    }
    if (argc > 1 && !wcscmp(argv[1], L"--handoff-fixture")) { HandoffScenario(); return 0; }
    if (argc > 1 && !wcscmp(argv[1],L"--attention-fixture")) { AttentionScenario(); return 0; }
    if (argc > 1 && !wcscmp(argv[1],L"--restore-fixture")) { RestoreScenario(); return 0; }
    const bool attention=argc>1&&!wcscmp(argv[1],L"--attention");
    const bool handoff=argc>1&&!wcscmp(argv[1],L"--handoff");
    const bool restore=argc>1&&!wcscmp(argv[1],L"--restore-only");
    if (argc > 1 && !handoff && !attention && !restore) { Scenario(wcscmp(argv[1], L"--visual") == 0); return 0; }
    const auto name = L"LumeDockInteraction-" + std::to_wstring(GetCurrentProcessId());
    HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    Check(desktop != nullptr, "create isolated desktop");
    wchar_t executable[32768]{}; GetModuleFileNameW(nullptr, executable, 32768);
    auto command = std::wstring(L"\"") + executable + (attention?L"\" --attention-fixture":handoff?L"\" --handoff-fixture":restore?L"\" --restore-fixture":L"\" --scenario");
    auto location = std::wstring(L"WinSta0\\") + name;
    STARTUPINFOW startup{}; startup.cb = sizeof(startup); startup.lpDesktop = location.data();
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE); startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE); startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION child{};
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{}; limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    Check(job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)), "bound fixture job");
    Check(CreateProcessW(executable, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW,
        nullptr, nullptr, &startup, &child), "start isolated scenario");
    Check(AssignProcessToJobObject(job, child.hProcess), "assign fixture job"); ResumeThread(child.hThread);
    Check(WaitForSingleObject(child.hProcess, 50000) == WAIT_OBJECT_0, "scenario completes");
    DWORD code = 1; GetExitCodeProcess(child.hProcess, &code);
    CloseHandle(child.hThread); CloseHandle(child.hProcess); CloseHandle(job); CloseDesktop(desktop);
    return static_cast<int>(code);
}
