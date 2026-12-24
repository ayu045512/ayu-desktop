#pragma once
#include "platform/windows/organizer/item_category.h"
#include "platform/windows/organizer/desktop_archive_tree.h"
#include <shlobj.h>
#include <wrl/client.h>
#include <array>
#include "platform/windows/organizer/organizer_drop_target.h"
#include <functional>
#include <memory>
#include <set>
#include <vector>
#include <fstream>

namespace lume::platform::windows::archive {
namespace fs=std::filesystem;
inline constexpr const wchar_t* groups[]={L"",L"文件夹",L"软件",L"游戏",L"其他"};
inline fs::path Desktop(const KNOWNFOLDERID& folder=FOLDERID_Desktop){
    PWSTR raw=nullptr;fs::path result;
    if(SUCCEEDED(SHGetKnownFolderPath(folder,0,nullptr,&raw))&&raw)result=raw;
    CoTaskMemFree(raw);return result;
}
inline bool Directory(const fs::path& dir){
    const auto a=GetFileAttributesW(dir.c_str());
    return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY)&&!(a&FILE_ATTRIBUTE_REPARSE_POINT);
}
inline bool Missing(const fs::path& p){
    if(GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES)return false;
    const auto e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND;
}
inline std::wstring Identity(const fs::path& p){
    const auto h=CreateFileW(p.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE)return {};
    BY_HANDLE_FILE_INFORMATION i{};const bool ok=GetFileInformationByHandle(h,&i)!=FALSE;CloseHandle(h);
    if(!ok||(i.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_HIDDEN))||
       !(i.nFileIndexLow||i.nFileIndexHigh))return {};
    return std::to_wstring(i.dwVolumeSerialNumber)+L"-"+std::to_wstring(i.nFileIndexHigh)+L"-"+
        std::to_wstring(i.nFileIndexLow)+L"-"+std::to_wstring(i.ftCreationTime.dwHighDateTime)+L"-"+
        std::to_wstring(i.ftCreationTime.dwLowDateTime);
}
inline bool Link(const fs::path& p){
    const auto ext=OrganizerPathKey(p.extension().u8string());
    return ext==".lnk"||ext==".url";
}
inline bool Same(const fs::path& a,const fs::path& b){return !a.empty()&&OrganizerPathKey(a.u8string())==OrganizerPathKey(b.u8string());}
inline constexpr auto LegacyName=L"阿虞收纳";
inline constexpr auto AppArchiveName=L"AyuDesktopArchive";
inline bool SafeDirectoryChain(const fs::path& path) {
    if(!path.is_absolute()||path!=path.lexically_normal()||
       GetDriveTypeW(path.root_path().c_str())!=DRIVE_FIXED)return false;
    for(auto p=path;p!=p.root_path();p=p.parent_path())if(!Directory(p))return false;
    return true;
}
inline bool AtOrBelow(const fs::path& path,const fs::path& ancestor) {
    if(!path.is_absolute()||!ancestor.is_absolute())return false;
    for(auto p=path;;p=p.parent_path()){
        if(Same(p,ancestor))return true;
        if(p==p.root_path())return false;
    }
}
inline bool Recognized(const fs::path& path) {
    return Directory(path)&&Directory(path/L".ayu-history");
}
// A same-volume rename preserves folder/file identities and the restore receipts.
// For Desktop redirected to another fixed drive, keep storage beside Desktop.
inline fs::path OffDesktop(const fs::path& d,const fs::path& local) {
    if(SafeDirectoryChain(local)&&Same(local.root_path(),d.root_path())&&!AtOrBelow(local,d))
        return local/AppArchiveName;
    return d.parent_path()/LegacyName;
}
inline fs::path Root(const fs::path& d,const fs::path& local) {
    const auto old=d/LegacyName;
    if(Recognized(old))return old;
    const auto managed=OffDesktop(d,local);
    if(Recognized(managed))return managed;
    const auto sibling=d.parent_path()/LegacyName;
    if(Recognized(sibling))return sibling;
    return managed;
}
inline bool MoveLibrary(const fs::path& from,const fs::path& to,const std::wstring& id) {
    return !id.empty()&&from.is_absolute()&&to.is_absolute()&&
           from!=from.root_path()&&to!=to.root_path()&&
           SafeDirectoryChain(from.parent_path())&&SafeDirectoryChain(to.parent_path())&&
           Same(from.root_path(),to.root_path())&&!AtOrBelow(to,from)&&
           Recognized(from)&&Identity(from)==id&&Missing(to)&&
           MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE;
}
inline bool ValidRoot(const fs::path& root,const fs::path& desk,const fs::path& shared={}){
    return !root.empty()&&root.is_absolute()&&root!=root.root_path()&&root==root.lexically_normal()&&
        SafeDirectoryChain(root.parent_path())&&!Same(root,desk)&&!Same(root,shared)&&
        !AtOrBelow(desk,root)&&!AtOrBelow(shared,root)&&!AtOrBelow(root,shared);
}
inline bool PrepareRoot(const fs::path& root,const fs::path& desk,const fs::path& shared={}){
    if(!ValidRoot(root,desk,shared))return false;
    if(Recognized(root))return true;
    if(Missing(root)&&!CreateDirectoryW(root.c_str(),nullptr))return false;
    std::error_code ec;
    if(!SafeDirectoryChain(root)||!fs::is_empty(root,ec)||ec)return false;
    const auto history=root/L".ayu-history";
    if(!CreateDirectoryW(history.c_str(),nullptr))return false;
    SetFileAttributesW(history.c_str(),FILE_ATTRIBUTE_HIDDEN);
    return Recognized(root);
}
inline bool EquivalentShortcut(const fs::path& first,const fs::path& second){
    if(OrganizerPathKey(first.extension().u8string())!=".lnk"||OrganizerPathKey(second.extension().u8string())!=".lnk"||
       Identity(first).empty()||Identity(second).empty())return false;
    struct Target { std::wstring path,args,working; };
    const auto read=[](const fs::path& path,Target& out){
        Microsoft::WRL::ComPtr<IShellLinkW> link;Microsoft::WRL::ComPtr<IPersistFile> persist;
        if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))||
           FAILED(link.As(&persist))||FAILED(persist->Load(path.c_str(),STGM_READ)))return false;
        std::vector<wchar_t> buffer(32768);
        const auto length=static_cast<int>(buffer.size());
        if(FAILED(link->GetPath(buffer.data(),length,nullptr,SLGP_RAWPATH))||!*buffer.data())return false;
        out.path=buffer.data();buffer.front()=0;
        if(FAILED(link->GetArguments(buffer.data(),length)))return false;
        out.args=buffer.data();buffer.front()=0;
        if(FAILED(link->GetWorkingDirectory(buffer.data(),length)))return false;
        out.working=buffer.data();return true;
    };
    Target a,b;
    return read(first,a)&&read(second,b)&&_wcsicmp(a.path.c_str(),b.path.c_str())==0&&a.args==b.args&&
        _wcsicmp(a.working.c_str(),b.working.c_str())==0;
}
using Changes=std::map<std::string,std::string>;
struct Row{fs::path original,stored;mutable std::wstring id;};
struct LockedArchiveFile{
    HANDLE value=INVALID_HANDLE_VALUE;
    explicit LockedArchiveFile(HANDLE h):value(h){}
    ~LockedArchiveFile(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    LockedArchiveFile(const LockedArchiveFile&)=delete;
    LockedArchiveFile& operator=(const LockedArchiveFile&)=delete;
};
// For cross-volume moves the new file has a different Windows identity. Create
// it exclusively, compare both locked streams, and record that identity before
// discarding the source through its already-open (not name-based) handle.
inline bool MoveAcrossVolumes(const fs::path& from,const fs::path& to,std::wstring& identity,
    const std::function<bool(const std::wstring&)>& registerDestination){
    const auto attr=GetFileAttributesW(from.c_str());
    if(attr==INVALID_FILE_ATTRIBUTES||(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_READONLY))||
       identity.empty()||Identity(from)!=identity||!Missing(to)||!CopyFileW(from.c_str(),to.c_str(),TRUE))return false;
    auto newIdentity=Identity(to);
    bool committed=false;
    try{
        LockedArchiveFile source(CreateFileW(from.c_str(),GENERIC_READ|DELETE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
        LockedArchiveFile output(CreateFileW(to.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
        if(source.value!=INVALID_HANDLE_VALUE&&output.value!=INVALID_HANDLE_VALUE&&
           !newIdentity.empty()&&Identity(from)==identity&&Identity(to)==newIdentity){
            LARGE_INTEGER sourceBytes{},outputBytes{};
            bool same=GetFileSizeEx(source.value,&sourceBytes)&&GetFileSizeEx(output.value,&outputBytes)&&
                sourceBytes.QuadPart==outputBytes.QuadPart;
            std::array<char,65536> a{},b{};
            while(same){
                DWORD aRead=0,bRead=0;
                same=ReadFile(source.value,a.data(),static_cast<DWORD>(a.size()),&aRead,nullptr)&&
                    ReadFile(output.value,b.data(),static_cast<DWORD>(b.size()),&bRead,nullptr)&&
                    aRead==bRead&&std::equal(a.begin(),a.begin()+aRead,b.begin());
                if(!same||!aRead)break;
            }
            FILE_DISPOSITION_INFO release{TRUE};
            if(same&&registerDestination(newIdentity)&&SetFileInformationByHandle(source.value,FileDispositionInfo,&release,sizeof(release))){
                identity=std::move(newIdentity);committed=true;
            }
        }
    }catch(...){}
    if(!committed&&!newIdentity.empty()&&Identity(to)==newIdentity)DeleteFileW(to.c_str());
    return committed;
}
inline constexpr auto StructureMarker=L".ayu-section";
inline constexpr auto DesktopGroup=L"\u684c\u9762";
inline constexpr auto FilesGroup=L"\u6587\u4ef6";
inline constexpr auto LaunchpadGroup=L"\u542f\u52a8\u53f0";
inline bool Structural(const fs::path& path){
    return Directory(path)&&Directory(path/StructureMarker);
}
inline std::wstring SectionName(const std::string& text){
    auto name=fs::u8path(text).wstring();
    for(auto& ch:name)if(ch<32||wcschr(L"<>:\"/\\|?*",ch))ch=L'_';
    if(name.size()>72){name.resize(72);if(name.back()>=0xd800&&name.back()<=0xdbff)name.pop_back();}
    while(!name.empty()&&(name.back()==L' '||name.back()==L'.'))name.pop_back();
    if(name.empty())name=L"_";
    auto first=name.substr(0,name.find(L'.'));
    const auto key=OrganizerPathKey(fs::path(first).u8string());
    if(name.front()==L'.'||key=="con"||key=="prn"||key=="aux"||key=="nul"||key=="conin$"||key=="conout$"||
       ((key.rfind("com",0)==0||key.rfind("lpt",0)==0)&&(first.size()==4)))name=L"_"+name;
    return name;
}
struct Plan{
    const fs::path desk,base,history,shared,managed;
    std::vector<Row> rows;
    size_t skipped=0;
    std::vector<std::wstring> skippedDetails;
    void NoteSkipped(const fs::path& path,const std::wstring& reason){
        ++skipped;skippedDetails.push_back(path.wstring()+L" — "+reason);
    }
    explicit Plan(const fs::path& d,fs::path other={},const fs::path& local=Desktop(FOLDERID_LocalAppData),const fs::path& configured={}):
        desk(d),base(configured.empty()?Root(d,local):configured),history(base/L".ayu-history"),shared(std::move(other)),managed(OffDesktop(d,local)){}
    bool Public(const fs::path& p)const{return Same(p.parent_path(),shared)&&Link(p)&&Directory(shared);}
    bool StoragePath(const fs::path& dir)const{
        if(dir.lexically_normal()!=dir||!AtOrBelow(dir,base)||Same(dir,base))return false;
        if(Same(dir.parent_path(),base)){
            if(Same(dir,base/LaunchpadGroup))return true;
            for(unsigned i=1;i<=4;++i)if(Same(dir,base/groups[i]))return true;
            return false;
        }
        return Same(dir.parent_path().parent_path(),base)&&!Same(dir.parent_path(),history)&&
               !Same(dir.filename(),fs::path(StructureMarker));
    }
    fs::path Section(const fs::path& parent,const std::wstring& name,const std::wstring& id)const{
        const auto ideal=parent/name;
        if(Missing(ideal)||Structural(ideal))return ideal;
        return parent/(name+L" ("+id+L")");
    }
    fs::path Top(const organizer::State& state,const organizer::Collection& c)const{
        auto name=SectionName(c.title);
        if(c.desktopRole==organizer::DesktopRole::Applications&&Same(name,DesktopGroup))return Section(base,DesktopGroup,L"desktop");
        if(c.desktopRole==organizer::DesktopRole::Files&&Same(name,FilesGroup))return Section(base,FilesGroup,L"files");
        const auto reserved=[&]{if(Same(name,DesktopGroup)||Same(name,FilesGroup)||Same(name,LaunchpadGroup))return true;
            for(unsigned i=1;i<=4;++i)if(Same(name,groups[i]))return true;
            return false;};
        const bool duplicate=std::any_of(state.collections.begin(),state.collections.end(),[&](const auto& other){
            return other.id!=c.id&&other.id<c.id&&Same(name,SectionName(other.title));
        });
        const auto id=SectionName(c.id);
        if(duplicate||reserved())name+=L" ("+id+L")";
        return Section(base,name,id);
    }
    fs::path Bucket(const organizer::State& state,const organizer::Collection& c,unsigned filter)const{
        const auto top=Top(state,c);
        auto name=std::wstring(groups[4]);
        const auto it=std::find_if(c.filterGroups.begin(),c.filterGroups.end(),[&](const auto& g){return g.id==filter;});
        if(it!=c.filterGroups.end()){
            name=SectionName(it->title);
            if(std::any_of(c.filterGroups.begin(),c.filterGroups.end(),[&](const auto& g){
                return g.id<it->id&&Same(name,SectionName(g.title));
            }))name+=L" ("+std::to_wstring(filter)+L")";
        }
        return Section(top,name,std::to_wstring(filter));
    }
    fs::path Destination(const organizer::State& state,const organizer::Collection& c,const organizer::Item& item)const{
        return Bucket(state,c,item.filterGroup?item.filterGroup:organizer::AutoFilterGroup(c,OrganizerCategories{}.Kind(item)));
    }
    fs::path DefaultDestination(unsigned kind)const{
        const auto top=(kind==1||kind==4)?Section(base,FilesGroup,L"files"):Section(base,DesktopGroup,L"desktop");
        return Section(top,groups[kind>=1&&kind<=4?kind:4],std::to_wstring(kind));
    }
    bool Ensure(const fs::path& dir)const{
        if(!Safe()||!StoragePath(dir)||!PrepareRoot(base,desk,shared))return false;
        if(Same(dir.parent_path(),base)){
            if(Missing(dir)&&!CreateDirectoryW(dir.c_str(),nullptr))return false;
            return Directory(dir);
        }
        const auto create=[](const fs::path& path){
            if(Structural(path))return true;
            if(!Missing(path)||!CreateDirectoryW(path.c_str(),nullptr))return false;
            const auto marker=path/StructureMarker;
            if(!CreateDirectoryW(marker.c_str(),nullptr)){RemoveDirectoryW(path.c_str());return false;}
            SetFileAttributesW(marker.c_str(),FILE_ATTRIBUTE_HIDDEN);
            return Structural(path);
        };
        return create(dir.parent_path())&&create(dir);
    }
    void EnsureLayout(const organizer::State& state)const{
        for(const auto& c:state.collections){
            for(const auto& filter:c.filterGroups)Ensure(Bucket(state,c,filter.id));
            if(c.filterGroups.empty())Ensure(Bucket(state,c,0));
        }
    }
    // After the new configuration has committed, retire only the exact
    // managed directories of deleted groups that contain no user payload.
    // Never recurse into an unknown folder, follow a junction, or remove a
    // directory still addressed by another live group.
    void PruneRemovedEmptyGroups(const organizer::State& before,const organizer::State& after)const{
        if(!Safe()||!Recognized(base))return;
        std::set<std::string> live;
        for(const auto& c:after.collections){
            live.insert(OrganizerPathKey(Top(after,c).u8string()));
            if(c.filterGroups.empty())live.insert(OrganizerPathKey(Bucket(after,c,0).u8string()));
            for(const auto& f:c.filterGroups)live.insert(OrganizerPathKey(Bucket(after,c,f.id).u8string()));
            for(const auto& item:c.items)live.insert(OrganizerPathKey(Destination(after,c,item).u8string()));
        }
        const auto prune=[&](const fs::path& dir){
            if(!AtOrBelow(dir,base)||Same(dir,base)||Same(dir,history)||
               live.count(OrganizerPathKey(dir.u8string()))||!Structural(dir)||!SafeDirectoryChain(dir))return;
            const auto marker=dir/StructureMarker;
            if(!SafeDirectoryChain(marker))return;
            std::error_code ec;
            for(fs::directory_iterator it(dir,ec),end;!ec&&it!=end;it.increment(ec))
                if(!Same(it->path(),marker))return;
            if(ec||!RemoveDirectoryW(marker.c_str()))return;
            if(!RemoveDirectoryW(dir.c_str())&&Directory(dir)&&SafeDirectoryChain(dir)&&
               CreateDirectoryW(marker.c_str(),nullptr))SetFileAttributesW(marker.c_str(),FILE_ATTRIBUTE_HIDDEN);
        };
        for(const auto& previous:before.collections){
            const auto* current=organizer::Find(after,previous.id);
            for(const auto& filter:previous.filterGroups){
                if(!current||std::none_of(current->filterGroups.begin(),current->filterGroups.end(),[&](const auto& f){
                    return f.id==filter.id;
                }))prune(Bucket(before,previous,filter.id));
            }
            if(!current){
                prune(Bucket(before,previous,0));
                prune(Top(before,previous));
            }
        }
    }
    void List(std::vector<std::string>& entries)const{
        std::vector<std::string> listed;if(Catalog(listed))
            entries.insert(entries.end(),listed.begin(),listed.end());
    }
    bool Catalog(std::vector<std::string>& entries)const{
        if(!Safe()||!Recognized(base))return false;
        const auto include=[&](const fs::path& path){
            const auto attrs=GetFileAttributesW(path.c_str());
            return attrs!=INVALID_FILE_ATTRIBUTES&&!(attrs&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_REPARSE_POINT));
        };
        const auto legacy=[&](const fs::path& path){
            if(!Directory(path)||!Same(path.parent_path(),base))return false;
            for(auto name:{groups[1],groups[2],groups[3],groups[4],LaunchpadGroup})
                if(Same(path,base/name))return true;
            return false;
        };
        auto scan=[&](auto&& recurse,const fs::path& dir,unsigned depth)->bool{
            std::error_code ec;
            for(fs::directory_iterator it(dir,ec),end;!ec&&it!=end;it.increment(ec)){
                const auto& p=it->path();
                if(Same(p.filename(),fs::path(StructureMarker))||Same(p,history)||!include(p))continue;
                if((depth==0&&(legacy(p)||Structural(p)))||(depth==1&&Structural(dir)&&Structural(p))){
                    if(!recurse(recurse,p,depth+1))return false;
                    continue;
                }
                if(entries.size()>=10000)return false;
                entries.push_back(p.u8string());
            }
            return !ec;
        };
        if(!scan(scan,base,0))return false;
        std::sort(entries.begin(),entries.end());return true;
    }
    // Enumerate only the controlled archive subtrees; do not descend into
    // junctions or hidden/system folders, or rewrite files outside the library.
    bool RelocationMap(const fs::path& to,Changes& changes)const {
        if(!Safe()||!Recognized(base))return false;
        std::vector<std::string> immediate;if(!Catalog(immediate))return false;
        changes.emplace(base.u8string(),to.u8string());
        const auto append=[&](const fs::path& path){
            const auto relative=path.lexically_relative(base);
            if(relative.empty()||relative.is_absolute()||*relative.begin()==L".."||changes.size()>=16384)return false;
            changes.emplace(path.u8string(),(to/relative).u8string());return true;
        };
        for(const auto& value:immediate){
            const auto path=fs::u8path(value);
            if(!append(path))return false;
            if(!Directory(path))continue;
            std::error_code error;
            for(fs::recursive_directory_iterator it(path,error),end;!error&&it!=end;it.increment(error)){
                const auto attr=GetFileAttributesW(it->path().c_str());
                if(attr==INVALID_FILE_ATTRIBUTES)return false;
                if(attr&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_REPARSE_POINT)){
                    it.disable_recursion_pending();continue;
                }
                if(!append(it->path()))return false;
            }
            if(error)return false;
        }
        return true;
    }
    bool Safe()const{
        if(base==desk||desk==desk.root_path()||!desk.is_absolute()||GetDriveTypeW(desk.root_path().c_str())!=DRIVE_FIXED)return false;
        if(!SafeDirectoryChain(desk)||!ValidRoot(base,desk,shared))return false;
        return Missing(base)||Recognized(base);
    }
    // Each receipt is created before the move. The relative name and NTFS identity
    // must both match. Never read a source or a destination path from a receipt.
    bool Receipt(const Row& row,bool create)const{
        const auto relative=row.stored.lexically_relative(base);
        if(row.id.empty()||relative.empty()||!StoragePath(row.stored.parent_path()))return false;
        const bool nested=!Same(row.stored.parent_path().parent_path(),base);
        const auto content=relative.u8string();
        const auto salt=[](const std::string& value){
            uint64_t id=14695981039346656037ull;
            for(unsigned char byte:value){id^=byte;id*=1099511628211ull;}
            return std::to_wstring(id);
        };
        const auto file=history/(row.id+(nested?L"-"+salt(content):L"")+(Public(row.original)?L".public":L".txt"));
        if(create&&Missing(file)){
            HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(h==INVALID_HANDLE_VALUE)return false;
            DWORD bytes=0;
            const bool ok=WriteFile(h,content.data(),static_cast<DWORD>(content.size()),&bytes,nullptr)&&
                          bytes==content.size()&&FlushFileBuffers(h);
            CloseHandle(h);return ok;
        }
        const auto a=GetFileAttributesW(file.c_str());
        if(a==INVALID_FILE_ATTRIBUTES||(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
        std::ifstream in(file,std::ios::binary);std::string found(content.size(),'\0');
        return in.read(found.data(),static_cast<std::streamsize>(found.size()))&&found==content&&in.peek()==EOF;
    }
    void Build(const organizer::State& data,bool restore){
        if(!Safe())throw std::runtime_error("Unsafe archive");
        std::set<std::string> existing;std::set<std::wstring> seen;
        for(const auto& c:data.collections)for(const auto& item:c.items)existing.insert(OrganizerPathKey(item.path));
        auto consider=[&](const fs::path& original,const fs::path& stored){
            const auto& from=restore?stored:original;const auto& to=restore?original:stored;
            Row row{original,stored,Identity(from)};
            if(row.id.empty()){NoteSkipped(from,L"不支持的项目或无法读取");return;}
            if(!Missing(to)||existing.count(OrganizerPathKey(to.u8string()))){NoteSkipped(from,L"目标已存在："+to.wstring());return;}
            if(restore&&!Receipt(row,false)){NoteSkipped(from,L"没有匹配的还原记录");return;}
            if(!seen.insert(row.id).second){NoteSkipped(from,L"重复引用");return;}
            rows.push_back(row);
        };
        if(restore){
            std::vector<std::string> entries;
            if(Recognized(base)&&!Catalog(entries))throw std::runtime_error("Could not catalog archive");
            for(const auto& entry:entries){
                const auto path=fs::u8path(entry);
                if(!StoragePath(path.parent_path())||Same(path.parent_path(),base/LaunchpadGroup))continue;
                const auto id=Identity(path);
                const bool pub=!shared.empty()&&Link(path)&&Receipt(Row{shared/path.filename(),path,id},false);
                consider((pub?shared:desk)/path.filename(),path);
            }
        }else{
            for(const auto& c:data.collections)for(const auto& item:c.items){
                const auto path=fs::u8path(item.path);
                if(!Same(path.parent_path(),desk)&&!Public(path))continue;
                const auto name=path.filename();
                if(name.empty()||name==L"."||name==L".."||name.wstring().find(L':')!=std::wstring::npos||
                    !_wcsicmp(name.c_str(),base.filename().c_str())||
                    (Same(path.parent_path(),desk)&&!_wcsicmp(name.c_str(),LegacyName)))continue;
                const auto dir=Destination(data,c,item);
                if(!Missing(dir)&&!Structural(dir)){NoteSkipped(path,L"目标分组路径被占用");continue;}
                consider((Public(path)?shared:desk)/name,dir/name);
            }
        }
    }
    bool Move(const Row& row,bool restore,bool numbered=false)const{
        const auto dir=row.stored.parent_path();
        if(!Safe()||(!Same(row.original.parent_path(),desk)&&!Public(row.original))||!StoragePath(dir)||
           (!numbered&&row.stored.filename()!=row.original.filename())||
           (numbered&&(!Same(row.original.parent_path(),desk)||Public(row.original))))return false;
        const auto& from=restore?row.stored:row.original;const auto& to=restore?row.original:row.stored;
        if(!restore&&!Ensure(dir))return false;
        if(!SafeDirectoryChain(dir)||
           (!Same(dir.parent_path(),base)&&(!Structural(dir)||!Structural(dir.parent_path())))||
           !Missing(to)||Identity(from)!=row.id)return false;
        if(!Same(from.root_path(),to.root_path())){
            if(restore&&!Receipt(row,false))return false;
            const auto receipt=[&](const std::wstring& identity){
                return restore||Receipt(Row{row.original,row.stored,identity},true);
            };
            return Directory(from)?MoveDirectoryAcrossVolumes(from,to,row.id,receipt):MoveAcrossVolumes(from,to,row.id,receipt);
        }
        if(!Receipt(row,!restore)||!MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_WRITE_THROUGH))return false;
        if(restore)return true;
        // NTFS name tunneling can replace creation time on rename into a
        // recently removed same-name destination, even on the same volume.
        // The physical file index is unchanged; record its actual post-move
        // identity so a later restore is not rejected as unregistered.
        const auto transferred=Identity(to);
        if(transferred==row.id)return true;
        const auto fileIndex=[](const std::wstring& value){
            const auto last=value.rfind(L'-');
            if(last==std::wstring::npos||!last)return std::wstring{};
            const auto second=value.rfind(L'-',last-1);
            return second==std::wstring::npos?std::wstring{}:value.substr(0,second);
        };
        if(!transferred.empty()&&fileIndex(transferred)==fileIndex(row.id)){
            if(Receipt(Row{row.original,row.stored,transferred},true)){row.id=transferred;return true;}
            if(Missing(from)&&Identity(to)==transferred&&MoveFileExW(to.c_str(),from.c_str(),MOVEFILE_WRITE_THROUGH))return false;
        }
        SetLastError(ERROR_PARTIAL_COPY); // Never discard an uncertain payload.
        return false;
    }
    struct LegacyRow{fs::path from,to;Row receipt;bool recorded=false;};
    std::vector<LegacyRow> LegacyMoves(const organizer::State& data){
        std::vector<std::string> visible;
        std::vector<LegacyRow> result;
        if(!Catalog(visible))return result;
        std::map<std::string,std::pair<const organizer::Collection*,const organizer::Item*>> tracked;
        for(const auto& c:data.collections)for(const auto& item:c.items)tracked.emplace(OrganizerPathKey(item.path),std::make_pair(&c,&item));
        std::set<std::string> reserved;
        for(const auto& value:visible){
            const auto path=fs::u8path(value);
            const auto dir=path.parent_path();
            const bool flat=Same(dir.parent_path(),base);
            const bool nested=Same(dir.parent_path().parent_path(),base)&&Structural(dir)&&Structural(dir.parent_path());
            if(!flat&&!nested)continue;
            unsigned kind=1;for(;kind<=4;++kind)if(Same(dir,base/groups[kind]))break;
            if(flat&&kind>4)continue;
            const auto id=Identity(path);if(id.empty())continue;
            auto original=desk/path.filename();
            bool recorded=Receipt({original,path,id},false);
            if(!recorded&&!shared.empty()&&Public(shared/path.filename())&&Receipt({shared/path.filename(),path,id},false)){
                original=shared/path.filename();recorded=true;
            }
            const auto found=tracked.find(OrganizerPathKey(value));
            if((!recorded||nested)&&found==tracked.end())continue;
            const auto targetDir=found==tracked.end()?DefaultDestination(kind):Destination(data,*found->second.first,*found->second.second);
            const auto to=targetDir/path.filename();
            if(Same(path,to))continue;
            if(!Missing(to)||!reserved.insert(OrganizerPathKey(to.u8string())).second){
                NoteSkipped(path,L"\u76ee\u6807\u5df2\u5b58\u5728\uff1a"+to.wstring());continue;
            }
            result.push_back({path,to,{original,to,id},recorded});
        }
        return result;
    }
    bool Migrate(const std::vector<LegacyRow>& batch,const std::function<bool(const Changes&)>& commit){
        std::vector<const LegacyRow*> done;
        Changes changes;
        const auto append=[&](const fs::path& before,const fs::path& after){
            if(changes.size()>=16384)return false;
            changes.emplace(before.u8string(),after.u8string());return true;
        };
        try{
            for(const auto& row:batch){
                if(!append(row.from,row.to))return false;
                if(!Directory(row.from))continue;
                std::error_code ec;
                for(fs::recursive_directory_iterator it(row.from,ec),end;!ec&&it!=end;it.increment(ec)){
                    const auto path=it->path();
                    const auto attr=GetFileAttributesW(path.c_str());
                    if(attr==INVALID_FILE_ATTRIBUTES)return false;
                    if(attr&FILE_ATTRIBUTE_REPARSE_POINT){it.disable_recursion_pending();continue;}
                    const auto relative=path.lexically_relative(row.from);
                    if(relative.empty()||relative.has_root_path()||!append(path,row.to/relative))return false;
                }
                if(ec)return false;
            }
            done.reserve(batch.size());
            for(const auto& row:batch){
                if(!Ensure(row.to.parent_path())||!SafeDirectoryChain(row.from.parent_path())||
                   !Missing(row.to)||Identity(row.from)!=row.receipt.id||
                   (row.recorded&&!Receipt(row.receipt,true))||
                   !MoveFileExW(row.from.c_str(),row.to.c_str(),MOVEFILE_WRITE_THROUGH))break;
                done.push_back(&row);
            }
            if(done.size()==batch.size()&&commit(changes)){ try{
                // Only prune former containers emptied by this transaction; never delete a payload or a nonempty group.
                const auto prune=[](const fs::path& dir){
                    if(!Structural(dir)||!SafeDirectoryChain(dir))return;
                    std::error_code ec;
                    const auto marker=dir/StructureMarker;
                    for(fs::directory_iterator it(dir,ec),end;!ec&&it!=end;it.increment(ec))
                        if(!Same(it->path(),marker))return;
                    if(!ec&&RemoveDirectoryW(marker.c_str())&&!RemoveDirectoryW(dir.c_str())){
                        if(CreateDirectoryW(marker.c_str(),nullptr))SetFileAttributesW(marker.c_str(),FILE_ATTRIBUTE_HIDDEN);
                    }
                };
                for(const auto* row:done){
                    const auto dir=row->from.parent_path();
                    if(Same(dir.parent_path(),base)){
                        if(SafeDirectoryChain(dir))RemoveDirectoryW(dir.c_str());
                    }else{
                        prune(dir);prune(dir.parent_path());
                    }
                }
                }catch(...){} // pruning is optional after reference commit
                return true;
            }
        }catch(...){}
        for(auto it=done.rbegin();it!=done.rend();++it){
            const auto& row=**it;
            if(Identity(row.to)==row.receipt.id&&Missing(row.from)&&SafeDirectoryChain(row.from.parent_path()))
                MoveFileExW(row.to.c_str(),row.from.c_str(),MOVEFILE_WRITE_THROUGH);
        }
        return false;
    }
    bool AskPublic(HWND hwnd,bool restore){
        std::wstring names;
        for(const auto& row:rows)if(Public(row.original))names+=row.original.filename().wstring()+L"\n";
        if(names.empty())return true;
        const auto prompt=std::wstring(restore?L"也要将以下快捷方式还原到公共桌面吗？":L"也要移走以下公共桌面快捷方式吗？")+
            L"\n此操作影响本机所有 Windows 用户。选择「否」只处理个人项目。\n\n"+names;
        auto answer=MessageBoxW(hwnd,prompt.c_str(),L"阿虞桌面 · 公共快捷方式",MB_YESNOCANCEL|MB_DEFBUTTON2|MB_ICONWARNING);
        if(answer==IDYES)return true;
        if(answer!=IDNO)return false;
        rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const Row& row){
            if(!Public(row.original))return false;
            NoteSkipped(restore?row.stored:row.original,L"用户选择不移动公共桌面项目");return true;
        }),rows.end());
        return true;
    }
    bool Confirm(HWND hwnd,bool restore)const{
        const std::wstring action=restore?L"还原到桌面":L"整理到分类文件夹";
        for(size_t offset=0;offset<rows.size();offset+=10){
            const auto last=(std::min)(rows.size(),offset+10);
            std::wstring msg=action+L"  ·  "+std::to_wstring(offset+1)+L"–"+std::to_wstring(last)+L" / "+std::to_wstring(rows.size())+
                L"\n"+base.wstring()+L"\n\n";
            for(auto i=offset;i<last;++i){
                const auto& p=rows[i].stored;msg+=std::wstring(Public(rows[i].original)?L"公共 · 【":L"【")+p.parent_path().filename().wstring()+L"】"+p.filename().wstring()+L"\n";
            }
            msg+=L"\n仅移动所列项目。文件夹包含其内容，快捷方式只移动链接。\n路径变化可能使其他程序的引用失效。同名项目会跳过。";
            msg+=last==rows.size()?L"\n\n确定移动以上各页的项目？":L"\n\n确定查看下一页，最后确认前不会移动任何项目。";
            if(MessageBoxW(hwnd,msg.c_str(),L"阿虞桌面 · 移动预览",MB_OKCANCEL|MB_DEFBUTTON2|MB_ICONINFORMATION)!=IDOK)return false;
        }
        return true;
    }
};
inline bool Replace(std::string& value,const Changes& changes){
    for(const auto& pair:changes)if(OrganizerPathKey(pair.first)==OrganizerPathKey(value)){
        value=pair.second;return true;
    }
    return false;
}
// Allocate an unused name without overwriting a destination. If the original
// filename already has the Windows-style suffix, continue its numbering.
inline fs::path AutomaticDestination(const fs::path& ideal,bool folder){
    if(Missing(ideal))return ideal;
    const auto extension=folder?std::wstring{}:ideal.extension().wstring();
    auto stem=folder?ideal.filename().wstring():ideal.stem().wstring();
    unsigned start=2;
    const auto at=stem.rfind(L" (");
    if(at!=std::wstring::npos&&stem.back()==L')'&&at+2<stem.size()-1){
        unsigned number=0;bool valid=true;
        for(std::size_t i=at+2;i<stem.size()-1;++i){
            if(stem[i]<L'0'||stem[i]>L'9'||number>9999999){valid=false;break;}
            number=number*10+static_cast<unsigned>(stem[i]-L'0');
        }
        if(valid&&number>=2&&number<99999999){start=number+1;stem.resize(at);}
    }
    for(unsigned increment=0;increment<1000;++increment){
        const auto name=stem+L" ("+std::to_wstring(start+increment)+L")"+extension;
        if(name.size()>255)return {};
        const auto candidate=ideal.parent_path()/name;
        if(Missing(candidate))return candidate;
    }
    return {};
}
// A background automatic transfer is limited to the user's own desktop,
 // never the shared desktop or arbitrary external folders. Use the very same
 // guarded move and restore receipt used by the manual basket operation.
