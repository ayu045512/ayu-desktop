#include "core/organizer/desktop_organization.h"
#include <algorithm>
#include <map>
#include <set>
namespace lume::organizer {
namespace {
constexpr const char* ApplicationsId="d0c00000-0000-4000-8000-000000000001";
constexpr const char* FilesId="d0c00000-0000-4000-8000-000000000002";
Collection* Role(State& state,DesktopRole role){
    for(auto& collection:state.collections)if(collection.desktopRole==role)return &collection;
    return nullptr;
}
}
State DesktopDefaults(){
    auto state=Defaults();auto& desktop=state.collections.front();
    desktop.title=u8"桌面";desktop.desktopRole=DesktopRole::Applications;
    desktop.bounds=Bounds{0,0,260,680};
    desktop.filterGroups.erase(desktop.filterGroups.begin());
    Collection files;files.id=FilesId;files.title=u8"文件";files.desktopRole=DesktopRole::Files;
    files.filterGroups.erase(files.filterGroups.begin()+1,files.filterGroups.begin()+3);
    files.parent=DefaultCollectionId;state.collections.push_back(std::move(files));
    state.newEntries.defaultTabsMerged=true;
    SyncGroups(state);
    return state;
}
bool EnsureDesktopCollections(State& state){
    bool changed=false,desktopRolesChanged=false;
    for(const auto role:{DesktopRole::Applications,DesktopRole::Files}){
        if(Role(state,role))continue;
        if(role==DesktopRole::Applications?state.applicationsRetired:state.filesRetired)continue;
        const auto title=role==DesktopRole::Applications?u8"桌面":u8"文件";
        auto found=std::find_if(state.collections.begin(),state.collections.end(),[&](const auto& collection){
            return collection.desktopRole==DesktopRole::None&&(collection.title==title||
                (role==DesktopRole::Applications&&collection.id==DefaultCollectionId&&collection.title==u8"桌面收纳"));
        });
        if(found==state.collections.end()){
            if(state.collections.size()>=MaxCollections)continue;
            std::string id=role==DesktopRole::Applications?ApplicationsId:FilesId;
            if(Find(state,id))continue;
            Collection next;next.id=id;next.title=title;next.filterGroups.clear();state.collections.push_back(std::move(next));
            found=state.collections.end()-1;
        }
        found->desktopRole=role;RestoreAutoFilterGroups(*found);
        if(role==DesktopRole::Applications&&found->title==u8"桌面收纳")found->title=title;
        changed=true;desktopRolesChanged=true;
    }
    if(desktopRolesChanged){
        const auto* desktop=Role(state,DesktopRole::Applications);const auto* files=Role(state,DesktopRole::Files);
        if(desktop&&files){
            const std::string desktopId=desktop->id,filesId=files->id;
            const auto* desktopHost=Host(state,desktopId);const auto* filesHost=Host(state,filesId);
            if(desktopHost&&filesHost&&desktopHost!=filesHost){
                const std::string hostId=desktopHost->id;
                MergeGroup(state,filesHost->id,hostId);ActivateTab(state,hostId,desktopId);
                changed=true;
            }
        }
    }
    auto& fresh=state.newEntries;
    // Old inbox tabs are retained, but direct classification no longer creates
    // a new one or resurrects one the user previously deleted.
    if(fresh.collection.empty())if(const auto* old=Find(state,NewEntriesDefaultCollectionId)){
        fresh.collection=old->id;changed=true;
    }
    if(!fresh.defaultTabsMerged){
        const auto* desktop=Role(state,DesktopRole::Applications);
        const auto* files=Role(state,DesktopRole::Files);
        const auto* desktopHost=desktop?Host(state,desktop->id):nullptr;
        const auto* filesHost=files?Host(state,files->id):nullptr;
        if(desktopHost&&filesHost&&desktopHost->id!=filesHost->id){
            const auto targetId=desktopHost->id,sourceId=filesHost->id;
            const auto* active=ActiveTab(state,targetId);
            const std::string activeId=active?active->id:targetId;
            if(files->parent==sourceId||std::any_of(state.collections.begin(),state.collections.end(),[&](const auto& value){
                return value.parent==sourceId;
            })){
                const auto bounds=filesHost->bounds.value_or(Bounds{0,0,420,392});
                DetachTab(state,files->id,bounds);
            }
            const auto* isolatedHost=Host(state,files->id);
            if(isolatedHost&&isolatedHost->id!=targetId){
                MergeGroup(state,isolatedHost->id,targetId);
                ActivateTab(state,targetId,activeId);
            }
            changed=true;
        }
        if(!fresh.collection.empty()){
            const auto* inbox=Find(state,fresh.collection);
            desktop=Role(state,DesktopRole::Applications);
            const auto* inboxHost=inbox?Host(state,inbox->id):nullptr;
            desktopHost=desktop?Host(state,desktop->id):nullptr;
            if(inboxHost&&desktopHost&&inboxHost->id!=desktopHost->id){
                const auto sourceId=inboxHost->id,targetId=desktopHost->id;
                const auto* active=ActiveTab(state,targetId);
                const std::string activeId=active?active->id:targetId;
                if(inbox->parent==sourceId||std::any_of(state.collections.begin(),state.collections.end(),[&](const auto& value){
                    return value.parent==sourceId;
                })){
                    const auto bounds=inboxHost->bounds.value_or(Bounds{0,0,420,392});
                    DetachTab(state,inbox->id,bounds);
                }
                const auto* isolatedHost=Host(state,inbox->id);
                if(!isolatedHost||isolatedHost->id!=targetId){
                    MergeGroup(state,isolatedHost?isolatedHost->id:sourceId,targetId);
                    ActivateTab(state,targetId,activeId);
                }
                changed=true;
            }
        }
        fresh.defaultTabsMerged=true;changed=true;
    }
    return changed;
}
bool RestoreDesktopCollections(State& state){
    const bool retired=state.applicationsRetired||state.filesRetired;
    state.applicationsRetired=state.filesRetired=false;
    return EnsureDesktopCollections(state)||retired;
}
Collection* AutoDesktopParent(State& state,unsigned category){
    const auto role=category==2||category==3?DesktopRole::Applications:DesktopRole::Files;
    if(auto* target=Role(state,role))return target;
    return Find(state,DefaultCollectionId);
}
bool ReorganizeDesktopFilters(State& state,const TextKey& key,const std::function<unsigned(const Item&)>& classify){
    bool changed=false;
    for(auto& collection:state.collections)changed=RestoreAutoFilterGroups(collection)||changed;
    auto* inbox=Find(state,state.newEntries.collection);
    if(!inbox||inbox->desktopRole!=DesktopRole::None||!classify||!key)return changed;
    std::vector<Item> keep;keep.reserve(inbox->items.size());
    for(auto& item:inbox->items){
        const auto category=item.category?item.category:classify(item);
        auto* target=AutoDesktopParent(state,category);
        if(item.filterGroup||!target||target==inbox||target->desktopRole==DesktopRole::None||
            std::any_of(target->items.begin(),target->items.end(),[&](const auto& found){return found.id==item.id||key(found.path)==key(item.path);}))
            keep.push_back(std::move(item));
        else{target->items.push_back(std::move(item));changed=true;}
    }
    inbox->items=std::move(keep);return changed;
}
bool PruneDesktopDismissalIdentities(State& state){
    std::set<std::string> paths(state.newEntries.ignored.begin(),state.newEntries.ignored.end());
    for(const auto& collection:state.collections)
        paths.insert(collection.dismissed.begin(),collection.dismissed.end());
    bool changed=false;
    for(auto it=state.desktopDismissalIdentities.begin();it!=state.desktopDismissalIdentities.end();){
        if(!paths.count(it->first)){it=state.desktopDismissalIdentities.erase(it);changed=true;}
        else ++it;
    }
    return changed;
}
DesktopSync SyncDesktop(State& state,const DesktopSnapshot& source,const TextKey& key,const std::string& /*newCollectionId*/,bool manualCollect){
    DesktopSync result;if(!source.complete||!key)return result;
    auto next=state;result.changed=EnsureDesktopCollections(next);
    auto* applications=Role(next,DesktopRole::Applications);auto* files=Role(next,DesktopRole::Files);
    auto& fresh=next.newEntries;
    if(!applications&&!files&&!fresh.enabled){
        // Both desktop tabs were deleted by the user: nothing is collected.
        if(result.changed&&Valid(next,key))state=std::move(next);else result.changed=false;
        return result;
    }
    std::map<std::string,const DesktopEntry*> live;
    for(const auto& entry:source.entries){
        const auto normalized=NormalizeLocalPath(entry.item.path);
        if(!normalized||*normalized!=entry.item.path||!ValidId(entry.item.id))continue;
        live.emplace(key(entry.item.path),&entry);
    }
    // Entries the user took out stay out. A dismissal ends only when the user
    // puts the entry back into a collection: an entry missing from one desktop
    // scan (a shortcut an update rewrites, a briefly unavailable folder) must
    // not return on the next. Older dismissals are never evicted by item count.
    // Present: in any collection, so an entry the user moved to a custom tab
    // is not added to the desktop tabs a second time.
    const auto sameDismissedFile=[&](const std::string& path,const std::string& identity){
        const auto marker=next.desktopDismissalIdentities.find(path);
        const auto found=live.find(identity);
        if(found==live.end()||found->second->fileIdentity.empty())return true;
        if(marker==next.desktopDismissalIdentities.end()){
            // Preserve legacy exclusions for a file that is still present.
            next.desktopDismissalIdentities.emplace(path,found->second->fileIdentity);
            result.changed=true;return true;
        }
        // Same path, but different filesystem identity: this is a new entry,
        // not the file that was previously removed from the organizer.
        return marker->second==found->second->fileIdentity;
    };
    std::set<std::string> present,dismissed;
    for(const auto& collection:next.collections)
        for(const auto& item:collection.items)present.insert(key(item.path));
    std::vector<Collection*> roles;for(auto* collection:{applications,files})if(collection)roles.push_back(collection);
    for(auto* collection:roles){
        std::vector<std::string> keep;
        for(auto& path:collection->dismissed){
            const auto identity=key(path);
            if(present.count(identity)||!sameDismissedFile(path,identity)||!dismissed.insert(identity).second){result.changed=true;continue;}
            keep.push_back(std::move(path));
        }
        collection->dismissed=std::move(keep);
    }
    for(const auto& identity:dismissed)live.erase(identity);
    // New entries are classified directly; seeded remains a compatible
    // persisted marker for older configurations.
    if(fresh.enabled){
        // An ignored entry that left the desktop, or was put into a collection
        // by the user, is no longer remembered.
        std::vector<std::string> keep;
        for(auto& path:fresh.ignored){
            const auto identity=key(path);
            if(!live.count(identity)||present.count(identity)||!sameDismissedFile(path,identity)){result.changed=true;continue;}
            live.erase(identity);keep.push_back(std::move(path));
        }
        fresh.ignored=std::move(keep);
    }else if(fresh.seeded||!fresh.ignored.empty()){
        fresh.seeded=false;fresh.ignored.clear();result.changed=true;
    }
    Collection* inbox=nullptr;
    if(!fresh.collection.empty()){
        inbox=Find(next,fresh.collection);
        if(inbox&&inbox->desktopRole!=DesktopRole::None)inbox=nullptr;
        if(inbox&&!fresh.replacementCollection&&inbox->title!=NewEntriesTitle)inbox=nullptr;
        if(inbox){
            // An automatic reference whose desktop entry is gone goes with it.
            const auto before=inbox->items.size();
            inbox->items.erase(std::remove_if(inbox->items.begin(),inbox->items.end(),[&](const Item& item){
                return item.desktop&&!live.count(key(item.path));}),inbox->items.end());
            if(inbox->items.size()!=before)result.changed=true;
        }
    }
    // Reclassify only uncustomized, live references in the old automatic inbox.
    // A user-renamed group, manually assigned filter, or non-desktop item is kept.
    if(fresh.enabled&&inbox&&(inbox->title==NewEntriesTitle||inbox->title==NewEntriesFallbackTitle)){
        std::vector<Item> keep;
        for(auto& item:inbox->items){
            const auto found=live.find(key(item.path));
            const bool app=item.category?item.category==2||item.category==3:
                found!=live.end()&&found->second->application;
            auto* target=app?applications:files;
            if(item.desktop&&!item.filterGroup&&found!=live.end()&&target&&
                std::none_of(target->items.begin(),target->items.end(),[&](const auto& existing){
                    return existing.id==item.id||key(existing.path)==key(item.path);
                })){
                target->items.push_back(std::move(item));result.changed=true;
            }else keep.push_back(std::move(item));
        }
        inbox->items=std::move(keep);
    }
    // Entries already shown in a custom collection stay there only.
    std::set<std::string> custom;
    for(const auto& collection:next.collections)if(collection.desktopRole==DesktopRole::None)
        for(const auto& item:collection.items)custom.insert(key(item.path));
    std::vector<DesktopEntry> moving;
    std::set<std::string> movingKeys;
    std::set<std::string> retained;
    for(auto* collection:roles){
        const auto role=collection->desktopRole;
        std::vector<Item> keep;
        for(auto item:collection->items){
            const auto identity=key(item.path);const auto found=live.find(identity);
            if(found==live.end()){
                if(item.desktop){result.changed=true;continue;}
                keep.push_back(std::move(item));continue;
            }
            const auto& entry=*found->second;
            const auto expected=(item.category?item.category==2||item.category==3:entry.application)?DesktopRole::Applications:DesktopRole::Files;
            if(!item.desktop){item.desktop=true;result.changed=true;}
            const auto name=DisplayName(entry.item.path,entry.item.kind);
            if(item.kind!=entry.item.kind||item.name!=name){item.kind=entry.item.kind;item.name=name;result.changed=true;}
            // The proper tab was deleted by the user: leave the entry where it is.
            if(!item.filterGroup&&role!=expected&&(expected==DesktopRole::Applications?applications:files)){
                movingKeys.insert(identity);moving.push_back({std::move(item),expected==DesktopRole::Applications});result.changed=true;}
            else{retained.insert(identity);keep.push_back(std::move(item));}
        }
        collection->items=std::move(keep);
    }
    for(const auto& [identity,entry]:live)if(!retained.count(identity)&&!custom.count(identity)&&movingKeys.insert(identity).second){
        // A disabled switch is true manual mode. Watchers may reconcile
        // references already present, but never collect an untracked entry.
        if(!fresh.enabled&&!manualCollect)continue;
        if(fresh.enabled&&!(entry->application?applications:files)){
            // Starting point, and its desktop tab was deleted: it stays out.
            fresh.ignored.push_back(entry->item.path);result.changed=true;
        }
        else moving.push_back(*entry);
    }
    if(fresh.enabled&&!fresh.seeded){fresh.seeded=true;result.changed=true;}
    for(auto& entry:moving){
        auto* target=entry.application?applications:files;const auto identity=key(entry.item.path);
        if(!target)continue;  // That desktop tab was deleted by the user.
        if(!retained.insert(identity).second)continue;
        entry.item.desktop=true;entry.item.name=DisplayName(entry.item.path,entry.item.kind);
        target->items.push_back(std::move(entry.item));result.changed=true;
    }
    result.changed=PruneDesktopDismissalIdentities(next)||result.changed;
    if(result.changed&&Valid(next,key))state=std::move(next);
    else if(result.changed)result.changed=false;
    return result;
}
}
