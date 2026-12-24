#pragma once
#include "core/organizer/organizer_model.h"
#include <algorithm>
#include <set>
namespace lume::archive_restore {
template<class Changes>
void Suppress(organizer::State& data,const Changes& changes,const organizer::TextKey& key){
    std::set<std::string> removed;
    for(const auto& change:changes){
        removed.insert(key(change.first));removed.insert(key(change.second));
        if(std::none_of(data.archiveDismissed.begin(),data.archiveDismissed.end(),
            [&](const auto& value){return key(value)==key(change.second);}))
            data.archiveDismissed.push_back(change.second);
    }
    for(auto& c:data.collections)c.items.erase(std::remove_if(c.items.begin(),c.items.end(),
        [&](const auto& item){return removed.count(key(item.path))!=0;}),c.items.end());
}
}