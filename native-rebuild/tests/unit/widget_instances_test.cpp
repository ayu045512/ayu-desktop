// Several widgets of one kind: real almanac sessions with real preference
// files in a directory of their own.
#include "apps/shell/almanac_session.h"
#include "apps/shell/calendar_session.h"
#include "apps/shell/clock_session.h"
#include "apps/shell/glass_settings_session.h"
#include "platform/windows/widget_ui/widget_corner.h"
#include "vendor/nlohmann/json.hpp"
#include <fstream>
#include <iterator>
#include <map>
#include "apps/shell/widget_instances.h"
#include <objbase.h>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {
using lume::shell::AlmanacSession;
using lume::ui::PageCommand;
using Group = lume::shell::WidgetInstances<AlmanacSession>;

void Expect(bool ok, const char* message) { if (!ok) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); } }
bool Has(const std::wstring& text, const wchar_t* part) { return text.find(part) != std::wstring::npos; }
void Pump() { MSG message{}; while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); } }
PageCommand Instance(int number) {
    return static_cast<PageCommand>(static_cast<int>(PageCommand::AlmanacInstanceFirst) + number - 1);
}

struct Fixture {
    std::vector<std::wstring> notified;
    Group group;
    Fixture(HINSTANCE instance, const std::string& path)
        : group(path, PageCommand::AlmanacInstanceFirst, PageCommand::AlmanacEnable,
              [this](const std::wstring& state, bool) { notified.push_back(state); },
              [instance](std::string file, AlmanacSession::Notify notify) {
                  return std::make_unique<AlmanacSession>(instance, std::move(file), std::move(notify), [] {});
              },
              [](const AlmanacSession& session) { return session.Snapshot().enabled; }) {}
};
}  // namespace

