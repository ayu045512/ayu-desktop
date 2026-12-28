#include "core/taskbar/taskbar_controller.h"
#include <cstdlib>
#include <iostream>
#include <map>

using namespace lume::taskbar;
namespace {
void Check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; std::exit(1); }
}
class Files final : public lume::settings::IFileStore {
public:
    std::map<std::string, std::string> data;
    bool failWrite = false, failRename = false;
    bool Read(const std::string& path, std::string& out) const override {
        const auto it = data.find(path); if (it == data.end()) return false; out = it->second; return true;
    }
    bool Exists(const std::string& p) const override { return data.count(p) != 0; }
    bool Write(const std::string& p, const std::string& out) override {
        if (failWrite) return false;
        data[p] = out; return true;
    }
    bool Rename(const std::string& from, const std::string& to) override {
        if (failRename || !data.count(from)) return false;
        data[to] = data.at(from); data.erase(from); return true;
    }
    bool Remove(const std::string& p) override { data.erase(p); return true; }
};
class Port final : public ITaskbarPort {
public:
    Files* files = nullptr;
    int touches = 0, starts = 0, stops = 0, writes = 0, releases = 0, resetFailures = 0;
    bool autoHide = false, core = false, failRestore = false, failStart = false;
    bool fullyHidden = false, failHide = false;
    bool lastRestoredVisible = true;
    bool simulateWin11Visibility=false;
    unsigned nativeRestores=0;
    unsigned inPlaceHides=0, styledRestores=0;
    std::vector<Visibility> visibility;
    Mode mode = Mode::Classic;
    Error acquireError = Error::None, transparencyAcquireError = Error::None, readClassicError=Error::None;
    std::vector<Appearance> windows{{10, 20, 30, 3, 4, 5, 6}, {11, 20, 30, 1, 8, 9, 10}};
    Error Acquire(bool transparency, Mode& out) override {
        ++touches; out = mode;
        return transparency && transparencyAcquireError != Error::None ? transparencyAcquireError : acquireError;
    }
    void Release() override { ++releases; }
    Error ReadAutoHide(bool& v) override { ++touches; v = autoHide; return Error::None; }
    Error SetAutoHide(bool v) override {
        Record before; Check(files && Decode(files->data.at("taskbar.json"), before) && before.ownsAutoHide,
                             "durable auto-hide recovery precedes system mutation");
        ++touches; ++writes; autoHide = v;
        if (simulateWin11Visibility) for(auto& bar:visibility)bar.visible=false;
        return Error::None;
    }
    Error ReadVisibility(std::vector<Visibility>& out) override {
        out = visibility; return out.empty() ? Error::Discover : Error::None;
    }
    Error Hide(const Visibility& value) override {
        Record before;
        Check(files && Decode(files->data.at("taskbar.json"), before), "visibility journal readable before hide");
        bool found = false;
        for (const auto& item : before.hiddenTaskbars) if (SameTarget(item, value)) found = true;
        Check(found, "visibility is durable before hiding any taskbar");
        if (failHide) return Error::ApplyVisibility;
        fullyHidden = true;
        if (simulateWin11Visibility) for(auto& bar:visibility)bar.visible=false;
        return Error::None;
    }
    Error HideInPlace(const Visibility& target) override { ++inPlaceHides; return Hide(target); }
    unsigned nativeOrderChecks=0;
    void ConfirmNativeRevealOrder(const Visibility&) override { ++nativeOrderChecks; }
    RestoreResult RestoreVisibilityStyled(const Visibility& target,const Appearance& appearance) override {
        ++styledRestores; Check(MakeTransparent(appearance)==Error::None,"style primed before native reveal");
        return RestoreVisibility(target);
    }
    RestoreResult RestoreVisibility(const Visibility& original) override {
        if (failRestore) return RestoreResult::Failed;
        lastRestoredVisible = original.visible;
        if(simulateWin11Visibility){
            ++nativeRestores;
            for(auto& bar:visibility)if(SameTarget(bar,original))bar.visible=original.visible;
        }
        fullyHidden = false; return RestoreResult::Restored;
    }
    Error ReadClassic(std::vector<Appearance>& out) override { ++touches; out = windows; return readClassicError; }
    Error MakeTransparent(const Appearance& a) override {
        Record before; Check(files && Decode(files->data.at("taskbar.json"), before),
                             "read journal before transparency");
        bool found = false;
        for (const auto& original : before.appearances) if (SameTarget(original, a)) found = true;
        Check(found, "all original taskbar properties are durable before transparency");
        ++touches;
        for (auto& w : windows) if (SameTarget(w, a)) { w.accent = 2; w.color = 0; }
        return Error::None;
    }
    RestoreResult RestoreAppearance(const Appearance& a) override {
        ++touches; if (failRestore) return RestoreResult::Failed;
        for (auto& w : windows) if (SameTarget(w, a)) { w = a; return RestoreResult::Restored; }
        return RestoreResult::Gone;
    }
    Error StartCore() override {
        Record before; Check(files && Decode(files->data.at("taskbar.json"), before) && before.ownsCore,
                             "durable core recovery precedes launch");
        ++starts; ++touches; if (failStart) return Error::CoreStart; core = true; return Error::None;
    }
    void ResetCoreFailure() override { ++resetFailures; }
    bool CoreAlive() const override { return core; }
    Error StopCore(bool previous) override {
        ++stops; ++touches;
        if (previous && transparencyAcquireError != Error::None) return transparencyAcquireError;
        if (failRestore) return Error::CoreStop;
        core = false; return Error::None;
    }
};
}
#include "core/taskbar/edition_lock.h"
int main() {
    for (auto mode:{Mode::Windows11X64,Mode::Windows11Arm64}) {
        for (bool originalAutoHide:{false,true}) {
            Files files; RecordStore store(files); Port port; port.files=&files;
            port.mode=mode; port.autoHide=originalAutoHide; port.simulateWin11Visibility=true;
            Visibility bar; bar.window=12; bar.process=34; bar.processCreated=56;
            bar.visible=!originalAutoHide; port.visibility={bar};
            maximizedTaskbarMode=MaximizedTaskbarMode::Native; editionUnlocked=false;
            dockOwner=DockOwner::Dock;
            Controller c(store,"taskbar.json",port);
            c.SetAutoHideDemand(true);
            Check(c.Tick()&&port.fullyHidden,"Win11 Dock hides native taskbar");
            dockOwner=DockOwner::Windows; c.SetAutoHideDemand(false);
            Check(c.Tick()&&port.autoHide==originalAutoHide&&!port.fullyHidden,
                  "Win11 handoff restores original auto-hide");
            Check(port.visibility.front().visible==!originalAutoHide,
                  "Win11 restores visibility after asynchronous ABM changes, not before");
            port.visibility.front().visible=false; // Explorer's delayed hide after restore
            const auto prior=port.nativeRestores;
            c.ConfirmNativeReveal();
            Check(port.visibility.front().visible==!originalAutoHide,
                  "Win11 bounded compensation works with beauty preference off");
            Check(port.nativeRestores==prior+(originalAutoHide?0u:1u),
                  "Win11 never forces show with original auto-hide on");
            dockOwner=DockOwner::Fullscreen; c.SetAutoHideDemand(true);
            Check(c.Tick()&&port.fullyHidden,"Win11 fullscreen still hides");
            const auto game=port.nativeRestores; c.ConfirmNativeReveal();
            Check(port.nativeRestores==game&&!port.visibility.front().visible,
                  "Win11 compensation cannot reveal over fullscreen");
            editionUnlocked=true; maximizedTaskbarMode=MaximizedTaskbarMode::Hidden;
            dockOwner=DockOwner::Windows; c.SetAutoHideDemand(false);
            Check(c.Tick(),"Win11 manual unlock in Hidden maximized mode");
            port.visibility.front().visible=false; c.ConfirmNativeReveal();
            Check(port.visibility.front().visible==!originalAutoHide,
                  "Win11 explicit manual unlock restores native reveal independently of maximized preference");
            editionUnlocked=false; maximizedTaskbarMode=MaximizedTaskbarMode::NativeOnly;
            for(bool maximized:{false,true,false}){
                dockOwner=ApplyTaskbarMode(WindowOwner(true,maximized,false),maximizedTaskbarMode.load(),false);
                c.SetAutoHideDemand(RequiresNativeTaskbarHide(dockOwner.load()));
                Check(dockOwner==DockOwner::Windows&&c.Tick()&&port.autoHide==originalAutoHide&&!port.fullyHidden,
                      "Win11 permanent native mode preserves original auto-hide while desktop/app changes");
            }
            dockOwner=ApplyTaskbarMode(DockOwner::Fullscreen,MaximizedTaskbarMode::NativeOnly,false);
            c.SetAutoHideDemand(true);
            Check(c.Tick()&&port.fullyHidden,"Win11 permanent native mode still respects full-screen protection");
            dockOwner=ApplyTaskbarMode(DockOwner::Dock,MaximizedTaskbarMode::NativeOnly,false);
            c.SetAutoHideDemand(false);
            Check(c.Tick()&&!port.fullyHidden&&port.autoHide==originalAutoHide,
                  "Win11 native-only fullscreen exit restores original taskbar behavior");
            dockOwner=DockOwner::Inactive; editionUnlocked=false;
            maximizedTaskbarMode=MaximizedTaskbarMode::Native;
            Check(c.Shutdown()&&port.autoHide==originalAutoHide,"Win11 exit preserves original auto-hide");
        }
    }

    {
        Files files; RecordStore store(files); Port port; port.files=&files;
        Preferences prefs; prefs.enabled=true; prefs.transparentTaskbar=true;
        maximizedTaskbarMode=MaximizedTaskbarMode::Native; dockOwner=DockOwner::Windows;
        editionUnlocked=true;
        Controller c(store,"taskbar.json",port);
        Check(c.Apply(prefs),"Start accent fixture captures original");
        port.windows.front().accent=0;
        port.readClassicError=Error::Discover;
        Check(!c.Tick()&&c.Snapshot().error==Error::Discover,"Start redraw transient discovery failure");
        const auto original=files.data.at("taskbar.json");
        const auto writes=port.writes; const auto hides=port.inPlaceHides, reveals=port.styledRestores;
        c.RefreshUnlockedStartAccent();
        Check(port.windows.front().accent==2&&files.data.at("taskbar.json")==original&&
              c.Snapshot().error==Error::Discover&&port.writes==writes&&
              port.inPlaceHides==hides&&port.styledRestores==reveals,
              "Start refresh applies only known appearance and preserves recovery");
        port.windows.front().accent=0; editionUnlocked=false;
        c.RefreshUnlockedStartAccent();
        Check(port.windows.front().accent==0,"locked mode never uses Start recovery");
        editionUnlocked=true; dockOwner=DockOwner::Fullscreen;
        c.RefreshUnlockedStartAccent();
        Check(port.windows.front().accent==0,"game itself never uses Start recovery");
        dockOwner=DockOwner::Windows; maximizedTaskbarMode=MaximizedTaskbarMode::Hidden;
        c.RefreshUnlockedStartAccent();
        Check(port.windows.front().accent==0,"hidden mode unchanged");
        maximizedTaskbarMode=MaximizedTaskbarMode::Native; editionUnlocked=false;
        dockOwner=DockOwner::Inactive; port.readClassicError=Error::None;
        Check(c.Shutdown()&&port.windows.front().accent==3,"Start refresh preserves original on exit");
    }
    {
        Files files;RecordStore store(files);Port port;port.files=&files;
        port.mode=Mode::Classic; Visibility v; v.window=12; v.process=33; v.processCreated=45; port.visibility={v};
        Controller controller(store,"taskbar.json",port);
        for(bool native:{false,true}){
            Check(WindowOwner(native,false,false)==DockOwner::Dock,"ordinary foreground window uses large Dock");
            Check(WindowOwner(native,true,false)==(native?DockOwner::Windows:DockOwner::Dock),"maximized mode selection");
            Check(WindowOwner(native,false,true)==DockOwner::Fullscreen&&WindowOwner(native,true,true)==DockOwner::Fullscreen,"fullscreen is independent of maximized mode");
        }
        Check(WithManualUnlock(DockOwner::Fullscreen,true)==DockOwner::Fullscreen&&
            WithManualUnlock(DockOwner::Dock,true)==DockOwner::Windows,"manual Windows reveal resumes only after fullscreen ends");
        editionLocked=true;
        for(unsigned cycle=0;cycle<4;++cycle){
            dockOwner=DockOwner::Dock;controller.SetAutoHideDemand(true);
            Check(controller.Tick() && port.fullyHidden,"desktop and ordinary windows leave only the large Dock");
            dockOwner=DockOwner::Fullscreen;controller.SetAutoHideDemand(RequiresNativeTaskbarHide(dockOwner.load()));
            Check(controller.Tick()&&port.fullyHidden,"fullscreen retains native full-hide while Dock is also suppressed");
            dockOwner=DockOwner::Windows;controller.SetAutoHideDemand(false);
            Check(controller.Tick()&&!port.fullyHidden&&!port.autoHide,"maximized native mode restores Windows visibility");
        }
        dockOwner=DockOwner::Inactive;editionLocked=false;
        Check(controller.Shutdown(),"native taskbar recovered after handoff");
    }
    {
        Files files;RecordStore store(files);Port port;port.files=&files;
        Visibility v;static_cast<Appearance&>(v)=port.windows.front();port.visibility={v};
        Preferences prefs;prefs.enabled=true;prefs.transparentTaskbar=true;
        Controller c(store,"taskbar.json",port);
        maximizedTaskbarMode=MaximizedTaskbarMode::Native;dockOwner=DockOwner::Windows;
        Check(c.Apply(prefs)&&port.windows[0].accent==2,"native style initial");
        for(int i=0;i<4;++i){
            dockOwner=DockOwner::PreparingDock;c.SetAutoHideDemand(true);
            Check(c.Tick()&&port.fullyHidden&&port.inPlaceHides>0&&!port.autoHide&&!c.Journal().ownsAutoHide,
                  "hide in place without system auto-hide change");
            dockOwner=DockOwner::Dock;Check(c.Tick()&&port.windows[0].accent==2,"hidden classic style stays applied");
            dockOwner=DockOwner::Fullscreen;Check(c.Tick()&&port.fullyHidden,"fullscreen stays hidden with stable work area");
            dockOwner=DockOwner::Windows;c.SetAutoHideDemand(false);
            Check(c.Tick()&&!port.fullyHidden&&port.styledRestores==static_cast<unsigned>(i+1)&&port.writes==0,
                  "native reveal keeps style and does not change system work area");
        }
        // Locked fullscreen Start reveal retains transparent material without
        // repeating a visibility restore or changing Windows auto-hide.
        dockOwner=DockOwner::Fullscreen;c.SetAutoHideDemand(true);
        Check(c.Tick()&&port.fullyHidden&&port.windows[0].accent==2,"full-screen protection retains native accent");
        fullscreenStartReveal=true;dockOwner=DockOwner::Windows;c.SetAutoHideDemand(false);
        const auto beforeStart=port.styledRestores;
        Check(c.Tick()&&!port.fullyHidden&&port.windows[0].accent==2&&port.styledRestores==beforeStart+1&&port.writes==0,
              "fullscreen Start styles native taskbar before reveal");
        Check(c.Tick()&&c.Tick()&&port.styledRestores==beforeStart+1&&port.writes==0,
              "repeated Start maintenance does not re-show or toggle auto-hide");
        fullscreenStartReveal=false;dockOwner=DockOwner::Fullscreen;c.SetAutoHideDemand(true);
        Check(c.Tick()&&port.fullyHidden&&port.windows[0].accent==2&&port.writes==0,
              "dismiss Start returns to hidden without changing material");
        maximizedTaskbarMode=MaximizedTaskbarMode::Hidden;dockOwner=DockOwner::Dock;c.SetAutoHideDemand(true);
        Check(c.Tick()&&port.fullyHidden&&port.autoHide&&c.Journal().ownsAutoHide,
              "no-taskbar mode owns auto-hide once to release the Windows work area");
        const auto writes=port.writes;
        for(bool maximized:{true,false,true,false}){
            dockOwner=WindowOwner(SelectsNativeTaskbar(maximizedTaskbarMode.load()),maximized,false);
            c.SetAutoHideDemand(RequiresNativeTaskbarHide(dockOwner.load()));
            Check(dockOwner.load()==DockOwner::Dock&&c.Tick()&&port.fullyHidden&&port.writes==writes,
                  "maximize and restore leave the native bar hidden without toggling its auto-hide");
        }
        maximizedTaskbarMode=MaximizedTaskbarMode::Native;dockOwner=DockOwner::Windows;c.SetAutoHideDemand(false);
        Check(c.Tick()&&!port.fullyHidden&&!port.autoHide&&!c.Journal().ownsAutoHide,
              "returning to native maximized mode restores the user's former auto-hide state");
        maximizedTaskbarMode=MaximizedTaskbarMode::NativeOnly;
        for(bool maximized:{false,true,false}){
            dockOwner=ApplyTaskbarMode(WindowOwner(true,maximized,false),maximizedTaskbarMode.load(),false);
            c.SetAutoHideDemand(RequiresNativeTaskbarHide(dockOwner.load()));
            Check(dockOwner==DockOwner::Windows&&c.Tick()&&!port.autoHide&&!port.fullyHidden,
                  "native-only mode never takes Explorer away on desktop or ordinary/maximized windows");
        }
        Check(ApplyTaskbarMode(DockOwner::Fullscreen,MaximizedTaskbarMode::NativeOnly,false)==DockOwner::Fullscreen,
              "native-only mode respects true fullscreen");
        maximizedTaskbarMode=MaximizedTaskbarMode::Native;dockOwner=DockOwner::Inactive;c.SetAutoHideDemand(false);
        Check(c.Shutdown()&&!port.fullyHidden&&!port.autoHide&&port.windows[0].accent==3,"restores native original state");
    }
    {
        // Explorer can temporarily hide its actual HWND while a fullscreen
        // game is in front even though the user's system auto-hide is off.
        // A native handoff must not remember that transient as permanent.
        Files data; RecordStore store(data); Port port; port.files=&data;
        Visibility v; static_cast<Appearance&>(v)=port.windows.front();
        v.visible=false; port.visibility={v};
        Preferences prefs; prefs.enabled=true; prefs.transparentTaskbar=true;
        maximizedTaskbarMode=MaximizedTaskbarMode::Native;
        dockOwner=DockOwner::Fullscreen;
        Controller c(store,"taskbar.json",port);
        Check(c.Apply(prefs)&&port.fullyHidden&&port.inPlaceHides>0&&port.writes==0,
              "fullscreen keeps native taskbar hidden without changing auto-hide");
        Check(c.Journal().hiddenTaskbars.size()==1&&c.Journal().hiddenTaskbars[0].visible,
              "classic native handoff remembers intended visible state, not transient fullscreen hide");
        dockOwner=DockOwner::Windows;
        Check(c.Tick()&&port.lastRestoredVisible&&!port.fullyHidden&&port.writes==0&&port.styledRestores==1,
              "native maximize or manual unlock restores visibility and keeps transparent style");
        port.lastRestoredVisible=false;
        c.ConfirmNativeReveal();
        Check(port.lastRestoredVisible&&port.styledRestores==2,
              "bounded settle repairs Explorer hiding again after journal cleared");
        Check(port.nativeOrderChecks==0,"invisible tasks use visibility recovery rather than order recovery");
        port.visibility.front().visible=true;
        c.ConfirmNativeReveal();
        Check(port.nativeOrderChecks==1&&port.styledRestores==2,
              "already visible native bar checks its order without applying visibility");
        dockOwner=DockOwner::Fullscreen;
        port.lastRestoredVisible=false;
        c.ConfirmNativeReveal();
        Check(!port.lastRestoredVisible&&port.styledRestores==2&&port.nativeOrderChecks==1,
              "confirmation cannot reveal or reorder over fullscreen");
        dockOwner=DockOwner::Windows; port.autoHide=true;
        c.ConfirmNativeReveal();
        Check(!port.lastRestoredVisible&&port.styledRestores==2&&port.nativeOrderChecks==1,
              "visibility and order confirmation respect system auto-hide");
        port.autoHide=false;
        dockOwner=DockOwner::Inactive;
        Check(c.Shutdown(),"native handoff shuts down safely");
        // A previous release may have persisted precisely the false-visible
        // recovery entry. Correct it when Windows explicitly owns the bar,
        // but never override user-enabled system auto-hide.
        for(const bool autoHidden : {false,true}){
            Record stale; stale.preferences=prefs; stale.hiddenTaskbars={v};
            Check(store.Save("taskbar.json",stale),"write stale native recovery fixture");
            port.autoHide=autoHidden; port.lastRestoredVisible=autoHidden;
            dockOwner=DockOwner::Windows;
            Controller recovery(store,"taskbar.json",port);
            Check(recovery.Tick()&&port.lastRestoredVisible==!autoHidden,
                  "old bad native journal restores visible only when system auto-hide is off");
            dockOwner=DockOwner::Inactive;
            Check(recovery.Shutdown(),"previous-release recovery completed");
        }
        // Generic fully hidden mode still preserves an originally invisible
        // taskbar, rather than revealing everything on shutdown.
        port.autoHide=false;port.visibility={v};port.lastRestoredVisible=true;
        maximizedTaskbarMode=MaximizedTaskbarMode::Hidden;
        dockOwner=DockOwner::Dock;
        Controller hidden(store,"taskbar.json",port);
        Check(hidden.Apply(prefs)&&!hidden.Journal().hiddenTaskbars[0].visible,
              "other modes preserve genuine originally invisible state");
        dockOwner=DockOwner::Inactive;
        Check(hidden.Shutdown()&&!port.lastRestoredVisible,"other modes restore original invisibility");
        maximizedTaskbarMode=MaximizedTaskbarMode::Native;
    }
    {
        Files data; RecordStore store(data); Port port; port.files=&data;
        port.mode=Mode::Classic;
        Visibility v; v.window=12; v.process=33; v.processCreated=45;
        port.visibility={v};
        Controller c(store,"taskbar.json",port);
        Preferences original;
        editionLocked=true;
        Check(c.Apply(original) && port.fullyHidden && port.autoHide && c.Snapshot().active &&
            c.Snapshot().hideApplied && c.Journal().preferences==original, "temporary lock over defaults");
        c.SetTrayReveal(true);
        port.fullyHidden=false;
        Check(c.Tick() && port.fullyHidden && port.autoHide, "lock blocks edge and explicit tray reveal");
        c.SetTrayReveal(false);
        editionLocked=false;
        Check(c.Apply(original) && !port.fullyHidden && !port.autoHide && !c.Snapshot().active, "unlock restores defaults");
        c.SetAutoHideDemand(true);
        editionLocked=true;
        Check(c.Tick() && port.fullyHidden,"lock takes priority over dock auto-hide");
        editionLocked=false;
        Check(c.Tick() && !port.fullyHidden && port.autoHide, "unlock preserves dock preference");
        editionLocked=true;
        Check(c.Tick() && c.Shutdown() && !port.fullyHidden && !port.autoHide, "restore at exit");
        editionLocked=false;
    }
    {
        Files hiddenFiles; RecordStore hiddenStore(hiddenFiles);
        Port hidden; hidden.files = &hiddenFiles; hidden.mode = Mode::Windows11X64;
        Visibility first; first.window = 101; first.process = 20; first.processCreated = 30;
        Visibility second = first; second.window = 102;
        hidden.visibility = {first, second};
        Controller c(hiddenStore, "taskbar.json", hidden);
        Preferences p; p.enabled = true; p.transparentTaskbar = false; p.autoHideTaskbar = true;
        p.hideBehavior = HideBehavior::FullyHidden;
        Check(c.Apply(p) && hidden.fullyHidden && hidden.autoHide && c.Journal().hiddenTaskbars.size() == 2,
              "full hiding applies to primary and secondary taskbars without transparency");
        c.SetTrayReveal(true);
        Check(c.Tick()&&!hidden.fullyHidden&&!hidden.autoHide&&c.Journal().preferences==p&&
              c.Journal().hiddenTaskbars.empty()&&hidden.starts==0,
              "tray access restores full hiding and auto-hide without changing preferences or starting transparency");
        c.SetTrayReveal(false);
        Check(c.Tick()&&hidden.fullyHidden&&hidden.autoHide&&c.Journal().hiddenTaskbars.size()==2,
              "ending tray access restores hiding with durable original window state");
        hidden.fullyHidden = false;
        Check(c.Tick() && hidden.fullyHidden && c.Journal().hiddenTaskbars[0].visible,
              "Explorer reveal is suppressed without overwriting original visibility");
        hidden.visibility[0].processCreated = 31;
        hidden.visibility.erase(hidden.visibility.begin() + 1);
        Check(c.Tick() && c.Journal().hiddenTaskbars.size() == 1 &&
              c.Journal().hiddenTaskbars[0].processCreated == 31, "Explorer restart and display removal retire obsolete identities");
        p.hideBehavior = HideBehavior::AutoHide;
        Check(c.Apply(p) && !hidden.fullyHidden && hidden.autoHide && c.Journal().hiddenTaskbars.empty(),
              "switching back restores windows but preserves edge auto-hide");
        p.hideBehavior = HideBehavior::FullyHidden;
        hidden.failHide = true;
        Check(!c.Apply(p) && c.Snapshot().pendingRecovery && c.Snapshot().error == Error::ApplyVisibility,
              "partial full-hide failure retains recovery evidence");
        hidden.failHide = false;
        Check(c.Tick() && hidden.fullyHidden, "failed full hide can retry");
        p.autoHideTaskbar = false;
        Check(c.Apply(p) && !hidden.fullyHidden && !hidden.autoHide && p.hideBehavior == HideBehavior::FullyHidden,
              "hiding switch off restores visibility while remembering behavior");
        p.autoHideTaskbar = true;
        Check(c.Apply(p) && hidden.fullyHidden, "switch on reapplies remembered full hiding");
        hidden.failRestore = true; p.enabled = false;
        Check(!c.Apply(p) && c.Snapshot().pendingRecovery && !hidden.autoHide,
              "failed visibility recovery does not block auto-hide restoration");
        hidden.failRestore = false;
        Check(c.Shutdown() && !hidden.fullyHidden && !c.Snapshot().pendingRecovery,
              "shutdown retries and clears full-hide ownership");
        Record abandoned; abandoned.hiddenTaskbars = {first};
        Check(hiddenStore.Save("taskbar.json", abandoned), "write previous-process visibility recovery");
        hidden.fullyHidden = true;
        Controller afterCrash(hiddenStore, "taskbar.json", hidden);
        Check(afterCrash.Tick() && !hidden.fullyHidden && !afterCrash.Snapshot().pendingRecovery,
              "disabled startup recovers full hiding from a previous process");
    }
    for (const auto mode : {Mode::Classic, Mode::Windows11X64}) {
        Files nativeFiles; RecordStore nativeStore(nativeFiles); Port port; port.files=&nativeFiles; port.mode=mode;
        port.autoHide=true;
        Controller c(nativeStore,"taskbar.json",port);
        Preferences p; p.enabled=true;
        Check(c.Apply(p) && port.autoHide && !c.Journal().ownsAutoHide, "transparency leaves native auto-hide alone");
        p.autoHideTaskbar=true;
        Check(c.Apply(p) && !c.Journal().ownsAutoHide, "matching native setting is not owned");
        port.autoHide=false;
        Check(c.Tick() && c.Tick() && !port.autoHide && !c.Snapshot().effectiveAutoHide && !c.Journal().ownsAutoHide,
              "native change supersedes maintenance without repeated writes");
        p.autoHideTaskbar=false; Check(c.Apply(p), "explicit hide request withdrawn");
        p.autoHideTaskbar=true;
        Check(c.Apply(p) && port.autoHide && c.Journal().ownsAutoHide && c.Shutdown() && !port.autoHide,
              "explicit re-enable takes ownership and restores only its own change");
    }
    Files files; Port port; port.files = &files; RecordStore store(files);
    {
        Controller c(store, "taskbar.json", port);
        Check(!c.Snapshot().preferences.enabled && c.Tick() && c.Shutdown() && port.touches == 0,
              "never enabled controller never touches taskbar");
        Preferences p; p.enabled = true;
        files.failWrite = true;
        Check(!c.Apply(p) && port.writes == 0 && !port.autoHide && port.windows[0].accent == 3,
              "save failure prevents all system mutations");
        files.failWrite = false;
        Check(c.Apply(p) && c.Snapshot().running && !port.autoHide, "enable defaults to transparency without auto-hide");
        Check(c.Journal().appearances.size() == 2 && port.windows[0].accent == 2, "both taskbars transparent");
        Check(c.Tick() && c.Journal().appearances[0].accent == 3, "maintenance never replaces original snapshot");
        port.windows = {{10, 20, 31, 4, 1, 2, 3}}; // Explorer restart / HWND reuse.
        Check(c.Tick() && port.windows[0].accent == 2, "new Explorer taskbar adopts enabled preference");
        p.enabled = false;
        port.failRestore = true;
        Check(!c.Apply(p) && c.Snapshot().pendingRecovery, "failed restore is retained durably");
        port.failRestore = false;
        Check(c.Tick() && !c.Snapshot().pendingRecovery && port.windows[0].accent == 4 && !port.autoHide,
              "retry restores new Explorer appearance and original auto-hide");
        const auto touches = port.touches;
        Check(c.Shutdown() && port.touches == touches, "repeat stop has no effects");
    }
    {
        Port win11; win11.files = &files; win11.mode = Mode::Windows11X64;
        Controller c(store, "taskbar.json", win11); Preferences p; p.enabled = true; p.autoHideTaskbar = true;
        Check(c.Apply(p) && win11.starts == 1 && c.Snapshot().running, "Windows 11 starts dedicated native core");
        win11.core = false;
        Check(c.Tick() && win11.starts == 2, "unexpected core exit triggers recovery and restart");
        p.transparentTaskbar = false;
        Check(c.Apply(p) && !win11.core && win11.autoHide, "disable transparency keeps requested auto-hide");
        Check(c.Shutdown() && !win11.autoHide && c.Snapshot().preferences.enabled,
              "shutdown restores system and preserves requested enable preference");
    }
    {
        Record abandoned; abandoned.ownsAutoHide = true; abandoned.originalAutoHide = false;
        Check(store.Save("taskbar.json", abandoned), "write crash recovery");
        Port afterCrash; afterCrash.files = &files; afterCrash.autoHide = true;
        Controller c(store, "taskbar.json", afterCrash);
        Check(c.Tick() && !afterCrash.autoHide && !c.Snapshot().pendingRecovery,
               "disabled startup restores only explicit durable ownership");
    }
    {
        Files recoveryFiles; RecordStore recoveryStore(recoveryFiles);
        Port stalled; stalled.files = &recoveryFiles; stalled.mode = Mode::Windows11X64;
        Controller c(recoveryStore, "taskbar.json", stalled); Preferences on; on.enabled = true; on.autoHideTaskbar = true;
        Check(c.Apply(on) && stalled.autoHide, "core failure fixture initially owns auto-hide");
        stalled.failRestore = true; on.enabled = false;
        Check(!c.Apply(on) && c.Journal().ownsCore && !c.Journal().ownsAutoHide && !stalled.autoHide,
              "failed core shutdown does not prevent independent auto-hide restoration");
        stalled.failRestore = false;
        Check(c.Tick() && !c.Snapshot().pendingRecovery, "only the failed core restoration remains to retry");
    }
    {
        Files recoveryFiles; RecordStore recoveryStore(recoveryFiles);
        Record abandoned; abandoned.ownsAutoHide = true; abandoned.ownsCore = true;
        Check(recoveryStore.Save("taskbar.json", abandoned), "write recovery with unavailable core payload");
        Port missing; missing.files = &recoveryFiles; missing.mode = Mode::Windows11X64; missing.autoHide = true;
        missing.transparencyAcquireError = Error::PayloadIntegrity;
        Controller c(recoveryStore, "taskbar.json", missing);
        Check(!c.Tick() && c.Journal().ownsCore && !c.Journal().ownsAutoHide && !missing.autoHide,
              "unavailable transparency payload cannot block independent auto-hide recovery");
        missing.transparencyAcquireError = Error::None;
        Check(c.Shutdown() && !c.Snapshot().pendingRecovery, "restored payload finishes remaining recovery");
    }
    for(auto mode:{Mode::Classic,Mode::Windows11X64})for(bool original:{false,true}){
        Files lifecycleFiles;RecordStore lifecycleStore(lifecycleFiles);Port lifecyclePort;lifecyclePort.files=&lifecycleFiles;lifecyclePort.mode=mode;lifecyclePort.autoHide=original;
        Visibility tray;tray.window=12;tray.process=33;tray.processCreated=45;lifecyclePort.visibility={tray};
        Preferences prefs;prefs.enabled=true;prefs.transparentTaskbar=false;prefs.autoHideTaskbar=true;
        dockOwner=DockOwner::Windows;
        {
            Controller first(lifecycleStore,"taskbar.json",lifecyclePort);
            Check(first.Apply(prefs)&&lifecyclePort.autoHide&&!lifecyclePort.fullyHidden,"explicit auto-hide applies when Windows owns the taskbar");
            dockOwner=DockOwner::Dock;first.SetAutoHideDemand(true);
            Check(first.Tick()&&lifecyclePort.autoHide&&lifecyclePort.fullyHidden,"Dock retains independent fully-hidden policy");
            dockOwner=DockOwner::Windows;first.SetAutoHideDemand(false);
            Check(first.Tick()&&lifecyclePort.autoHide&&!lifecyclePort.fullyHidden,"Windows owner keeps explicit edge auto-hide but restores visibility receipts");
            // Actual fullscreen Start handoff changes only effective visibility.
            dockOwner=DockOwner::Fullscreen;first.SetAutoHideDemand(true);
            Check(first.Tick()&&lifecyclePort.fullyHidden,"fullscreen suppresses native taskbar");
            Check(!FullscreenStartReveal(DockOwner::Fullscreen,false,false)&&
                  !FullscreenStartReveal(DockOwner::Inactive,false,true)&&
                  FullscreenStartReveal(DockOwner::Dock,false,true)&&
                  FullscreenStartReveal(DockOwner::PreparingDock,false,true)&&
                  FullscreenStartReveal(DockOwner::Windows,false,true)&&
                  FullscreenStartReveal(DockOwner::Fullscreen,false,true)&&
                  FullscreenStartReveal(DockOwner::Windows,true,true)&&
                  !FullscreenStartReveal(DockOwner::Windows,true,false),"verified Start transition policy");
            fullscreenStartReveal=true;dockOwner=DockOwner::Windows;first.SetAutoHideDemand(false);
            Check(first.Tick()&&!lifecyclePort.fullyHidden&&first.Journal().preferences==prefs&&
                  lifecyclePort.autoHide==original,"Start temporarily releases app-owned hide without saving preferences");
            const auto revealWrites=lifecyclePort.writes;
            Check(first.Tick()&&first.Tick()&&lifecyclePort.writes==revealWrites&&!lifecyclePort.fullyHidden,
                  "no repeated system auto-hide writes during verified Start");
            fullscreenStartReveal=false;dockOwner=DockOwner::Fullscreen;first.SetAutoHideDemand(true);
            Check(first.Tick()&&lifecyclePort.fullyHidden&&lifecyclePort.autoHide&&first.Journal().preferences==prefs,
                  "dismissed Start restores fullscreen suppression");
            dockOwner=DockOwner::Inactive;
            Check(first.Shutdown()&&lifecyclePort.autoHide==original&&first.Journal().preferences==prefs&&!first.Snapshot().pendingRecovery,
                "shutdown restores pre-session auto-hide without erasing the saved switch");
        }
        dockOwner=DockOwner::Windows;
        {
            Controller restarted(lifecycleStore,"taskbar.json",lifecyclePort);
            Check(restarted.Tick()&&lifecyclePort.autoHide&&restarted.Journal().preferences==prefs,"startup reapplies saved auto-hide");
            // Deliberately omit shutdown: the next controller replays the durable receipt.
        }
        {
            Controller recovery(lifecycleStore,"taskbar.json",lifecyclePort);
            Check(recovery.Tick()&&lifecyclePort.autoHide,"recovery restores stale ownership before applying this session's preference");
            auto disabled=prefs;disabled.enabled=false;
            Check(recovery.Apply(disabled)&&lifecyclePort.autoHide==original&&!recovery.Snapshot().pendingRecovery,
                "disabling restores the original Windows state after recovery");
            const auto priorWrites=lifecyclePort.writes;
            disabled.autoHideTaskbar=false;
            Check(recovery.Apply(disabled)&&lifecyclePort.autoHide==original&&lifecyclePort.writes==priorWrites,
                "an inactive feature and off switch do not modify native settings");
            dockOwner=DockOwner::Inactive;
            Check(recovery.Shutdown(),"disabled taskbar exits cleanly");
        }
    }
    {
        // A Lume surface may demand auto-hide independently of taskbar preferences.
        Files demandFiles; RecordStore demandStore(demandFiles);
        Port win11; win11.files = &demandFiles; win11.mode = Mode::Windows11X64;
        Controller c(demandStore, "taskbar.json", win11);
        c.SetAutoHideDemand(true);
        Check(c.Tick() && win11.autoHide && win11.starts == 0 && c.Snapshot().active &&
              !c.Snapshot().preferences.enabled,
              "demand alone hides the taskbar without starting transparency or enabling the module");
        c.SetAutoHideDemand(false);
        Check(c.Tick() && !win11.autoHide && !c.Snapshot().active && !c.Snapshot().pendingRecovery,
              "withdrawn demand restores the original visible taskbar");
        Preferences visible; visible.enabled = true; visible.autoHideTaskbar = false;
        c.SetAutoHideDemand(true);
        Check(c.Apply(visible) && win11.autoHide && win11.starts == 1,
              "demand overrides a visible-taskbar preference but keeps transparency");
        c.SetAutoHideDemand(false);
        Check(c.Tick() && !win11.autoHide && win11.core, "user preference applies again once demand ends");
        Files hiddenFiles; RecordStore hiddenStore(hiddenFiles);
        Port classic; classic.files = &hiddenFiles; classic.autoHide = true;
        Controller restored(hiddenStore, "taskbar.json", classic);
        restored.SetAutoHideDemand(true);
        Check(restored.Tick() && restored.Shutdown() && classic.autoHide,
              "shutdown keeps a taskbar the user had already auto-hidden");
    }
    {
        // Transparency payload or access errors must not discard hiding edits.
        for (const auto failure : {Error::MissingPayload, Error::PayloadIntegrity, Error::FrameworkInstall,
                                   Error::Conflict, Error::CoreAccessDenied}) {
            Files hideFiles; RecordStore hideStore(hideFiles);
            Port denied; denied.files = &hideFiles; denied.mode = Mode::Windows11X64;
            denied.transparencyAcquireError = failure;
            Visibility window; window.window = 201; window.process = 20; window.processCreated = 30;
            denied.visibility = {window};
            Controller c(hideStore, "taskbar.json", denied);
            Preferences hidden; hidden.enabled = true; hidden.autoHideTaskbar = true;
            hidden.hideBehavior = HideBehavior::FullyHidden;
            Check(!c.Apply(hidden) && c.Snapshot().error == failure && denied.autoHide && denied.fullyHidden &&
                  c.Snapshot().hideApplied && c.Snapshot().effectiveAutoHide && c.Snapshot().fullyHidden,
                  "transparency acquisition failure preserves applied hiding");
            Check(c.Journal().preferences == hidden && c.Journal().hiddenTaskbars.size() == 1 && denied.starts == 0,
                  "hiding preference is durable even when transparency cannot acquire");
            const auto starts = denied.starts, stops = denied.stops, resets = denied.resetFailures;
            denied.fullyHidden = false;
            Check(c.MaintainHiding() && denied.autoHide && denied.fullyHidden && c.Snapshot().hideApplied &&
                  c.Snapshot().error == failure && !c.Snapshot().running && denied.starts == starts &&
                  denied.stops == stops && denied.resetFailures == resets,
                  "paused transparency still maintains hiding without a core retry");
            denied.visibility.clear();
            Check(!c.MaintainHiding() && !c.Snapshot().hideApplied && c.Snapshot().error == failure &&
                  c.Journal().hiddenTaskbars.size() == 1 && denied.starts == starts && denied.stops == stops,
                  "temporarily missing taskbars invalidate hiding evidence while retaining both recoveries");
            denied.visibility = {window};
            Check(c.MaintainHiding() && c.Snapshot().hideApplied, "hiding recovers when the taskbar returns");
            const auto resetFailures = denied.resetFailures;
            hidden.autoHideTaskbar = false;
            Check(!c.Apply(hidden) && !denied.autoHide && !denied.fullyHidden && c.Snapshot().hideApplied &&
                  !c.Snapshot().effectiveAutoHide && c.Journal().hiddenTaskbars.empty(),
                  "turning hiding off restores the taskbar while transparency remains denied");
            Check(denied.resetFailures == resetFailures,
                  "a hiding-only edit does not unblock a known transparency failure");
            hidden.transparentTaskbar = false;
            Check(c.Apply(hidden) && c.Snapshot().running && c.Shutdown(),
                  "hiding-only operation does not require transparency payloads");
        }
    }
    {
        Files hideFiles; RecordStore hideStore(hideFiles);
        Record abandoned; abandoned.ownsCore = true;
        Check(hideStore.Save("taskbar.json", abandoned), "write previous-core-only recovery");
        Port denied; denied.files = &hideFiles; denied.mode = Mode::Windows11X64;
        denied.transparencyAcquireError = Error::CoreAccessDenied;
        Controller c(hideStore, "taskbar.json", denied);
        Preferences hidden; hidden.enabled = true; hidden.transparentTaskbar = false; hidden.autoHideTaskbar = true;
        Check(!c.Apply(hidden) && denied.autoHide && c.Snapshot().hideApplied && c.Journal().ownsCore,
              "previous core recovery failure does not block a new hiding request");
        const auto hideWrites = denied.writes;
        Check(!c.Tick() && denied.autoHide && denied.writes == hideWrites && c.Snapshot().hideApplied,
              "pending core recovery does not toggle hiding during maintenance");
        hidden.autoHideTaskbar = false;
        Check(!c.Apply(hidden) && !denied.autoHide && c.Snapshot().hideApplied,
              "hiding can be turned off even with an unrecoverable old core");
        denied.transparencyAcquireError = Error::None;
        Check(c.Tick() && !c.Journal().ownsCore && c.Shutdown(), "old core recovery can finish independently");
    }
    {
        files.data["taskbar.json"] = "corrupt";
        Port p; p.files = &files; Controller c(store, "taskbar.json", p);
        Preferences enabled; enabled.enabled = true;
        Check(!c.Tick() && !c.Apply(enabled) && p.touches == 0,
              "invalid recovery journal fails closed without guessing original state");
    }
    {
        Files shared; RecordStore sharedStore(shared); Port peer; peer.files = &shared;
        Controller stale(sharedStore, "taskbar.json", peer);
        Record owned; owned.preferences.enabled = true; owned.ownsAutoHide = true;
        Check(sharedStore.Save("taskbar.json", owned), "another instance writes durable ownership");
        const auto active = shared.data.at("taskbar.json");
        peer.acquireError = Error::Busy;
        Preferences enabled; enabled.enabled = true;
        Check(!stale.Apply(enabled) && shared.data.at("taskbar.json") == active && peer.writes == 0,
              "busy peer cannot overwrite active ownership with stale preferences");
        peer.acquireError = Error::None; peer.autoHide = true;
        Check(stale.Apply(enabled) && !stale.Journal().ownsAutoHide && !peer.autoHide,
              "ownership acquisition reloads and recovers latest journal before capturing baseline");
        Check(stale.Shutdown() && !peer.autoHide, "recovered baseline remains intact");
    }
    {
        Files exitFiles; RecordStore exitStore(exitFiles); Port exitPort; exitPort.files = &exitFiles;
        Controller controller(exitStore, "taskbar.json", exitPort);
        Preferences visible; visible.enabled = true; visible.transparentTaskbar = false; visible.autoHideTaskbar = false;
        Check(controller.Apply(visible), "exit failure fixture owns a visible taskbar");
        auto disabled = visible; disabled.enabled = false;
        exitFiles.failWrite = true;
        Check(!controller.Shutdown(disabled) && controller.Snapshot().error == Error::Save,
              "exit cannot claim an unsaved preference was committed");
        Check(exitStore.Load("taskbar.json").record.preferences == visible,
              "failed exit save retains the previous complete settings");
        exitFiles.failWrite = false;
        Check(controller.Shutdown(disabled) && exitStore.Load("taskbar.json").record.preferences == disabled &&
              !HasRecovery(exitStore.Load("taskbar.json").record), "explicit exit retry commits and recovers ownership");
    }
    std::cout << "taskbar controller passed\n";
}
