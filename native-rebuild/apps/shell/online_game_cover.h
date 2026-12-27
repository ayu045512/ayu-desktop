#pragma once
#include <windows.h>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace lume::shell::online_game_cover {
enum class Host { Store, Images, ImagesLegacy, AssetMetadata, GogCatalog, GogImages };
struct Reply { unsigned status=0;std::string contentType,body; };
class CancelSignal final {
public:
    CancelSignal();
    ~CancelSignal();
    CancelSignal(const CancelSignal&)=delete;
    CancelSignal& operator=(const CancelSignal&)=delete;
    void Cancel()const;
    bool Cancelled()const;
    HANDLE Handle()const{return event_;}
private:
    HANDLE event_=nullptr;
};
// All hosts and URL paths are derived internally. The optional transport is
// solely an injected fixture port; the UI cannot provide a URL.
using Transport=std::function<Reply(Host,std::wstring_view,std::size_t,const CancelSignal&)>;
struct Candidate { std::string id,name;std::wstring posterPath{},horizontalPath{}; };
struct SearchResult { std::vector<Candidate> candidates;std::string error; };
struct DownloadResult { std::string bytes,error; };
bool ValidQuery(std::string_view title);
bool ValidAppId(std::string_view id);
bool ValidCandidateId(std::string_view id);
std::wstring SearchPath(std::string_view title,bool english=false);
std::wstring PortraitPath(std::string_view id);
std::wstring AssetMetadataPath(std::string_view id,bool english=false);
SearchResult Search(std::string title,const CancelSignal&,const Transport& fixture={},std::string_view source="all");
DownloadResult Download(std::string id,const CancelSignal&,const Transport& fixture={},bool landscape=false);
DownloadResult DownloadCandidate(const Candidate&,const CancelSignal&,const Transport& fixture={},bool landscape=false);
// Re-encode only a validated portrait as a bounded, inert inline JPEG.
std::string PreviewData(std::string_view bytes,bool landscape=false);
std::string ThumbnailData(std::string_view bytes,bool landscape=false);
}