inline bool AutomaticMove(const Plan& plan,const Row& row){
    if(!Same(row.original.parent_path(),plan.desk)||plan.Public(row.original)||
       row.id.empty()||!Missing(row.stored)||Identity(row.original)!=row.id)return false;
    const auto check=CreateFileW(row.original.c_str(),FILE_READ_ATTRIBUTES,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(check==INVALID_HANDLE_VALUE)return false;
    CloseHandle(check);
    // The receipt is keyed to the numbered stored name; normal restore returns
    // that name to the desktop. The opt-in permits different names only for
    // this private desktop transfer and its rollback.
    return plan.Move(row,false,true);
}
// Moving files with native filesystem APIs does not always invalidate the
// Explorer desktop icon immediately. Publish the committed change to the
// shell, without restarting Explorer or touching the desktop layer.
struct PidlDeleter {void operator()(void* value)const noexcept{CoTaskMemFree(value);}};
using ShellItemId=std::unique_ptr<void,PidlDeleter>;
inline ShellItemId CaptureShellItem(const fs::path& path){
    // Resolve the original item while it still exists. The shell may not be
    // able to resolve its filesystem path after a native cross-volume move.
    PIDLIST_ABSOLUTE pidl=nullptr;
    if(FAILED(SHParseDisplayName(path.c_str(),nullptr,&pidl,0,nullptr))){
        CoTaskMemFree(pidl);pidl=nullptr;
    }
    return ShellItemId(pidl);
}
inline void NotifyAutomaticMove(const Row& row,const void* originalId){
    if(Identity(row.stored).empty())return;
    constexpr UINT flags=SHCNF_PATHW|SHCNF_FLUSHNOWAIT;
    if(Missing(row.original)){
        const bool folder=Directory(row.stored);
        const auto removed=folder?SHCNE_RMDIR:SHCNE_DELETE;
        if(originalId)SHChangeNotify(removed,SHCNF_IDLIST|SHCNF_FLUSHNOWAIT,originalId,nullptr);
        else SHChangeNotify(removed,flags,row.original.c_str(),nullptr);
        SHChangeNotify(folder?SHCNE_MKDIR:SHCNE_CREATE,flags,row.stored.c_str(),nullptr);
    }
    // Reconcile only the two affected directories. The desktop parent is
    // guaranteed to exist even if Explorer cannot resolve the old item's PIDL.
    const auto oldParent=row.original.parent_path(),newParent=row.stored.parent_path();
    if(Directory(oldParent))SHChangeNotify(SHCNE_UPDATEDIR,flags,oldParent.c_str(),nullptr);
    if(!Same(oldParent,newParent)&&Directory(newParent))
        SHChangeNotify(SHCNE_UPDATEDIR,flags,newParent.c_str(),nullptr);
}
using Commit=std::function<bool(const std::vector<std::string>&,const Changes&)>;
inline bool NeedsShortcutDestination(const Plan& plan,const std::vector<std::string>& paths){
    return std::any_of(paths.begin(),paths.end(),[&](const auto& value){
        const auto p=fs::u8path(value);
        return Link(p)&&!IsManagedShellLocationShortcut(value)&&!AtOrBelow(p,plan.base);
    });
}
inline bool NeedsBasketDestination(const Plan& plan,const std::vector<std::string>& paths){
    return std::any_of(paths.begin(),paths.end(),[&](const auto& value){
        const auto normalized=organizer::NormalizeLocalPath(value);if(!normalized)return false;
        const auto p=fs::u8path(*normalized);
        return !AtOrBelow(p,plan.base)&&!IsManagedShellLocationShortcut(*normalized)&&
            (!Directory(p)||Same(p.parent_path(),plan.desk));
    });
}
inline bool ImportBasket(Plan& plan,const std::vector<std::string>& paths,const Commit& commit,
                         const std::function<fs::path(const organizer::Item&)>& destination={}){
    struct Transfer{Row row;bool copy;std::wstring storedIdentity;};
    if(!plan.Safe())return false;
    std::vector<std::string> catalog;
    if(Recognized(plan.base)&&!plan.Catalog(catalog))return false;
    std::vector<Transfer> batch;std::set<std::string> reserved;
    auto next=paths;Changes changes;
    for(auto& value:next){
        const auto normalized=organizer::NormalizeLocalPath(value);if(!normalized)return false;
        value=*normalized;const auto p=fs::u8path(value);
        const bool folder=Directory(p);
        if(AtOrBelow(p,plan.base)||(folder&&!Same(p.parent_path(),plan.desk))||IsManagedShellLocationShortcut(value))continue;
        if(!SafeDirectoryChain(p.parent_path()))return false;
        const auto id=Identity(p);if(id.empty())return false;
        organizer::Item item;item.path=value;item.name=p.stem().u8string();
        item.kind=folder?organizer::ItemKind::Folder:Link(p)?organizer::ItemKind::Shortcut:organizer::ItemKind::File;
        auto target=(destination?destination(item):plan.DefaultDestination(OrganizerCategories{}.Kind(item)))/p.filename();
        bool existing=false;
        if(Link(p))for(const auto& archived:catalog){
            const auto q=fs::u8path(archived);
            if(Same(q.filename(),p.filename())&&EquivalentShortcut(p,q)){target=q;existing=true;break;}
        }
        const auto key=OrganizerPathKey(target.u8string());
        if(!existing&&(!Missing(target)||!reserved.insert(key).second))return false;
        if(!existing){
            const bool move=Same(p.parent_path(),plan.desk);
            batch.push_back({{p,target,id},!move,{}});
        }
        changes.emplace(value,target.u8string());value=target.u8string();
    }
    std::size_t complete=0;
    try{
        for(auto& part:batch){
            const auto& row=part.row;
            const bool okay=part.copy?plan.Ensure(row.stored.parent_path())&&
                Identity(row.original)==row.id&&CopyFileW(row.original.c_str(),row.stored.c_str(),TRUE)!=FALSE:plan.Move(row,false);
            if(!okay)break;
            ++complete;part.storedIdentity=Identity(row.stored);
        }
        if(complete==batch.size()&&commit(next,changes))return true;
    }catch(...){}
    while(complete){
        const auto& part=batch[--complete];const auto& row=part.row;
        if(part.copy){
            if(!part.storedIdentity.empty()&&Identity(row.stored)==part.storedIdentity)DeleteFileW(row.stored.c_str());
        }else plan.Move(row,true);
    }
    return false;
}
// Dragging in a shortcut transfers the link. Targets and ordinary files are references only.
inline bool Import(Plan& plan,HWND owner,const std::vector<std::string>& paths,const Commit& commit){
    std::vector<Row> batch;
    std::set<std::string> reserved;
    std::vector<std::string> next=paths;
    Changes changes;
    bool hasPublic=false;
    for(auto& value:next){
        const auto p=fs::u8path(value);
        if(!Link(p)||IsManagedShellLocationShortcut(value)||AtOrBelow(p,plan.base))continue;
        if(!p.is_absolute()||p!=p.lexically_normal()||p.filename().empty()||GetDriveTypeW(p.root_path().c_str())!=DRIVE_FIXED||
            !plan.Safe()||!Directory(p.parent_path()))return false;
        const auto id=Identity(p);if(id.empty()||Directory(p))return false;
        const bool shared=plan.Public(p);
        hasPublic|=shared;
        fs::path target=plan.base/L"启动台"/p.filename();
        if(shared||Same(p.parent_path(),plan.desk)){
            organizer::Item item;item.path=value;item.name=p.stem().u8string();
            target=plan.base/groups[OrganizerCategories{}.Kind(item)]/p.filename();
        }
        if(!Missing(target)||!reserved.insert(OrganizerPathKey(target.u8string())).second)return false;
        batch.push_back({p,target,id});changes.emplace(value,target.u8string());value=target.u8string();
    }
    if(hasPublic&&MessageBoxW(owner,L"移走公共桌面的快捷方式会影响所有 Windows 用户。确定继续？",L"阿虞桌面",MB_OKCANCEL|MB_ICONWARNING|MB_DEFBUTTON2)!=IDOK)return false;
    size_t count=0;
    auto transfer=[&](const Row& row,bool reverse){
        if(row.stored.parent_path().filename()!=L"启动台")return plan.Move(row,reverse);
        if(!plan.Ensure(row.stored.parent_path())||!Directory(row.original.parent_path()))return false;
        const auto& from=reverse?row.stored:row.original;
        const auto& to=reverse?row.original:row.stored;
        return Missing(to)&&Identity(from)==row.id&&MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_WRITE_THROUGH|MOVEFILE_COPY_ALLOWED)&&Missing(from);
    };
    try{
        for(auto& row:batch){
            if(!transfer(row,false))break;
            ++count;
            if(row.stored.parent_path().filename()==L"启动台")row.id=Identity(row.stored);
        }
        if(count==batch.size()&&commit(next,changes))return true;
    }catch(...){}
    while(count){
        try{if(!transfer(batch[--count],true))MessageBoxW(owner,L"回退时发生冲突，请检查原位置和收纳目录。",L"阿虞桌面",MB_ICONWARNING);}
        catch(...){}
    }
    return false;
}
}
