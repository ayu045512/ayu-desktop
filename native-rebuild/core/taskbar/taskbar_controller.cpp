#include "core/taskbar/taskbar_controller.h"
#include <utility>
#include "core/taskbar/edition_lock.h"

namespace lume::taskbar {
Controller::Controller(RecordStore& store, std::string path, ITaskbarPort& port)
    : store_(store), path_(std::move(path)), port_(port) {
    const auto loaded = store_.Load(path_);
    record_ = loaded.record; loaded_ = loaded.state;
    initialRecovery_ = HasRecovery(record_);
    if (loaded_ == LoadState::Failed) error_ = Error::Load;
}
Preferences Controller::Effective() const {
    auto value = record_.preferences;
    if (autoHideDemand_ || trayReveal_) {
        // Temporary visibility never changes preferences or starts transparency.
        if (!value.enabled) { value.enabled = true; value.transparentTaskbar = false; }
        value.autoHideTaskbar = !trayReveal_;
    }
    const auto owner = dockOwner.load();
    if (owner == DockOwner::Windows) {
        // Preserve the explicit session preference while Windows owns the bar.
        // Dock's transient full-hide ends here, not the user's edge auto-hide.
        value.autoHideTaskbar=record_.preferences.enabled&&record_.preferences.autoHideTaskbar&&!trayReveal_&&!fullscreenStartReveal.load();
        value.hideBehavior=HideBehavior::AutoHide;
        return value;
    }
    if (RequiresNativeTaskbarHide(owner) || editionLocked.load()) {
        value.enabled = true;
        // Native-mode switching on classic Explorer must not repeatedly
        // disable a requested background accent.
        value.transparentTaskbar = mode_==Mode::Classic&&UsesStableNativeBackdrop(maximizedTaskbarMode.load())&&
            record_.preferences.enabled&&record_.preferences.transparentTaskbar;
        value.autoHideTaskbar = true;
        value.hideBehavior = HideBehavior::FullyHidden;
    }
    return value;
}
bool Controller::Fail(Error error) {
    error_ = error; running_ = false;
    if (acquired_ && !HasRecovery(record_)) {
        port_.Release(); acquired_ = false; transparencyAcquired_ = false;
    }
    return false;
}
bool Controller::Acquire(bool transparency) {
    const bool first = !acquired_;
    const auto error = port_.Acquire(transparency, mode_);
    if (error != Error::None) return Fail(error);
    acquired_ = true; transparencyAcquired_ = transparencyAcquired_ || transparency;
    if (first) {
        // Reload under the cross-process ownership lock. A second instance must
        // never overwrite an active instance's journal with its stale snapshot.
        const auto latest = store_.Load(path_);
        if (latest.state == LoadState::Failed) {
            loaded_ = LoadState::Failed;
            port_.Release(); acquired_ = false; transparencyAcquired_ = false;
            return Fail(Error::Load);
        }
        record_ = latest.record; loaded_ = latest.state;
        initialRecovery_ = HasRecovery(record_);
    }
    return true;
}
bool Controller::Save(Record next) {
    if (!store_.Save(path_, next)) return Fail(Error::Save);
    record_ = std::move(next); loaded_ = LoadState::Loaded;
    return true;
}
bool Controller::Apply(Preferences preferences) {
    if (loaded_ == LoadState::Failed) return Fail(Error::Load);
    const auto previous = record_.preferences;
    if (preferences.enabled != previous.enabled || preferences.autoHideTaskbar != previous.autoHideTaskbar ||
        preferences.hideBehavior != previous.hideBehavior) observingAutoHide_ = yieldedAutoHide_ = false;
    if (preferences.enabled && preferences.transparentTaskbar &&
        (!previous.enabled || !previous.transparentTaskbar || preferences == previous))
        port_.ResetCoreFailure();
    if (!(record_.preferences == preferences)) {
        // Hiding has no dependency on the transparency core or its frameworks.
        // Persist the request under ownership before validating that optional
        // payload, so a broken transparency core cannot discard a hide edit.
        if (!acquired_ && !Acquire(false)) return false;
        auto next = record_; next.preferences = preferences;
        if (!Save(std::move(next))) return false;
    }
    return Tick();
}
bool Controller::RestoreOwned() {
    running_ = false;
    hideApplied_ = false;
    if (!HasRecovery(record_)) {
        if (acquired_) { port_.Release(); acquired_ = false; transparencyAcquired_ = false; }
        return true;
    }
    if (!acquired_) {
        // Taking ownership must not depend on a usable transparency payload:
        // automatic hiding and classic appearance have independent recovery.
        if (!Acquire(false)) return false;
    }
    Error failure = Error::None;
    const auto remember = [&](Error error) { if (failure == Error::None) failure = error; };
    for (std::size_t i = 0; i < record_.appearances.size();) {
        if (port_.RestoreAppearance(record_.appearances[i]) == RestoreResult::Failed) {
            remember(Error::Recovery); ++i; continue;
        }
        auto next = record_; next.appearances.erase(next.appearances.begin() + static_cast<std::ptrdiff_t>(i));
        if (!Save(std::move(next))) { remember(error_); ++i; }
    }
    if (!RestoreHiding()) remember(error_);
    // Restore hiding before a potentially slow or denied core shutdown. A
    // failure restoring the background must not leave the user's taskbar hidden.
    if (record_.ownsCore) {
        const auto error = port_.StopCore(!startedCore_);
        if (error != Error::None) remember(error);
        else {
            startedCore_ = false; initialCoreRecovery_ = false;
            auto next = record_; next.ownsCore = false;
            if (!Save(std::move(next))) remember(error_);
        }
    }
    if (failure != Error::None) return Fail(failure);
    port_.Release(); acquired_ = false; transparencyAcquired_ = false;
    return true;
}
bool Controller::RestoreHiding() {
    hideApplied_ = false;
    observingAutoHide_ = yieldedAutoHide_ = false;
    Error failure = Error::None;
    // Keep these recoveries independent: a missing secondary screen or a
    // failed visibility restore must not leave global auto-hide enabled.
    const bool styled=(stableNativeHidden_||(fullscreenStartReveal.load()&&mode_==Mode::Classic))&&dockOwner.load()==DockOwner::Windows&&
        record_.preferences.enabled&&record_.preferences.transparentTaskbar;
    // Win11 applies ABM_SETSTATE asynchronously; show the native window after it.
    const bool win11=(mode_==Mode::Windows11X64||mode_==Mode::Windows11Arm64)&&dockOwner.load()==DockOwner::Windows;
    const bool startAfterAutoHide=fullscreenStartReveal.load()&&dockOwner.load()==DockOwner::Windows;
    if (!win11&&!startAfterAutoHide) {
        if (!ApplyVisibility(false,false,styled)) failure = error_;
        else stableNativeHidden_=false;
    }
    if (record_.ownsAutoHide) {
        bool current = false;
        auto error = port_.ReadAutoHide(current);
        if (error == Error::None && current != record_.originalAutoHide)
            error = port_.SetAutoHide(record_.originalAutoHide);
        if (error == Error::None) {
            auto next = record_; next.ownsAutoHide = false;
            if (!Save(std::move(next))) error = error_;
        }
        if (failure == Error::None) failure = error;
    }
    if ((win11||startAfterAutoHide) && !ApplyVisibility(false,false,styled) && failure==Error::None) failure=error_;
    return failure == Error::None ? true : Fail(failure);
}
bool Controller::ApplyHiding(const Preferences& preferences) {
    hideApplied_ = false;
    // With no hide request Windows is the owner, including when only transparency is enabled.
    if (!preferences.autoHideTaskbar) {
        if (!RestoreHiding()) return false;
        hideApplied_ = true;
        return true;
    }
    if (yieldedAutoHide_) return true;
    bool current = false;
    auto error = port_.ReadAutoHide(current);
    if (error != Error::None) return Fail(error);
    // Windows 10 redraws its opaque background and animates the entire
    // work-area change during ABM_SETSTATE, even for a transient Dock.
    // In native taskbar mode, if Windows was not auto-hidden in the first
    // place, keep the user's setting/work area stable. Hide only the existing
    // taskbar surface, without SW_HIDE/SW_SHOW or restarting its icon tree.
    if(mode_==Mode::Classic&&UsesStableNativeBackdrop(maximizedTaskbarMode.load())&&
        RequiresNativeTaskbarHide(dockOwner.load())&&!record_.preferences.autoHideTaskbar&&
        !current&&!record_.ownsAutoHide){
        observingAutoHide_=false;
        stableNativeHidden_=true;
        if(!ApplyVisibility(true,true))return false;
        hideApplied_=true;return true;
    }
    stableNativeHidden_=false;
    if (!current && observingAutoHide_) {
        // The OS/user changed a previously confirmed state. Do not fight it on every tick.
        if (record_.ownsAutoHide) {
            auto next = record_; next.ownsAutoHide = false;
            if (!Save(std::move(next))) return false;
        }
        if (!RestoreHiding()) return false;
        yieldedAutoHide_ = true;
        return true;
    }
    if (!current && !record_.ownsAutoHide) {
        auto next = record_; next.ownsAutoHide = true; next.originalAutoHide = current;
        if (!Save(std::move(next))) return false;
    }
    if (current != preferences.autoHideTaskbar &&
        (error = port_.SetAutoHide(preferences.autoHideTaskbar)) != Error::None) return Fail(error);
    observingAutoHide_ = true;
    if (!ApplyVisibility(preferences.autoHideTaskbar && preferences.hideBehavior == HideBehavior::FullyHidden))
        return false;
    hideApplied_ = true;
    return true;
}
bool Controller::MaintainHiding() {
    if (loaded_ == LoadState::Failed) return false;
    const auto previousError = error_;
    const bool wasRunning = running_;
    bool ok = true;
    if ((Effective().enabled || record_.ownsAutoHide || !record_.hiddenTaskbars.empty()) &&
        !acquired_) ok = Acquire(false);
    if (ok) {
        const auto effective = Effective();
        ok = effective.enabled ? ApplyHiding(effective) : RestoreHiding();
    }
    if (previousError != Error::None) error_ = previousError;
    if (ok) running_ = wasRunning;
    return ok;
}
void Controller::ConfirmNativeReveal() {
    // Only during the explicitly requested Classic/Native handoff, not a
    // generic shell visibility watchdog. Never re-show an auto-hidden bar.
    const bool win11=mode_==Mode::Windows11X64||mode_==Mode::Windows11Arm64;
    if (win11) {
        if (dockOwner.load()!=DockOwner::Windows ||
            (!fullscreenStartReveal.load()&&!editionUnlocked.load()&&!SelectsNativeTaskbar(maximizedTaskbarMode.load())) ||
            Effective().autoHideTaskbar || record_.ownsAutoHide || !record_.hiddenTaskbars.empty()) return;
        // A disabled beauty preference may have released the visibility port.
        const bool temporary=!acquired_;
        const auto previousError=error_;
        if (temporary && !Acquire(false)) { error_=previousError; return; }
        bool autoHidden=true;
        std::vector<Visibility> windows;
        if ((!temporary || !HasRecovery(record_)) && !Effective().autoHideTaskbar &&
            port_.ReadAutoHide(autoHidden)==Error::None&&!autoHidden&&
            port_.ReadVisibility(windows)==Error::None) {
            for (auto window:windows) {
                if (dockOwner.load()!=DockOwner::Windows) break;
                if (!window.visible) {
                    window.visible=true;
                    port_.RestoreVisibility(window);
                }
            }
        }
        if (temporary) { port_.Release(); acquired_=false; transparencyAcquired_=false; }
        return;
    }
    if (!acquired_ || mode_!=Mode::Classic ||
        (!fullscreenStartReveal.load()&&!UsesStableNativeBackdrop(maximizedTaskbarMode.load())) ||
        dockOwner.load()!=DockOwner::Windows || Effective().autoHideTaskbar ||
        record_.ownsAutoHide || !record_.hiddenTaskbars.empty()) return;
    bool autoHidden=true;
    if (port_.ReadAutoHide(autoHidden)!=Error::None || autoHidden) return;
    std::vector<Visibility> windows;
    if (port_.ReadVisibility(windows)!=Error::None) return;
    for (auto window : windows) {
        if (dockOwner.load()!=DockOwner::Windows) return;
        if (window.visible) {
            port_.ConfirmNativeRevealOrder(window);
            continue;
        }
        window.visible=true;
        const Appearance* appearance=nullptr;
        if (record_.preferences.enabled && record_.preferences.transparentTaskbar)
            for (const auto& a:record_.appearances) if (SameTarget(a,window)) { appearance=&a; break; }
        // Restore only this verified Explorer window. The port primes the
        // requested accent before showing it and verifies its identity again.
        if (appearance) port_.RestoreVisibilityStyled(window,*appearance);
        else if (!record_.preferences.transparentTaskbar || !record_.preferences.enabled)
            port_.RestoreVisibility(window);
    }
}
void Controller::RefreshUnlockedStartAccent() {
    if (!acquired_ || !transparencyAcquired_ || mode_!=Mode::Classic ||
        (!fullscreenStartReveal.load()&&!editionUnlocked.load()) || dockOwner.load()!=DockOwner::Windows ||
        (!fullscreenStartReveal.load()&&!SelectsNativeTaskbar(maximizedTaskbarMode.load())) ||
        !record_.preferences.enabled || !record_.preferences.transparentTaskbar ||
        Effective().autoHideTaskbar || record_.ownsAutoHide ||
        !record_.hiddenTaskbars.empty())return;
    // Discovery may fail during Explorer's Start redraw even though the old
    // HWND is usable. MakeTransparent revalidates HWND, PID and creation time;
    // never discard or replace the durable original based on this fallback.
    for(const auto& a:record_.appearances){
        if((!fullscreenStartReveal.load()&&!editionUnlocked.load())||dockOwner.load()!=DockOwner::Windows)return;
        port_.MakeTransparent(a);
    }
}
void Controller::RepairOrphans() {
    const auto p = Effective();
    if (p.enabled && p.autoHideTaskbar && p.hideBehavior == HideBehavior::FullyHidden) return;
    if (record_.hiddenTaskbars.empty() && !orphansRepaired_) { port_.RepairHidden(); orphansRepaired_ = true; }
}
bool Controller::ApplyVisibility(bool fullyHidden,bool inPlace,bool styled) {
    if (!fullyHidden) {
        // Repair a stale native-mode receipt from an earlier build only when
        // Windows explicitly owns its bar and native auto-hide is really off.
        // A genuine auto-hide/full-hide preference must keep its original state.
        if ((mode_==Mode::Windows11X64||mode_==Mode::Windows11Arm64||
             (mode_==Mode::Classic&&UsesStableNativeBackdrop(maximizedTaskbarMode.load()))) &&
            dockOwner.load()==DockOwner::Windows && !record_.preferences.autoHideTaskbar &&
            !record_.ownsAutoHide) {
            bool stale=false;
            for (const auto& target : record_.hiddenTaskbars) if (!target.visible) { stale=true; break; }
            bool autoHidden=true;
            if (stale && port_.ReadAutoHide(autoHidden)==Error::None && !autoHidden) {
                auto next=record_;
                for (auto& target : next.hiddenTaskbars) target.visible=true;
                if (!Save(std::move(next))) return false;
            }
        }
        bool ok = true;
        for (std::size_t i = 0; i < record_.hiddenTaskbars.size();) {
            const auto& target=record_.hiddenTaskbars[i];
            const Appearance* appearance=nullptr;
            if(styled)for(const auto& a:record_.appearances)if(SameTarget(a,target)){appearance=&a;break;}
            const auto result=appearance?port_.RestoreVisibilityStyled(target,*appearance):port_.RestoreVisibility(target);
            if (result == RestoreResult::Failed) {
                ok = false; ++i; continue;
            }
            auto next = record_;
            next.hiddenTaskbars.erase(next.hiddenTaskbars.begin() + static_cast<std::ptrdiff_t>(i));
            if (!Save(std::move(next))) return false;
        }
        // Repair orphans once whenever full hiding ends (or Lume starts), not on
        // every maintenance tick, so another tool's own hiding is left alone.
        if (ok && !orphansRepaired_) { port_.RepairHidden(); orphansRepaired_ = true; }
        return ok ? true : Fail(Error::Recovery);
    }
    std::vector<Visibility> windows;
    auto error = port_.ReadVisibility(windows);
    if (error != Error::None) return Fail(error);
    auto next = record_;
    for (auto it = next.hiddenTaskbars.begin(); it != next.hiddenTaskbars.end();) {
        bool found = false;
        for (const auto& window : windows) if (SameTarget(*it, window)) { found = true; break; }
        if (found) ++it; else it = next.hiddenTaskbars.erase(it);
    }
    bool changed = next.hiddenTaskbars.size() != record_.hiddenTaskbars.size();
    for (const auto& window : windows) {
        bool found = false;
        for (const auto& original : next.hiddenTaskbars) if (SameTarget(original, window)) { found = true; break; }
        if (!found) { next.hiddenTaskbars.push_back(window); changed = true; }
    }
    // In-place hiding is exclusively the classic Native handoff with the
    // real system auto-hide disabled. Explorer can have hidden the HWND for
    // a fullscreen app already when we capture it. That is temporary, not an
    // original preference; when Windows owns the bar it must be shown again.
    // This only changes the recovery receipt, never the current hidden frame.
    if (inPlace) for (auto& target : next.hiddenTaskbars) {
        if (!target.visible) { target.visible=true; changed=true; }
    }
    if (changed && !Save(std::move(next))) return false;
    orphansRepaired_ = false;  // Repair again when full hiding later ends.
    for (const auto& window : record_.hiddenTaskbars)
        if ((error = inPlace?port_.HideInPlace(window):port_.Hide(window)) != Error::None) return Fail(error);
    return true;
}
bool Controller::Tick() {
    if (loaded_ == LoadState::Failed) return Fail(Error::Load);
    hideApplied_ = false;
    Error previousCoreError = Error::None;
    if (initialRecovery_) {
        if (!RestoreOwned()) {
            // Independent recovery has finished, while a previous core still
            // cannot restore. Retain only that work, rather than restoring and
            // reapplying hiding on every subsequent retry.
            if (!record_.ownsCore || record_.ownsAutoHide || !record_.appearances.empty() ||
                !record_.hiddenTaskbars.empty()) return false;
            previousCoreError = error_;
            initialCoreRecovery_ = true;
        }
        initialRecovery_ = false;
    }
    const auto preferences = Effective();
    if (!preferences.enabled) {
        if (!RestoreOwned()) return false;
        error_ = Error::None; return true;
    }
    if (!acquired_) {
        if (!Acquire(false)) return false;
        // Acquire reloads the latest journal under the mutex. Re-enter through
        // the independent recovery path, using its current preferences too.
        return Tick();
    }
    if (!ApplyHiding(preferences)) return false;
    Error error = Error::None;
    if (previousCoreError != Error::None) return Fail(previousCoreError);
    if (initialCoreRecovery_) {
        error = port_.StopCore(true);
        if (error != Error::None) return Fail(error);
        initialCoreRecovery_ = false;
        auto next = record_; next.ownsCore = false;
        if (!Save(std::move(next))) return false;
    }
    if (preferences.transparentTaskbar && !transparencyAcquired_) {
        if (!Acquire(true)) return false;
    }
    if (!preferences.transparentTaskbar) {
        if (record_.ownsCore) {
            error = port_.StopCore(!startedCore_);
            if (error != Error::None) return Fail(error);
            startedCore_ = false;
            auto next = record_; next.ownsCore = false;
            if (!Save(std::move(next))) return false;
        }
        while (!record_.appearances.empty()) {
            if (port_.RestoreAppearance(record_.appearances.back()) == RestoreResult::Failed)
                return Fail(Error::Recovery);
            auto next = record_; next.appearances.pop_back();
            if (!Save(std::move(next))) return false;
        }
    } else if (mode_ == Mode::Classic) {
        std::vector<Appearance> windows;
        error = port_.ReadClassic(windows);
        if (error != Error::None) return Fail(error);
        // Retire only targets whose HWND+PID+creation tuple has disappeared.
        auto next = record_;
        for (auto it = next.appearances.begin(); it != next.appearances.end();) {
            bool found = false;
            for (const auto& window : windows) if (SameTarget(*it, window)) { found = true; break; }
            if (!found) it = next.appearances.erase(it); else ++it;
        }
        for (const auto& window : windows) {
            bool found = false;
            for (const auto& original : next.appearances) if (SameTarget(original, window)) { found = true; break; }
            if (!found) next.appearances.push_back(window);
        }
        bool changed = next.appearances.size() != record_.appearances.size();
        if (!changed) for (std::size_t i = 0; i < next.appearances.size(); ++i)
            if (!SameTarget(next.appearances[i], record_.appearances[i])) { changed = true; break; }
        if (changed && !Save(std::move(next))) return false;
        for (const auto& window : record_.appearances)
            if ((error = port_.MakeTransparent(window)) != Error::None) return Fail(error);
    } else {
        if (startedCore_ && !port_.CoreAlive()) {
            startedCore_ = false;
            error = port_.StopCore(true);
            if (error != Error::None) return Fail(error);
        }
        if (!record_.ownsCore) {
            auto next = record_; next.ownsCore = true;
            if (!Save(std::move(next))) return false;
        }
        if (!startedCore_) {
            error = port_.StartCore();
            if (error != Error::None) return Fail(error);
            startedCore_ = true;
        }
    }
    error_ = Error::None; running_ = true; return true;
}
bool Controller::Shutdown(std::optional<Preferences> pending) {
    if (loaded_ == LoadState::Failed) return Fail(Error::Load);
    // Accepted UI edits must survive exit even when their asynchronous apply
    // was cancelled. Take only the ownership lock: do not stage transparency,
    // start a core, or apply effects while shutting down.
    bool saved = true;
    Error saveError = Error::None;
    if (pending && !(record_.preferences == *pending)) {
        saved = (acquired_ || Acquire(false));
        if (saved) { auto next = record_; next.preferences = *pending; saved = Save(std::move(next)); }
        if (!saved) saveError = error_;
    }
    if (!RestoreOwned()) return false;
    if (!saved) return Fail(saveError);
    initialRecovery_ = false; error_ = Error::None;
    return true;
}
Status Controller::Snapshot() const {
    Status status{record_.preferences, mode_, error_, running_, !running_ && HasRecovery(record_), record_.appearances.size(),
                  Effective().enabled};
    const auto effective = Effective();
    status.hideApplied = hideApplied_;
    status.effectiveAutoHide = effective.enabled && effective.autoHideTaskbar && !yieldedAutoHide_;
    status.fullyHidden = status.effectiveAutoHide && effective.hideBehavior == HideBehavior::FullyHidden;
    status.autoHideDemand = autoHideDemand_;
    return status;
}
}  // namespace lume::taskbar
