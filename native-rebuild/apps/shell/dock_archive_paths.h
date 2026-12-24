#pragma once
#include "platform/windows/organizer/desktop_archive.h"

namespace lume::shell::dock_archive {
namespace archive = platform::windows::archive;

// Both intake and catalog use the Organizer's resolved root (not merely
// the parent selected in its directory picker).
inline archive::Plan Plan(const std::filesystem::path& root) {
    return archive::Plan(archive::Desktop(),archive::Desktop(FOLDERID_PublicDesktop),
                         archive::Desktop(FOLDERID_LocalAppData),root);
}
inline std::vector<std::filesystem::path> MissingLegacyRoots(const archive::Plan& plan) {
    std::vector<std::filesystem::path> roots;
    if(!plan.Safe()||!archive::Recognized(plan.base))return roots;
    for(const auto& root:{plan.desk/archive::LegacyName,plan.managed,plan.desk.parent_path()/archive::LegacyName}){
        if(root.empty()||archive::Same(root,plan.base)||!archive::Missing(root)||
           !archive::SafeDirectoryChain(root.parent_path()))continue;
        if(std::none_of(roots.begin(),roots.end(),[&](const auto& seen){return archive::Same(root,seen);}))
            roots.push_back(root);
    }
    return roots;
}
inline void RecoverLegacyShortcut(std::string& file,const archive::Plan& plan,
                                  const std::vector<std::filesystem::path>& formerRoots) {
    const auto path=std::filesystem::u8path(file);
    if(!archive::Link(path))return;
    for(const auto& root:formerRoots) {
        if(!archive::AtOrBelow(path,root))continue;
        const auto relative=path.lexically_relative(root);
        const auto group=relative.parent_path();
        // Receipts attest to an exact known category/name, never a basename
        // search or arbitrary executable substitution.
        if(relative.empty()||relative.is_absolute()||group.has_parent_path()||
           std::none_of(std::begin(archive::groups)+1,std::end(archive::groups),[&](const auto* name){
               return archive::Same(group,name);
           }))continue;
        const auto target=plan.base/relative;
        if(!archive::SafeDirectoryChain(target.parent_path())||archive::Directory(target))continue;
        const auto identity=archive::Identity(target);
        if(identity.empty())continue;
        // A matching receipt must refer to the identity of the current file,
        // not just the existence of another shortcut with the same name.
        const auto local=plan.desk/target.filename(),shared=plan.shared/target.filename();
        if(plan.Receipt({local,target,identity},false)||
           (!plan.shared.empty()&&plan.Public(shared)&&plan.Receipt({shared,target,identity},false))){
            file=target.u8string();return;
        }
    }
}
inline void AppendCatalog(std::vector<std::string>& list,const archive::Plan& plan) {
    std::vector<std::string> archived;
    if(!plan.Catalog(archived))return;
    list.erase(std::remove_if(list.begin(),list.end(),[&](const auto& path){
        return archive::Same(std::filesystem::u8path(path),plan.base);
    }),list.end());
    list.insert(list.end(),archived.begin(),archived.end());
}
inline void AppendLibraryPaths(std::vector<std::string>& list,const archive::Plan& active,
                               const archive::Plan& previousDefault) {
    AppendCatalog(list,active);
    // Selecting a new intake location does not move an existing managed
    // default archive. Its former entries remain valid Launchpad targets.
    if(!archive::Same(active.base,previousDefault.base))AppendCatalog(list,previousDefault);
}
}
