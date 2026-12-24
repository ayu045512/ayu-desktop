#pragma once
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace lume::platform::windows::archive {
inline std::wstring Identity(const std::filesystem::path&);
namespace tree {
namespace fs=std::filesystem;
struct File{
    HANDLE handle=INVALID_HANDLE_VALUE;
    explicit File(HANDLE value):handle(value){}
    ~File(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
    File(const File&)=delete;File& operator=(const File&)=delete;
};
struct Node {
    fs::path relative;
    BY_HANDLE_FILE_INFORMATION info{};
    bool Directory()const{return (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;}
};
inline bool Info(HANDLE handle,BY_HANDLE_FILE_INFORMATION& data){
    return handle!=INVALID_HANDLE_VALUE&&GetFileInformationByHandle(handle,&data)&&
        !(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);
}
inline bool ReadInfo(const fs::path& path,BY_HANDLE_FILE_INFORMATION& data){
    const File item(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    return Info(item.handle,data);
}
inline bool SameIdentity(const BY_HANDLE_FILE_INFORMATION& a,const BY_HANDLE_FILE_INFORMATION& b){
    return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&a.nFileIndexHigh==b.nFileIndexHigh&&
        a.nFileIndexLow==b.nFileIndexLow&&CompareFileTime(&a.ftCreationTime,&b.ftCreationTime)==0;
}
inline bool Unchanged(const BY_HANDLE_FILE_INFORMATION& a,const BY_HANDLE_FILE_INFORMATION& b){
    return SameIdentity(a,b)&&a.nFileSizeHigh==b.nFileSizeHigh&&a.nFileSizeLow==b.nFileSizeLow&&
        a.dwFileAttributes==b.dwFileAttributes&&CompareFileTime(&a.ftLastWriteTime,&b.ftLastWriteTime)==0;
}
inline bool Vacant(const fs::path& path){
    if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES)return false;
    const auto error=GetLastError();return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND;
}
inline bool HasNoDirectoryStreams(const fs::path& directory){
    WIN32_FIND_STREAM_DATA stream{};
    const auto handle=FindFirstStreamW(directory.c_str(),FindStreamInfoStandard,&stream,0);
    if(handle==INVALID_HANDLE_VALUE){
        const auto error=GetLastError();
        return error==ERROR_HANDLE_EOF||error==ERROR_INVALID_FUNCTION||error==ERROR_NOT_SUPPORTED||error==ERROR_INVALID_PARAMETER;
    }
    bool onlyDefault=true;
    do{if(wcscmp(stream.cStreamName,L"::$DATA")){onlyDefault=false;break;}}while(FindNextStreamW(handle,&stream));
    const auto error=GetLastError();FindClose(handle);return onlyDefault&&error==ERROR_HANDLE_EOF;
}
inline bool Scan(const fs::path& root,std::vector<Node>& nodes){
    BY_HANDLE_FILE_INFORMATION base{};
    if(!ReadInfo(root,base)||!(base.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||!HasNoDirectoryStreams(root))return false;
    nodes.push_back({{},base});
    std::error_code error;
    for(fs::recursive_directory_iterator it(root,error),end;!error&&it!=end;it.increment(error)){
        if(nodes.size()>=100000||it.depth()>128)return false;
        const auto& at=it->path();const auto relative=at.lexically_relative(root);
        BY_HANDLE_FILE_INFORMATION data{};
        if(relative.empty()||relative.is_absolute()||!ReadInfo(at,data)||
           ((data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!HasNoDirectoryStreams(at)))return false;
        nodes.push_back({relative,data});
    }
    if(error)return false;
    std::sort(nodes.begin(),nodes.end(),[](const auto& a,const auto& b){return a.relative.native()<b.relative.native();});
    return true;
}
inline fs::path Stage(const fs::path& parent,bool recovery=false){
    // A new container is created exclusively. Its child can be renamed without
    // overwriting anything, and a partial copy is never published by name.
    GUID guid{};wchar_t serial[40]{};
    if(FAILED(CoCreateGuid(&guid))||!StringFromGUID2(guid,serial,40))return {};
    const auto result=parent/(std::wstring(recovery?L"AyuArchiveRecovery-":L".ayu-transfer-")+serial);
    if(!CreateDirectoryW(result.c_str(),nullptr))return {};
    if(!recovery)SetFileAttributesW(result.c_str(),FILE_ATTRIBUTE_HIDDEN);
    return result;
}
inline bool ConsistentStreams(const fs::path& first,const fs::path& second){
    // CopyFileW preserves alternate streams when the destination supports
    // them. Reject the transaction if any named stream wasn't preserved.
    const auto enumerate=[](const fs::path& path,std::vector<std::pair<std::wstring,LONGLONG>>& out){
        WIN32_FIND_STREAM_DATA stream{};
        const auto handle=FindFirstStreamW(path.c_str(),FindStreamInfoStandard,&stream,0);
        if(handle==INVALID_HANDLE_VALUE){
            const auto error=GetLastError();
            return error==ERROR_HANDLE_EOF||error==ERROR_INVALID_FUNCTION||error==ERROR_NOT_SUPPORTED||error==ERROR_INVALID_PARAMETER;
        }
        do{if(wcscmp(stream.cStreamName,L"::$DATA"))out.emplace_back(stream.cStreamName,stream.StreamSize.QuadPart);}
        while(FindNextStreamW(handle,&stream));
        const auto error=GetLastError();FindClose(handle);
        std::sort(out.begin(),out.end());return error==ERROR_HANDLE_EOF;
    };
    std::vector<std::pair<std::wstring,LONGLONG>> a,b;
    if(!enumerate(first,a)||!enumerate(second,b)||a!=b)return false;
    // Named streams are not consumed by the normal ReadFile comparison. A
    // nonempty stream is checked separately instead of silently discarding it.
    for(const auto& stream:a){
        if(stream.second<0)return false;
        const auto left=fs::path(first.wstring()+stream.first),right=fs::path(second.wstring()+stream.first);
        const File one(CreateFileW(left.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));
        const File two(CreateFileW(right.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));
        if(one.handle==INVALID_HANDLE_VALUE||two.handle==INVALID_HANDLE_VALUE)return false;
        std::array<char,32768> bytesA{},bytesB{};
        for(;;){
            DWORD gotA=0,gotB=0;
            if(!ReadFile(one.handle,bytesA.data(),static_cast<DWORD>(bytesA.size()),&gotA,nullptr)||
               !ReadFile(two.handle,bytesB.data(),static_cast<DWORD>(bytesB.size()),&gotB,nullptr)||
               gotA!=gotB||!std::equal(bytesA.begin(),bytesA.begin()+gotA,bytesB.begin()))return false;
            if(!gotA)break;
        }
    }
    return true;
}
inline bool EqualFiles(const fs::path& source,const fs::path& target,const Node& expected,bool dispose=false){
    const File in(CreateFileW(source.c_str(),GENERIC_READ|(dispose?DELETE:0),FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    const File out(CreateFileW(target.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    BY_HANDLE_FILE_INFORMATION a{},b{};
    if(!Info(in.handle,a)||!Info(out.handle,b)||!Unchanged(a,expected.info)||
       a.nFileSizeHigh!=b.nFileSizeHigh||a.nFileSizeLow!=b.nFileSizeLow||
       !ConsistentStreams(source,target))return false;
    std::array<char,65536> bytesA{},bytesB{};
    for(;;){
        DWORD gotA=0,gotB=0;
        if(!ReadFile(in.handle,bytesA.data(),static_cast<DWORD>(bytesA.size()),&gotA,nullptr)||
           !ReadFile(out.handle,bytesB.data(),static_cast<DWORD>(bytesB.size()),&gotB,nullptr)||
           gotA!=gotB||!std::equal(bytesA.begin(),bytesA.begin()+gotA,bytesB.begin()))return false;
        if(!gotA)break;
    }
    if(!dispose)return true;
    if(a.dwFileAttributes&FILE_ATTRIBUTE_READONLY){
#ifdef FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE
        FILE_DISPOSITION_INFO_EX release{FILE_DISPOSITION_FLAG_DELETE|FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE};
        return SetFileInformationByHandle(in.handle,FileDispositionInfoEx,&release,sizeof(release))!=FALSE;
#else
        return false;
#endif
    }
    FILE_DISPOSITION_INFO release{TRUE};
    return SetFileInformationByHandle(in.handle,FileDispositionInfo,&release,sizeof(release))!=FALSE;
}
inline bool MakeDirectoryMetadata(const fs::path& destination,const BY_HANDLE_FILE_INFORMATION& data){
    const File dir(CreateFileW(destination.c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(dir.handle==INVALID_HANDLE_VALUE||!SetFileTime(dir.handle,&data.ftCreationTime,&data.ftLastAccessTime,&data.ftLastWriteTime))return false;
    constexpr DWORD kept=FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_ARCHIVE|FILE_ATTRIBUTE_NOT_CONTENT_INDEXED;
    const auto flags=data.dwFileAttributes&kept;
    return SetFileAttributesW(destination.c_str(),flags?flags:FILE_ATTRIBUTE_NORMAL)!=FALSE;
}
inline void EraseOwnedCopy(const fs::path& root,const std::vector<Node>& created){
    for(auto it=created.rbegin();it!=created.rend();++it){
        const auto path=it->relative.empty()?root:root/it->relative;
        // Never traverse a replacement parent, even in a private stage.
        auto parent=path.parent_path();bool safe=true;
        while(parent!=root.parent_path()){
            BY_HANDLE_FILE_INFORMATION folder{};
            if(!ReadInfo(parent,folder)||!(folder.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)){safe=false;break;}
            parent=parent.parent_path();
        }
        BY_HANDLE_FILE_INFORMATION actual{};
        if(!safe||!ReadInfo(path,actual)||!SameIdentity(actual,it->info))continue;
        if(it->Directory())RemoveDirectoryW(path.c_str());
        else{
            if(actual.dwFileAttributes&FILE_ATTRIBUTE_READONLY)SetFileAttributesW(path.c_str(),actual.dwFileAttributes&~FILE_ATTRIBUTE_READONLY);
            DeleteFileW(path.c_str());
        }
    }
}
inline bool PrepareCopy(const fs::path& original,const fs::path& temporary,std::vector<Node>& source,std::vector<Node>& copied){
    if(!Scan(original,source))return false;
    for(const auto& item:source){
        const auto from=item.relative.empty()?original:original/item.relative;
        const auto to=item.relative.empty()?temporary:temporary/item.relative;
        const auto okay=item.Directory()?CreateDirectoryW(to.c_str(),nullptr):CopyFileW(from.c_str(),to.c_str(),TRUE);
        if(!okay)return false;
        BY_HANDLE_FILE_INFORMATION actual{};
        if(!ReadInfo(to,actual))return false;
        copied.push_back({item.relative,actual});
        if(!item.Directory()&&!EqualFiles(from,to,item))return false;
    }
    for(auto it=source.rbegin();it!=source.rend();++it)if(it->Directory()){
        const auto to=it->relative.empty()?temporary:temporary/it->relative;
        // Directory metadata changes its creation time, which is part of our
        // identity; update the trusted record immediately after changing it.
        const auto metadata=MakeDirectoryMetadata(to,it->info);
        const auto index=static_cast<std::size_t>((it.base()-source.begin())-1);
        if(!ReadInfo(to,copied[index].info)||!metadata)return false;
    }
    std::vector<Node> again;
    if(!Scan(original,again)||again.size()!=source.size())return false;
    for(std::size_t i=0;i<source.size();++i)
        if(again[i].relative!=source[i].relative||!Unchanged(again[i].info,source[i].info))return false;
    return true;
}
inline bool HoldsTree(const fs::path& destination,const std::vector<Node>& expected){
    std::vector<Node> found;
    if(!Scan(destination,found)||found.size()!=expected.size())return false;
    for(std::size_t i=0;i<found.size();++i)
        if(found[i].relative!=expected[i].relative||!SameIdentity(found[i].info,expected[i].info)||
           (!found[i].Directory()&&!Unchanged(found[i].info,expected[i].info)))return false;
    return true;
}
inline void CleanCommittedSource(const fs::path& source,const fs::path& destination,const std::vector<Node>& nodes){
    for(auto it=nodes.rbegin();it!=nodes.rend();++it){
        const auto from=it->relative.empty()?source:source/it->relative;
        const auto to=it->relative.empty()?destination:destination/it->relative;
        if(it->Directory()){
            BY_HANDLE_FILE_INFORMATION current{};
            if(ReadInfo(from,current)&&SameIdentity(current,it->info))RemoveDirectoryW(from.c_str());
        }else{
            // If something changed after commit, leave it in the stage. No
            // files added/replaced by another process are ever removed.
            EqualFiles(from,to,*it,true);
        }
    }
}
}
inline bool MoveDirectoryAcrossVolumes(const std::filesystem::path& from,const std::filesystem::path& to,
    std::wstring& identity,const std::function<bool(const std::wstring&)>& registerDestination){
    using namespace tree;
    if(identity.empty()||Identity(from)!=identity||!Vacant(to))return false;
    const auto sourceStage=Stage(from.parent_path(),true);if(sourceStage.empty())return false;
    const auto targetStage=Stage(to.parent_path());
    if(targetStage.empty()){RemoveDirectoryW(sourceStage.c_str());return false;}
    const auto source=sourceStage/from.filename(),temporary=targetStage/L"data";
    std::vector<Node> original,copied;
    bool staged=false,published=false,committed=false;
    try{
        staged=Identity(from)==identity&&Vacant(source)&&MoveFileExW(from.c_str(),source.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE;
        if(staged&&Identity(source)==identity&&PrepareCopy(source,temporary,original,copied)&&
           Vacant(to)&&MoveFileExW(temporary.c_str(),to.c_str(),MOVEFILE_WRITE_THROUGH)){
            published=true;
            auto result=Identity(to);
            if(!result.empty()&&HoldsTree(to,copied)&&registerDestination(result)){
                identity=std::move(result);committed=true;
            }
        }
    }catch(...){}
    if(committed){
        try{CleanCommittedSource(source,to,original);}catch(...){}
    }else{
        // A published copy is removed only if it is still our exact tree;
        // an unrelated/replaced destination is never touched.
        try{if(!published||HoldsTree(to,copied))EraseOwnedCopy(published?to:temporary,copied);}catch(...){}
    }
    const bool residual=staged&&!Vacant(source);
    if(residual&&Vacant(from))MoveFileExW(source.c_str(),from.c_str(),MOVEFILE_WRITE_THROUGH);
    const bool recoverableStage=staged&&!Vacant(source);
    RemoveDirectoryW(sourceStage.c_str());RemoveDirectoryW(targetStage.c_str());
    if((committed&&residual)||recoverableStage){
        // A verified archive can safely coexist with source remnants. Never
        // roll it back here: some original files may already have been released.
        // Return failure rather than claiming the whole source was removed.
        OutputDebugStringW((L"Ayu archive partial move; recoverable source: "+
            (recoverableStage?source:from).wstring()+L"; destination: "+to.wstring()+L"\n").c_str());
        SetLastError(ERROR_PARTIAL_COPY);return false;
    }
    return committed;
}
}
