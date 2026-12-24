#pragma once
#include "core/ui/page_bridge.h"
#include <string>

namespace lume::shell {
inline bool IsOrganizerArchiveSettingsCommand(ui::PageCommand command) {
    return command==ui::PageCommand::OrganizerChooseArchiveDirectory ||
           command==ui::PageCommand::OrganizerRefreshArchiveDirectory;
}

// The Windows picker only returns a filesystem directory. Keeping the command
// dispatch separate gives the native handler a deterministic cancellation test.
template<class Session,class Picker>
bool HandleOrganizerArchiveSettings(ui::PageCommand command,Session& session,Picker pick) {
    if (command==ui::PageCommand::OrganizerChooseArchiveDirectory) {
        const auto selected=pick(session.ArchiveDirectory());
        if (!selected.empty()) session.SetArchiveDirectory(selected);
        return true;
    }
    if (command==ui::PageCommand::OrganizerRefreshArchiveDirectory) {
        session.RefreshArchive();
        return true;
    }
    return false;
}
} // namespace lume::shell
