#include "core/application_settings/application_settings.h"
#include "core/application_settings/json_codec.h"
#include <algorithm>
#include <array>
#include <charconv>
namespace lume::application_settings {
namespace {
std::optional<std::array<std::uint32_t, 4>> Version(std::string_view text) {
    if (text.empty() || text.size() > 43) return {};
    std::array<std::uint32_t, 4> parts{};
    unsigned count = 0;
    std::size_t start = 0;
    while (start < text.size()) {
        if (count == 4) return {};
        const auto end = text.find('.', start);
        const auto piece = text.substr(start, end == text.npos ? text.size() - start : end - start);
        if (piece.empty() || !std::all_of(piece.begin(), piece.end(), [](char c) { return c >= '0' && c <= '9'; })) return {};
        const auto result = std::from_chars(piece.data(), piece.data() + piece.size(), parts[count++]);
        if (result.ec != std::errc{} || result.ptr != piece.data() + piece.size()) return {};
        if (end == text.npos) break;
        start = end + 1;
        if (start == text.size()) return {};
    }
    if (count < 2) return {};
    return parts;
}
}
std::optional<int> CompareVersions(std::string_view left, std::string_view right) noexcept {
    const auto a = Version(left), b = Version(right);
    if (!a || !b) return {};
    return *a == *b ? 0 : *a < *b ? -1 : 1;
}
bool IsOfficialUpdateUrl(std::string_view url) noexcept {
    constexpr std::string_view prefix = "https://";
    if (url.size() > 4096 || url.substr(0, prefix.size()) != prefix) return false;
    for (const unsigned char c : url) if (c <= 32 || c >= 127 || c == '\\' || c == '#') return false;
    const auto end = url.find('/', prefix.size());
    if (end == url.npos) return false;
    const auto host = url.substr(prefix.size(), end - prefix.size());
    return host == "lumedesktop.com" || host == "www.lumedesktop.com" || host == "static.lumedesktop.com";
}
ManifestResult EvaluateManifest(std::string_view body, std::string_view current) noexcept {
    try {
        const auto json = detail::ParseObject(body);
        const auto version = json.at("version").get<std::string>();
        const auto comparison = CompareVersions(version, current);
        if (!comparison) return {{"error", {}, 0}, "update-version"};
        if (*comparison <= 0) return {{"current", version, 0}, {}};
        if (!json.contains("runtime") || !json["runtime"].is_string() || json["runtime"] != NativeRuntime ||
            !json.contains("channel") || !json["channel"].is_string() || json["channel"] != NativeChannel)
            return {{"incompatible", version, 0}, "update-incompatible"};
        const auto url = json.at("downloadUrl").get<std::string>();
        const auto checksum = json.at("sha256").get<std::string>();
        const auto pathname = url.substr(0, url.find('?'));
        if (!IsOfficialUpdateUrl(url) || pathname.size() < 4 || pathname.substr(pathname.size() - 4) != ".exe" ||
            checksum.size() != 64 || !std::all_of(checksum.begin(), checksum.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            })) return {{"error", version, 0}, "update-manifest"};
        if (!json.contains("size") || !json["size"].is_number_integer() || json["size"] < 2 ||
            json["size"] > 1073741824) return {{"error", version, 0}, "update-manifest"};
        return {{"available", version, 0}, {}, {url, checksum, json["size"].get<std::uint64_t>()}};
    } catch (...) { return {{"error", {}, 0}, "update-manifest"}; }
}
namespace {
bool SafeHttpsAscii(std::string_view value) noexcept {
    if(value.empty()||value.size()>16384)return false;
    return std::all_of(value.begin(),value.end(),[](unsigned char c){return c>32&&c<127&&c!='\\'&&c!='#';});
}
std::optional<std::pair<std::string,unsigned>> AyuTag(std::string_view tag) {
    if(tag.size()>50||tag.empty()||tag[0]!='v')return {};
    const auto preview=tag.find("-preview.");
    const auto base=tag.substr(1,preview==tag.npos?tag.npos:preview-1);
    if(std::count(base.begin(),base.end(),'.')!=2||!Version(base))return {};
    unsigned revision=65535;
    if(preview!=tag.npos){
        const auto suffix=tag.substr(preview+9);
        const auto parsed=std::from_chars(suffix.data(),suffix.data()+suffix.size(),revision);
        if(suffix.empty()||parsed.ec!=std::errc{}||parsed.ptr!=suffix.data()+suffix.size()||!revision||revision>=65535)return {};
    }
    return std::make_pair(std::string(base),revision);
}
bool HexDigest(std::string_view digest) noexcept {
    return digest.size()==64&&std::all_of(digest.begin(),digest.end(),[](char c){
        return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');});
}
constexpr std::string_view AyuAssetPrefix="https://github.com/ayu045512/ayu-desktop/releases/download/";
}
bool IsAyuReleaseAssetUrl(std::string_view url) noexcept {
    try{
        if(!SafeHttpsAscii(url)||url.substr(0,AyuAssetPrefix.size())!=AyuAssetPrefix)return false;
        const auto rest=url.substr(AyuAssetPrefix.size());
        const auto slash=rest.find('/');
        if(slash==rest.npos)return false;
        const auto tag=AyuTag(rest.substr(0,slash));
        return tag&&rest.substr(slash+1)==std::string("Ayu-Desktop-")+tag->first+"-x64-Setup.exe";
    }catch(...){return false;}
}
bool IsAyuReleaseRedirectUrl(std::string_view url) noexcept {
    if(!SafeHttpsAscii(url))return false;
    for(const std::string_view prefix:{
        "https://release-assets.githubusercontent.com/github-production-release-asset",
        "https://objects.githubusercontent.com/github-production-release-asset"}){
        if(url.size()>prefix.size()&&url.substr(0,prefix.size())==prefix&&
            (url[prefix.size()]=='-'||url[prefix.size()]=='/'))return true;
    }
    return false;
}
// GitHub releases are untrusted JSON. Only the fixed own repository, exact
// versioned setup filename, bounded size and GitHub-provided SHA256 are accepted.
ManifestResult EvaluateGitHubReleases(std::string_view body, std::string_view current) noexcept {
    using Json=nlohmann::json;
    if(body.empty()||body.size()>1048576||!Version(current))return {{"error",{},0},"update-manifest"};
    try{
        std::vector<std::set<std::string>> objects;
        auto json=Json::parse(body,[&](int depth,Json::parse_event_t e,Json& value){
            if(depth>16)throw std::runtime_error("depth");
            if(e==Json::parse_event_t::object_start)objects.emplace_back();
            if(e==Json::parse_event_t::key&&(objects.empty()||!objects.back().insert(value.get<std::string>()).second))
                throw std::runtime_error("duplicate");
            if(e==Json::parse_event_t::object_end)objects.pop_back();
            return true;
        });
        if(!json.is_array()||json.size()>10)return {{"error",{},0},"update-manifest"};
        ManifestResult newest{{"current",std::string(current),0},{}};
        for(const auto& item:json){
            if(!item.is_object()||!item.contains("draft")||!item["draft"].is_boolean()||
                !item.contains("prerelease")||!item["prerelease"].is_boolean()||item["draft"].get<bool>())continue;
            const auto tag=item.at("tag_name").get<std::string>();
            const auto identity=AyuTag(tag);
            if(!identity||item["prerelease"].get<bool>()!=(identity->second!=65535))continue;
            const auto version=identity->first+"."+std::to_string(identity->second);
            if(CompareVersions(version,newest.update.version).value_or(-1)<=0)continue;
            const auto page=std::string("https://github.com/ayu045512/ayu-desktop/releases/tag/")+tag;
            if(item.at("html_url").get<std::string>()!=page)continue;
            const auto& assets=item.at("assets");
            if(!assets.is_array()||assets.size()>40)continue;
            const auto name=std::string("Ayu-Desktop-")+identity->first+"-x64-Setup.exe";
            const auto expected=std::string(AyuAssetPrefix)+tag+"/"+name;
            unsigned matches=0;
            ManifestResult::Installer found;
            for(const auto& asset:assets){
                if(!asset.is_object()||asset.value("name",std::string{})!=name)continue;
                ++matches;
                if(asset.value("state",std::string{})!="uploaded"||
                    asset.value("browser_download_url",std::string{})!=expected||
                    !IsAyuReleaseAssetUrl(expected)||!asset.contains("size")||
                    !asset["size"].is_number_integer()||asset["size"]<2||asset["size"]>1073741824||
                    !asset.contains("digest")||!asset["digest"].is_string())continue;
                const auto digest=asset["digest"].get<std::string>();
                if(digest.rfind("sha256:",0)!=0||!HexDigest(std::string_view(digest).substr(7)))continue;
                found={expected,digest.substr(7),asset["size"].get<std::uint64_t>()};
            }
            if(matches!=1||found.url.empty())continue;
            newest={{"available",version,0},{},found};
        }
        return newest;
    }catch(...){return {{"error",{},0},"update-manifest"};}
}
}
