#pragma once
#include "core/organizer/organizer_model.h"
namespace lume::organizer {
struct DesktopEntry {Item item;bool application=false;std::string fileIdentity;};
struct DesktopSnapshot {std::vector<DesktopEntry> entries;bool complete=false;};
// One window with Desktop and Files tabs for first use; no desktop I/O here.
State DesktopDefaults();
// Upgrade known desktop/file collections, retaining custom collections and groups.
// A desktop tab the user deleted (State::*Retired) is not created again.
bool EnsureDesktopCollections(State&);
// Organizer reset: brings deleted desktop tabs back.
bool RestoreDesktopCollections(State&);
Collection* AutoDesktopParent(State&,unsigned category);
bool ReorganizeDesktopFilters(State&,const TextKey&,const std::function<unsigned(const Item&)>&);
struct DesktopSync {bool changed=false,limited=false;};
// Drop obsolete identity metadata when a dismissal no longer exists.
bool PruneDesktopDismissalIdentities(State&);
// Only complete desktop snapshots can remove old automatically managed references.
// No files are moved or deleted. Existing references retain IDs and user order.
// newCollectionId: a fresh id for a replacement "新增图标" tab if the default
// "新增" tab was renamed or deleted. Without it new entries wait.
DesktopSync SyncDesktop(State&,const DesktopSnapshot&,const TextKey&,const std::string& newCollectionId={},bool manualCollect=false);
}