int main() {
    Expect(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "COM");
    Expect(lume::ui::ParsePageCommand(L"v1|almanac|instance|1") == PageCommand::AlmanacInstanceFirst &&
           lume::ui::ParsePageCommand(L"v1|almanac|instance|16") == PageCommand::AlmanacInstanceLast &&
           lume::ui::ParsePageCommand(L"v1|almanac|instance|17") == PageCommand::Invalid &&
           lume::ui::ParsePageCommand(L"v1|almanac|instance|0") == PageCommand::Invalid, "instance commands cover 1 to 16 only");
    const auto instance = GetModuleHandleW(nullptr);
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr, exe, 32768);
    const auto root = std::filesystem::path(exe).parent_path() / "widget-instances-artifacts" / std::to_wstring(GetCurrentProcessId());
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root);
    const auto path = (root / "almanac.json").u8string();
    const auto second = std::filesystem::u8path(path + ".instance-1.json");
    {
        Fixture f(instance, path);
        namespace scope = lume::platform::windows::glass_scope;
        std::vector<uint32_t> forgotten;
        int selections = 0;
        f.group.SetGlassKind(scope::Almanac, [&](uint32_t which) { forgotten.push_back(which); }, [&] { ++selections; });
        Expect(f.group.SelectedGlassScope() == scope::Almanac, "the first widget keeps the kind's glass scope");
        Expect(f.group.Restore(), "the first widget restores");
        Expect(Has(f.group.State(), L"\"instance\":1,\"instances\":1}"), "an empty widget list keeps its valid first selection");
        auto reply = f.group.HandlePage(PageCommand::AlmanacEnable);
        Expect(reply && Has(*reply, L"\"enabled\":true") && Has(*reply, L"\"instances\":1}") && f.group.Handle(), "the first widget is enabled from the page");
        Expect(!f.group.HandlePage(PageCommand::WeatherEnable), "another kind's command is not consumed");
        const HWND first = f.group.Handle();

        // 新建: the widget's own menu entry reaches the group through its create handler.
        f.notified.clear();
        f.group.Create();
        Pump();
        Expect(Has(f.group.State(), L"\"instance\":1,\"instances\":2}"), "a second widget is on the desktop; the page still shows the first");
        Expect(!f.notified.empty() && Has(f.notified.back(), L"\"instances\":2}"), "the page learns the new count");
        Expect(std::filesystem::exists(second), "the second widget keeps its own preferences file");

        reply = f.group.HandlePage(Instance(2));
        Expect(reply && Has(*reply, L"\"instance\":2,\"instances\":2}"), "the page switches to the second widget");
        Expect(f.group.SelectedGlassScope() == scope::ForInstance(scope::Almanac, 1) && f.group.SelectedGlassScope() != scope::Almanac &&
               selections == 1, "the second widget has a glass scope of its own, and the owner hears that the page shows it");
        const HWND other = f.group.Selected().Handle();
        Expect(other && other != first && IsWindowVisible(other) && IsWindowVisible(first), "both widgets are real windows on the desktop");

        // Settings are per widget.
        Expect(!f.group->Snapshot().frosted && !f.group.Selected().Snapshot().frosted, "both start on the default material");
        reply = f.group.HandlePage(PageCommand::AlmanacFrostedGlass);
        Expect(reply && Has(*reply, L"\"material\":\"frosted-glass\"") && Has(*reply, L"\"instance\":2"), "a page command changes the selected widget");
        Expect(f.group.Selected().Snapshot().frosted && !f.group->Snapshot().frosted, "and leaves the other one as it was");

        // A native menu acts on the widget it was opened on, whichever the page shows.
        reply = f.group.HandlePage(PageCommand::AlmanacFrostedGlass, first);
        Expect(reply && f.group->Snapshot().frosted && Has(*reply, L"\"instance\":2,\"instances\":2}"),
               "a command from a widget's own menu reaches that widget; the page keeps showing the selected one");
        reply = f.group.HandlePage(PageCommand::AlmanacLiquidGlass, first);
        Expect(reply && !f.group->Snapshot().frosted && f.group.Selected().Snapshot().frosted, "the first widget is back on liquid glass");

        // Closing an added widget from its own menu removes it from the page.
        reply = f.group.HandlePage(PageCommand::AlmanacDisable, other);
        Expect(reply && Has(*reply, L"\"instance\":1,\"instances\":1}") && Has(*reply, L"\"result\":\"applied\"") && Has(*reply, L"\"enabled\":true"),
               "closing the second widget returns the page to the first and acknowledges the request");
        Expect(!IsWindow(other) && IsWindowVisible(first), "the closed widget's window is gone; the first stays");
        Expect(f.group.SelectedGlassScope() == scope::Almanac && selections == 2, "the page is back on the first widget's glass");
        reply = f.group.HandlePage(Instance(2));
        Expect(reply && Has(*reply, L"\"instance\":1,\"instances\":1}"), "there is no second widget to select any more");

        // The freed slot starts over from the defaults.
        forgotten.clear();
        f.group.Create();
        Expect(forgotten.size() == 1 && forgotten[0] == scope::ForInstance(scope::Almanac, 1), "reusing a slot forgets its glass settings too");
        Pump();
        reply = f.group.HandlePage(Instance(2));
        Expect(reply && Has(*reply, L"\"instance\":2,\"instances\":2}") && !f.group.Selected().Snapshot().frosted,
               "a new widget in the reused slot does not inherit the closed one's settings");
        reply = f.group.HandlePage(PageCommand::AlmanacFrostedGlass);
        Expect(reply && f.group.Selected().Snapshot().frosted, "the new widget takes its own material");
        f.group.Shutdown();
    }
    {
        // Next start: both widgets come back with their own settings.
        Fixture f(instance, path);
        Expect(f.group.Restore(), "restores after a restart");
        Expect(Has(f.group.State(), L"\"instance\":1,\"instances\":2}"), "both widgets are restored");
        auto reply = f.group.HandlePage(Instance(2));
        Expect(reply && Has(*reply, L"\"material\":\"frosted-glass\"") && !f.group->Snapshot().frosted, "each with the material it was left with");
        // The component list's switch is for the whole kind, whichever widget the page shows.
        const HWND added = f.group.Selected().Handle();
        Expect(f.group.Handle() && added && added != f.group.Handle(), "two windows before the switch");
        reply = f.group.HandlePage(PageCommand::AlmanacDisable);
        Expect(reply && Has(*reply, L"\"enabled\":false") && Has(*reply, L"\"result\":\"applied\"") && !f.group.Handle() && !IsWindow(added),
               "switching the kind off takes every widget of it from the desktop");
        Expect(std::filesystem::exists(std::filesystem::u8path(path + ".paused")) && std::filesystem::exists(second),
               "the added widget is paused, not closed: its slot and its file are kept");
        f.group.Shutdown();
    }
    {
        // Off holds over a restart, and on brings back what off had taken.
        Fixture f(instance, path);
        Expect(f.group.Restore() && !f.group.Handle() && Has(f.group.State(), L"\"enabled\":false"), "after a restart the kind is still off");
        auto reply = f.group.HandlePage(PageCommand::AlmanacEnable);
        Expect(reply && Has(*reply, L"\"enabled\":true") && f.group.Handle(), "switching it on shows the first widget");
        int windows = 0;
        f.group.ForEach([&](AlmanacSession& session) { if (session.Handle() && session.Snapshot().enabled) ++windows; });
        Expect(windows >= 2 && Has(f.group.State(), L"\"instances\":"), "and the added one with it");
        reply = f.group.HandlePage(Instance(2));
        Expect(reply && Has(*reply, L"\"instance\":2,") && Has(*reply, L"\"material\":\"frosted-glass\""), "with the settings it had");
        Expect(!std::filesystem::exists(std::filesystem::u8path(path + ".paused")), "nothing is paused any more");
        f.group.Shutdown();
    }
    {
        // Glass settings and corner radius are kept per widget: the page names
        // the component and means the widget it shows.
        namespace scope = lume::platform::windows::glass_scope;
        namespace corner = lume::platform::windows::widget_corner;
        const auto glassPath = (root / "glass-settings.json").u8string();
        const uint32_t added = scope::ForInstance(scope::Almanac, 1);
        Expect(scope::KindOf(added) == scope::Almanac && scope::SlotOf(added) == 1 && scope::KindOf(scope::Almanac) == scope::Almanac &&
               scope::SlotOf(scope::Almanac) == 0 && added < corner::Scopes, "an added widget's scope maps back to its kind and slot");
        const auto set = [](const char* key, double value) {
            return std::wstring(L"{\"version\":1,\"scope\":\"glass-settings\",\"action\":\"set\",\"component\":\"almanac\",\"key\":\"") +
                std::wstring(key, key + std::strlen(key)) + L"\",\"value\":" + std::to_wstring(value) + L",\"final\":true}";
        };
        const auto almanacPart = [](const std::wstring& state) { return state.substr(state.find(L"\"almanac\":")); };
        {
            uint32_t shown = scope::Almanac;
            lume::shell::GlassSettingsSession glass(glassPath);
            glass.SetResolver([&](uint32_t kind) { return kind == scope::Almanac ? shown : kind; });
            auto reply = glass.Handle(set("cornerRadius", 10));
            Expect(reply && Has(almanacPart(*reply), L"\"cornerRadius\":10.0") && corner::Resolve(scope::Almanac, 22) == 10 &&
                   corner::Resolve(added, 22) == 22, "the first widget's radius is set; the added one keeps the default");
            glass.Handle(set("acrylicOpacity", 21));
            shown = added;
            Expect(Has(almanacPart(glass.State()), L"\"cornerRadius\":22.0") &&
                   Has(almanacPart(glass.State()), L"\"acrylicOpacity\":66"), "the page shows the added widget's own defaults");
            reply = glass.Handle(set("cornerRadius", 30));
            glass.Handle(set("refThickness", 44));
            glass.Handle(set("acrylicColor", 0x204060));
            glass.Handle(set("acrylicOpacity", 74));
            Expect(reply && corner::Resolve(added, 22) == 30 && corner::Resolve(scope::Almanac, 22) == 10 &&
                   Has(almanacPart(glass.State()), L"\"refThickness\":44.0"), "the added widget takes its own radius and glass");
            shown = scope::Almanac;
            Expect(Has(almanacPart(glass.State()), L"\"cornerRadius\":10.0") && Has(almanacPart(glass.State()), L"\"refThickness\":20.0"),
                   "the first widget's values are untouched");
        }
        std::ifstream stored(std::filesystem::u8path(glassPath), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(stored)), std::istreambuf_iterator<char>());
        Expect(text.find("\"almanac\"") != std::string::npos && text.find("\"almanac.1\"") != std::string::npos, "both widgets are stored, the added one under almanac.1");
        {
            uint32_t shown = added;
            lume::shell::GlassSettingsSession glass(glassPath);
            glass.SetResolver([&](uint32_t kind) { return kind == scope::Almanac ? shown : kind; });
            Expect(corner::Resolve(added, 22) == 30 && corner::Resolve(scope::Almanac, 22) == 10 &&
                   Has(almanacPart(glass.State()), L"\"refThickness\":44.0") &&
                   Has(almanacPart(glass.State()), L"\"acrylicColor\":2113632") &&
                   Has(almanacPart(glass.State()), L"\"acrylicOpacity\":74"), "glass, radius and acrylic settings come back after a restart");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"reset","component":"almanac","target":"acrylic"})");
            Expect(Has(almanacPart(glass.State()), L"\"acrylicOpacity\":66") &&
                   Has(almanacPart(glass.State()), L"\"refThickness\":44.0") &&
                   corner::Resolve(added, 22) == 30, "acrylic reset preserves the chosen widget's glass and shape");
            glass.ResetScope(added);
            Expect(corner::Resolve(added, 22) == 22 && corner::Resolve(scope::Almanac, 22) == 10 &&
                   Has(almanacPart(glass.State()), L"\"refThickness\":20.0"), "a reused slot starts from the default glass; the first widget keeps its own");
            shown = scope::Almanac;
            Expect(Has(almanacPart(glass.State()), L"\"acrylicOpacity\":21"), "the first widget keeps its own acrylic values");
            glass.Reset("almanac");
            Expect(corner::Resolve(scope::Almanac, 22) == 22, "the page's restore-defaults puts the shown widget back");
            glass.Flush();
        }
    }
    {
        // The nine-theme surface protocol is global but the user's outline is
        // separate. Persist, restore and exercise real per-scope native settings,
        // including the new four component kinds, without opening any widget.
        namespace scope=lume::platform::windows::glass_scope;
        namespace outline=lume::platform::windows::selection_outline;
        using lume::shell::ThemeMaterial;
        using Json=nlohmann::json;
        const auto themePath=(root/"theme-settings.json").u8string();
        int modeCalls=0,outlineCalls=0;
        const auto read=[](const std::wstring& state){return Json::parse(state);};
        const auto selectTheme=LR"({"version":1,"scope":"glass-settings","action":"theme","preset":4,"material":"frosted-glass","color":3368601,"saturation":100,"brightness":100,"transparency":40})";
        const auto gradient=LR"({"version":1,"scope":"glass-settings","action":"outline","mode":1,"colorA":1193046,"colorB":5614165})";
        const auto solid=LR"({"version":1,"scope":"glass-settings","action":"outline","mode":2,"colorA":11259375,"colorB":5614165})";
        Json theme,components;
        {
            lume::shell::GlassSettingsSession glass(themePath);
            glass.SetThemeMaterialHandler([&](ThemeMaterial mode){++modeCalls;return mode==ThemeMaterial::Frosted;});
            glass.SetOutlineHandler([&]{++outlineCalls;});
            Expect(read(glass.State())["theme"].is_null()&&outline::Get().mode==outline::Mode::Off,"fresh preferences do not apply a theme or outline");
            Expect(glass.Handle(gradient).has_value()&&outlineCalls==1&&modeCalls==0&&outline::Get().mode==outline::Mode::Gradient,
                "a separate gradient setting does not invoke material selection");
            const auto originalOutline=read(glass.State())["outline"];
            Expect(glass.Handle(selectTheme).has_value()&&modeCalls==1&&outlineCalls==1,"theme picks the material once and does not invoke outline handling");
            const auto savedTheme=read(glass.State())["theme"];
            const auto preview1=LR"({"version":1,"scope":"glass-settings","action":"theme","preset":0,"material":"frosted-glass","color":3368601,"saturation":100,"brightness":100,"transparency":40,"parameters":{"frostBlur":31},"final":false})";
            const auto preview2=LR"({"version":1,"scope":"glass-settings","action":"theme","preset":0,"material":"frosted-glass","color":3368601,"saturation":100,"brightness":100,"transparency":40,"parameters":{"frostBlur":37},"final":false})";
            const auto final2=LR"({"version":1,"scope":"glass-settings","action":"theme","preset":0,"material":"frosted-glass","color":3368601,"saturation":100,"brightness":100,"transparency":40,"parameters":{"frostBlur":37},"final":true})";
            Expect(!glass.Handle(preview1).has_value()&&!glass.Handle(preview2).has_value()&&modeCalls==1,"live optical previews never repeat expensive material selection callbacks");
            Expect(read(glass.State())["components"]["calendar"]["frostBlur"]==37,"latest live preview reaches native component settings");
            {std::ifstream file(std::filesystem::u8path(themePath),std::ios::binary);Expect(Json::parse(file)["theme"]==savedTheme,"preview does not persist before settlement");}
            Expect(glass.Handle(final2).has_value()&&modeCalls==1,"final value settles without repeating native material callback");
            {std::ifstream file(std::filesystem::u8path(themePath),std::ios::binary);Expect(Json::parse(file)["theme"]["parameters"]["frostBlur"]==37,"latest settled theme is durable");}
            Expect(glass.Handle(selectTheme).has_value()&&modeCalls==1,"explicit preset selection restores preset values after live editing");
            const auto state=read(glass.State());theme=state["theme"];components=state["components"];
            Expect(state["saved"]==true&&state["themeApplied"]==true&&state["outline"]==originalOutline&&theme["preset"]==4,
                "theme updates preserve outline preferences");
            for(const auto& name:scope::Names){
                const auto values=components.at(std::string(name.key));
                Expect(values["acrylicColor"]==3368601&&values["acrylicOpacity"]==60&&values["tintRed"]==51.0&&
                    lume::platform::windows::AcrylicSettingsFor(name.scope).color==3368601,"every native glass scope adopts the explicit theme palette");
            }
            const auto added=scope::ForInstance(scope::Almanac,1);
            Expect(lume::platform::windows::AcrylicSettingsFor(added).color==3368601,"additional widget instance receives theme");
            Expect(glass.Handle(solid).has_value()&&outlineCalls==2&&modeCalls==1&&outline::Get().colorA==11259375,
                "single-colour selection outline does not invoke material selection");
            const auto after=read(glass.State());
            Expect(after["theme"]==theme&&after["components"]==components,"outline edits preserve theme and every material value");
        }
        {
            lume::shell::GlassSettingsSession restored(themePath);
            const auto state=read(restored.State());
            Expect(state["theme"]==theme&&state["components"]==components&&outline::Get().mode==outline::Mode::Solid&&
                outline::Get().colorA==11259375,"theme palettes and independent outline survive restart");
            Expect(modeCalls==1&&outlineCalls==2,"restore does not reapply component modes");
            restored.Handle(LR"({"version":1,"scope":"glass-settings","action":"outline","mode":3,"colorA":0,"colorB":0})");
            Expect(outline::Get().mode==outline::Mode::Solid&&read(restored.State())["theme"]==theme,"invalid outline rejected");
        }
    }
    {
        namespace scope=lume::platform::windows::glass_scope;
        using lume::shell::ThemeMaterial;
        using Json=nlohmann::json;
        const auto variantPath=(root/"independent-material-variant.json").u8string();
        const auto read=[](const std::wstring& state){return Json::parse(state);};
        const auto themeCommand=LR"({"version":1,"scope":"glass-settings","action":"theme","preset":2,"material":"blur-glass","color":3368601,"saturation":100,"brightness":100,"transparency":44,"detail":88})";
        int callbacks=0;
        {
            lume::shell::GlassSettingsSession glass(variantPath);
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"set","component":"clock","key":"acrylicColor","value":1056816,"final":true})");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"set","component":"clock","key":"refThickness","value":32,"final":true})");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"set","component":"clock","key":"frostBlur","value":42,"final":true})");
            glass.SetThemeMaterialHandler([&](ThemeMaterial mode){return mode==ThemeMaterial::Blur;});
            glass.SetVariantHandler([&](std::string_view kind,bool on){++callbacks;return kind=="clock"&&on;});
            const auto applied=read(*glass.Handle(themeCommand));
            Expect(applied["themeApplied"]==true&&applied["variants"]["clock"]==true&&applied["components"]["clock"]["blurGlassSoftness"]==88,
                "global blur theme uses distinct optical variant");
            Expect(glass.SetBlurGlass("clock",false),"ordinary mode exits global theme for clock only");
            const auto clock=read(glass.State());
            Expect(clock["variants"]["clock"]==false&&clock["variants"]["calendar"]==true&&clock["components"]["clock"]["acrylicColor"]==1056816&&
                clock["components"]["clock"]["refThickness"]==32&&clock["components"]["clock"]["frostBlur"]==42,
                "switching away restores all prior independent clock material preferences");
            Expect(glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"variant","component":"clock","blurGlass":true})").has_value()&&callbacks==1&&glass.BlurGlass("clock"),
                "distinct blur selection invokes native frosted transport exactly once");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"set","component":"clock","key":"blurGlassSoftness","value":91,"final":true})");
            const auto updated=read(glass.State());
            Expect(updated["components"]["clock"]["blurGlassSoftness"]==91&&updated["components"]["clock"]["frostBlur"]==42&&updated["components"]["calendar"]["blurGlassSoftness"]==88,
                "new variant controls are real, independent and leave old frost unchanged");
        }
        {
            lume::shell::GlassSettingsSession restored(variantPath);
            const auto state=read(restored.State());
            Expect(restored.BlurGlass("clock")&&restored.BlurGlass("calendar")&&state["components"]["clock"]["blurGlassSoftness"]==91&&
                state["components"]["clock"]["frostBlur"]==42&&state["components"]["clock"]["acrylicColor"]==1056816,
                "local variant and untouched pretheme controls survive restart");
            for(const auto& name:scope::Names){
                Expect(restored.SetBlurGlass(name.key,false)&&!restored.BlurGlass(name.key),"every component can independently leave global blur theme");
                Expect(restored.SetBlurGlass(name.key,true)&&restored.BlurGlass(name.key),"every component has independent diffuse variant");
            }
        }
    }
    {
        // Motion uses the actual component/instance resolver, independently
        // of material and radius, and mirrors every canvas card to its renderer.
        namespace scope=lume::platform::windows::glass_scope;
        namespace motion=lume::platform::windows::widget_hover;
        const auto motionPath=(root/"motion-settings.json").u8string();
        const auto card2=scope::ForInstance(scope::CanvasGameCover,1);
        uint32_t shown=card2;
        {
            lume::shell::GlassSettingsSession glass(motionPath);
            int refreshes=0;glass.SetOutlineHandler([&]{++refreshes;});
            glass.SetResolver([&](uint32_t kind){return kind==scope::CanvasGameCover?shown:kind;});
            const auto preview=LR"({"version":1,"scope":"glass-settings","action":"hoverEffects","component":"canvasGameCover","key":"whole","value":0,"final":false})";
            const auto commit=LR"({"version":1,"scope":"glass-settings","action":"hoverEffects","component":"canvasGameCover","key":"whole","value":0,"final":true})";
            Expect(!glass.Handle(preview)&&refreshes==1&&motion::Get(card2).whole==0,"motion drag immediately updates the exact card and renderer refresh callback");
            Expect(motion::Get(scope::CanvasGameCover).whole==100&&!std::filesystem::exists(std::filesystem::u8path(motionPath)),"motion preview keeps the first card and file unchanged");
            Expect(glass.Handle(commit).has_value()&&std::filesystem::exists(std::filesystem::u8path(motionPath)),"motion commit persists even when identical to preview");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"hoverEffects","component":"canvasGameCover","key":"item","value":35,"final":true})");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"hoverEffects","component":"canvasGameCover","key":"duration","value":212,"final":true})");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"hoverEffects","component":"canvasGameCover","key":"duration","value":78,"final":true})");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"hoverEffects","component":"dock","key":"whole","value":20,"final":true})");
            Expect(motion::Get(card2)==motion::Settings{0,35,212}&&motion::Get(scope::Dock)==motion::Default(scope::Dock),"invalid duration and unsupported controls are rejected");
            glass.Handle(LR"({"version":1,"scope":"glass-settings","action":"reset","component":"canvasGameCover","target":"glass"})");
            Expect(motion::Get(card2)==motion::Settings{0,35,212},"material reset leaves motion unchanged");
            const auto snapshot=glass.CanvasRendererSnapshot();motion::Clear();
            Expect(lume::shell::GlassSettingsSession::ApplyCanvasRendererSnapshot(snapshot)&&motion::Get(card2)==motion::Settings{0,35,212},"canvas appearance snapshot mirrors precise motion settings");
            const auto copy=scope::ForInstance(scope::CanvasGameCover,2);
            glass.CopyIndependentScope(card2,copy);
            Expect(motion::Get(copy)==motion::Get(card2),"independent duplicate inherits initial motion");
            glass.ResetScope(copy);
            Expect(motion::Get(copy)==motion::Default(copy),"reused slot resets its motion");
            glass.Flush();
        }
        {
            lume::shell::GlassSettingsSession restored(motionPath);
            restored.SetResolver([&](uint32_t kind){return kind==scope::CanvasGameCover?shown:kind;});
            const auto reply=nlohmann::json::parse(restored.State())["hoverEffects"]["canvasGameCover"];
            Expect(reply["whole"]==0&&reply["item"]==35&&reply["duration"]==212&&motion::Get(card2)==motion::Settings{0,35,212},"restored session reports and applies exact card motion");
            restored.Handle(LR"({"version":1,"scope":"glass-settings","action":"resetHoverEffects","component":"canvasGameCover"})");
            Expect(motion::Get(card2)==motion::Default(card2)&&motion::Get(scope::CanvasGameCover)==motion::Default(scope::CanvasGameCover),"motion reset restores selected instance defaults");
        }
    }
    {
        // Route real live liquid controls through the same host session used
        // by both the manager's single-component and global-theme panels.
        namespace scope=lume::platform::windows::glass_scope;
        using lume::platform::windows::RenderTransparentLiquidPreview;
        using lume::shell::ThemeMaterial;
        const auto liquidPath=(root/"liquid-live-optics.json").u8string();
        const auto draw=[](uint32_t which){return RenderTransparentLiquidPreview(which,140,92,18).pixels;};
        lume::shell::GlassSettingsSession glass(liquidPath);
        glass.SetThemeMaterialHandler([](ThemeMaterial mode){return mode==ThemeMaterial::Liquid;});
        const auto first=LR"({"version":1,"scope":"glass-settings","action":"theme","preset":0,"material":"liquid-glass","color":6605100,"saturation":100,"brightness":100,"transparency":52,"parameters":{"glareFactor":10,"glareRange":40,"darkEdgeWidth":4,"shadowFactor":45},"final":false})";
        const auto liquidFinal=LR"({"version":1,"scope":"glass-settings","action":"theme","preset":0,"material":"liquid-glass","color":6605100,"saturation":100,"brightness":100,"transparency":52,"parameters":{"glareFactor":110,"glareRange":40,"darkEdgeWidth":4,"shadowFactor":45},"final":true})";
        Expect(!glass.Handle(first).has_value(),"global liquid drag sends a live preview without reply");
        const auto clockFirst=draw(scope::Clock),calendarFirst=draw(scope::Calendar);
        Expect(!clockFirst.empty()&&!calendarFirst.empty()&&glass.Handle(liquidFinal).has_value(),"global liquid final writes real optics");
        const auto clockSecond=draw(scope::Clock),calendarSecond=draw(scope::Calendar);
        Expect(clockSecond!=clockFirst&&calendarSecond!=calendarFirst,"global glare change visibly repaints both actual native scope rasters");
        const auto individual=LR"({"version":1,"scope":"glass-settings","action":"set","component":"clock","key":"glareRange","value":90,"final":false})";
        const auto settled=LR"({"version":1,"scope":"glass-settings","action":"set","component":"clock","key":"glareRange","value":90,"final":true})";
        Expect(!glass.Handle(individual).has_value(),"individual control uses native live preview route");
        const auto clockThird=draw(scope::Clock);
        Expect(clockThird!=clockSecond&&draw(scope::Calendar)==calendarSecond,"individual liquid range immediately modifies only its own native raster");
        Expect(glass.Handle(settled).has_value(),"individual final persists");
        lume::shell::GlassSettingsSession restored(liquidPath);
        Expect(draw(scope::Clock)==clockThird&&draw(scope::Calendar)==calendarSecond,"native liquid optics restore the same persisted per-scope pixels");
    }
    {
        // The calendar: its page handler takes the pickers' owner, and 新建日历
        // arrives as a native action of the calendar's own window.
        using lume::shell::CalendarSession;
        const auto calendarPath = (root / "calendar.json").u8string();
        std::vector<std::wstring> notified;
        lume::shell::WidgetInstances<CalendarSession> calendars(calendarPath, PageCommand::CalendarInstanceFirst, PageCommand::CalendarEnable,
            [&](const std::wstring& state, bool) { notified.push_back(state); },
            [instance](std::string file, CalendarSession::Notify notify) {
                return std::make_unique<CalendarSession>(instance, std::move(file), std::move(notify), [] {});
            },
            [](const CalendarSession& session) { return session.Snapshot().enabled; });
        Expect(calendars.Restore(), "the first calendar restores");
        auto reply = calendars.HandlePage(PageCommand::CalendarEnable);
        Pump();
        Expect(reply && Has(*reply, L"\"instance\":1,\"instances\":1}") && calendars->Running(), "the first calendar is enabled");
        calendars->HandleNative({lume::calendar::ActionType::Create});
        Pump();
        Expect(Has(calendars.State(), L"\"instances\":2}"), "新建日历 from the calendar's own menu adds a second calendar");
        // 打开设置 on the second calendar: the page turns to it and is told.
        notified.clear();
        calendars.Show(calendarPath + ".instance-1.json");
        Expect(Has(calendars.State(), L"\"instance\":2,\"instances\":2}") && !notified.empty() &&
               Has(notified.back(), L"\"instance\":2,"), "opening settings from the second calendar shows the second calendar");
        calendars.Show(calendarPath + ".instance-9.json");
        Expect(Has(calendars.State(), L"\"instance\":2,"), "a widget that is not on the desktop changes nothing");
        calendars.Show(calendarPath);
        Expect(Has(calendars.State(), L"\"instance\":1,"), "and from the first, the first");
        const auto calendarCommand = [](int number) {
            return static_cast<PageCommand>(static_cast<int>(PageCommand::CalendarInstanceFirst) + number - 1);
        };
        reply = calendars.HandlePage(calendarCommand(2));
        Expect(reply && Has(*reply, L"\"instance\":2,\"instances\":2}") && calendars.Selected().Handle() != calendars.Handle(),
               "the page switches to the second calendar, a window of its own");
        reply = calendars.HandlePage(PageCommand::CalendarIsland);
        Expect(reply && calendars.Selected().Snapshot().theme == lume::calendar::Theme::Island &&
               calendars->Snapshot().theme != lume::calendar::Theme::Island, "a style chosen for the second calendar leaves the first alone");
        reply = calendars.HandlePage(PageCommand::CalendarDisable, calendars.Selected().Handle());
        Expect(reply && Has(*reply, L"\"instance\":1,\"instances\":1}") && Has(*reply, L"\"result\":\"applied\"") && calendars->Running(),
               "closing the second calendar leaves the first running");
        calendars.Shutdown();
    }
    {
        // The time widget: each one saves through its own Save; here into
        // memory, as the application saves the first into its settings file
        // and an added one into a file of its own.
        using lume::shell::ClockSession;
        const auto clockPath = (root / "clock.json").u8string();
        std::map<std::string, lume::settings::ClockSettings> saved;
        lume::shell::WidgetInstances<ClockSession> clocks(clockPath, PageCommand::ClockInstanceFirst, PageCommand::ClockEnable,
            [](const std::wstring&, bool) {},
            [&, instance](std::string file, ClockSession::Notify notify) {
                return std::make_unique<ClockSession>(instance, saved[file],
                    [&saved, file](const lume::settings::ClockSettings& value) { saved[file] = value; return true; }, std::move(notify), [] {});
            },
            [](const ClockSession& session) { return session.Snapshot().enabled; });
        Expect(clocks.Restore(), "the first time widget restores");
        auto reply = clocks.HandlePage(PageCommand::ClockEnable);
        Pump();
        Expect(reply && Has(*reply, L"\"instance\":1,\"instances\":1}") && clocks->Running() && saved[clockPath].enabled, "the first time widget is enabled and saved");
        clocks.Create();
        Pump();
        const auto clockCommand = [](int number) {
            return static_cast<PageCommand>(static_cast<int>(PageCommand::ClockInstanceFirst) + number - 1);
        };
        reply = clocks.HandlePage(clockCommand(2));
        Expect(reply && Has(*reply, L"\"instance\":2,\"instances\":2}") && clocks.Selected().Handle() && clocks.Selected().Handle() != clocks.Handle(),
               "a second time widget is on the desktop, a window of its own");
        reply = clocks.HandlePage(PageCommand::ClockSimple);
        Expect(reply && clocks.Selected().Snapshot().style == "simple" && clocks->Snapshot().style == "welfare", "a style chosen for the second leaves the first alone");
        // The page's size slider moves in single percents; sizes are kept in tens.
        reply = clocks.HandlePage(static_cast<PageCommand>(static_cast<int>(PageCommand::ClockScaleFirst) + 137 - lume::clock::kMinScalePercent));
        Expect(reply && clocks.Selected().Snapshot().Active().scale == 140 && clocks->Snapshot().Active().scale == 100, "and so does its size");
        Expect(saved.size() == 2 && saved[clockPath].style == "welfare", "each time widget saved its own settings");
        reply = clocks.HandlePage(PageCommand::ClockDisable, clocks.Handle());
        Expect(reply && Has(*reply, L"\"instance\":1,\"instances\":1}") && !clocks->Running() && clocks.Selected().Running(),
               "closing the first time widget leaves only the enabled second in the settings count");
        reply = clocks.HandlePage(PageCommand::ClockEnable, clocks.Handle());
        Expect(reply && Has(*reply, L"\"instance\":2,\"instances\":2}") && clocks->Running(),
               "the first time widget can be enabled again while the second remains selected");
        reply = clocks.HandlePage(PageCommand::ClockDisable, clocks.Selected().Handle());
        Expect(reply && Has(*reply, L"\"instance\":1,\"instances\":1}") && clocks->Running(), "closing the second time widget leaves the first running");
        clocks.Shutdown();
    }
    std::filesystem::remove_all(root, error);
    CoUninitialize();
    std::cout << "widget instances passed\n";
    return 0;
}
