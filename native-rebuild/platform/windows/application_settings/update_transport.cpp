#include "platform/windows/application_settings/application_settings_ports.h"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>
#include <filesystem>
#include <fstream>
#include <vector>

namespace lume::platform::windows {
namespace {
using namespace application_settings;
using Clock = std::chrono::steady_clock;
constexpr DWORD MaxBytes = 1048576;
struct InternetHandle {
    HINTERNET value = nullptr;
    explicit InternetHandle(HINTERNET handle) : value(handle) {}
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;
};
// Close cancels in-flight I/O; HANDLE_CLOSING is the lifetime fence for callbacks.
class Request final {
public:
    explicit Request(HINTERNET handle) : handle_(handle) {}
    ~Request() {
        if (!handle_) return;
        WinHttpCloseHandle(handle_);
        if (attached_) {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [&] { return closed_; });
        }
    }
    bool Attach() {
        auto context = reinterpret_cast<DWORD_PTR>(this);
        if (!handle_ || !WinHttpSetOption(handle_, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context))) return false;
        attached_ = WinHttpSetStatusCallback(handle_, Callback, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
            WINHTTP_CALLBACK_FLAG_HANDLES, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
        return attached_;
    }
    void Begin() {
        std::lock_guard<std::mutex> lock(mutex_);
        completed_ = bytes_ = error_ = 0;
    }
    bool Await(BOOL started, DWORD event, const Cancellation& cancellation, Clock::time_point deadline) {
        const auto error = started ? ERROR_SUCCESS : GetLastError();
        std::unique_lock<std::mutex> lock(mutex_);
        if (error != ERROR_SUCCESS && error != ERROR_IO_PENDING) { error_ = error; return false; }
        for (;;) {
            if (cancellation.cancelled || Clock::now() >= deadline || error_ || closed_) return false;
            if (completed_ == event) return true;
            condition_.wait_until(lock, std::min(deadline, Clock::now() + std::chrono::milliseconds(20)));
        }
    }
    DWORD Bytes() { std::lock_guard<std::mutex> lock(mutex_); return bytes_; }
    std::string Error(const Cancellation& cancellation, Clock::time_point deadline) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cancellation.cancelled) return "update-cancelled";
        if (Clock::now() >= deadline || error_ == ERROR_WINHTTP_TIMEOUT) return "update-timeout";
        if (error_ == ERROR_WINHTTP_SECURE_FAILURE) return "update-tls";
        if (error_ == ERROR_WINHTTP_CANNOT_CONNECT || error_ == ERROR_WINHTTP_NAME_NOT_RESOLVED ||
            error_ == ERROR_WINHTTP_CONNECTION_ERROR) return "update-offline";
        return "update-network";
    }
    HINTERNET Get() const { return handle_; }
    std::array<char, 65536> buffer{};
private:
    static void CALLBACK Callback(HINTERNET, DWORD_PTR context, DWORD status, void* info, DWORD length) {
        if (!context) return;
        auto& self = *reinterpret_cast<Request*>(context);
        std::lock_guard<std::mutex> lock(self.mutex_);
        if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) self.closed_ = true;
        else if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) {
            self.error_ = info && length == sizeof(WINHTTP_ASYNC_RESULT)
                ? static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError : ERROR_WINHTTP_INTERNAL_ERROR;
        } else if (status == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE ||
                   status == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE ||
                   status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) {
            self.completed_ = status;
            self.bytes_ = length;
        }
        self.condition_.notify_all();
    }
    HINTERNET handle_ = nullptr;
    bool attached_ = false, closed_ = false;
    DWORD completed_ = 0, bytes_ = 0, error_ = 0;
    std::mutex mutex_;
    std::condition_variable condition_;
};
class UpdateTransport final : public IUpdateTransport {
public:
    explicit UpdateTransport(bool verification) : verification_(verification) {}
    ManifestResponse Fetch(const Cancellation& cancellation) override {
        if (cancellation.cancelled) return {{}, "update-cancelled"};
        if (verification_) return {{}, "update-verification"};
        try {
            const auto deadline = Clock::now() + std::chrono::seconds(15);
            InternetHandle session(WinHttpOpen(L"AyuDesktop/1.0.2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC));
            if (!session.value || !WinHttpSetTimeouts(session.value, 5000, 5000, 5000, 5000))
                return {{}, "update-network"};
            // No caller-supplied URLs and no redirects, even to other official hosts.
            InternetHandle connection(WinHttpConnect(session.value, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
            if (!connection.value) return {{}, "update-network"};
            Request request(WinHttpOpenRequest(connection.value, L"GET", L"/repos/ayu045512/ayu-desktop/releases?per_page=10", nullptr,
                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
            if (!request.Attach()) return {{}, "update-network"};
            DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
            DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
            DWORD autologon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
            if (!WinHttpSetOption(request.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)) ||
                !WinHttpSetOption(request.Get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
                !WinHttpSetOption(request.Get(), WINHTTP_OPTION_AUTOLOGON_POLICY, &autologon, sizeof(autologon)))
                return {{}, "update-network"};
            if (cancellation.cancelled) return {{}, "update-cancelled"};
            request.Begin();
            if (!request.Await(WinHttpSendRequest(request.Get(), L"Accept: application/json\r\nAccept-Encoding: identity\r\nCache-Control: no-cache\r\n",
                static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, reinterpret_cast<DWORD_PTR>(&request)),
                WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE, cancellation, deadline))
                return {{}, request.Error(cancellation, deadline)};
            request.Begin();
            if (!request.Await(WinHttpReceiveResponse(request.Get(), nullptr),
                WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE, cancellation, deadline))
                return {{}, request.Error(cancellation, deadline)};
            DWORD status = 0, size = sizeof(status);
            if (!WinHttpQueryHeaders(request.Get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
                return {{}, "update-response"};
            if (status >= 300 && status < 400) return {{}, "update-redirect"};
            if (status != 200) return {{}, "update-http"};
            DWORD expected = 0;
            size = sizeof(expected);
            const bool hasLength = WinHttpQueryHeaders(request.Get(), WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &expected, &size, WINHTTP_NO_HEADER_INDEX);
            if (hasLength && expected > MaxBytes) return {{}, "update-too-large"};
            std::string body;
            for (;;) {
                request.Begin();
                if (!request.Await(WinHttpReadData(request.Get(), request.buffer.data(),
                    static_cast<DWORD>(request.buffer.size()), nullptr), WINHTTP_CALLBACK_STATUS_READ_COMPLETE,
                    cancellation, deadline)) return {{}, request.Error(cancellation, deadline)};
                const auto bytes = request.Bytes();
                if (!bytes) break;
                if (bytes > request.buffer.size() || bytes > MaxBytes - body.size()) return {{}, "update-too-large"};
                body.append(request.buffer.data(), bytes);
            }
            if (cancellation.cancelled) return {{}, "update-cancelled"};
            if (hasLength && expected != body.size()) return {{}, "update-response"};
            return {std::move(body), {}};
        } catch (...) { return {{}, "update-network"}; }
    }
private:
    bool verification_ = false;
};

class Sha256 {
    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<unsigned char> storage_;
public:
    Sha256() {
        DWORD length = 0, count = 0;
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptGetProperty(algorithm_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&length), sizeof(length), &count, 0) < 0) return;
        storage_.resize(length);
        if (BCryptCreateHash(algorithm_, &hash_, storage_.data(), length, nullptr, 0, 0) < 0) hash_ = nullptr;
    }
    ~Sha256() { if (hash_) BCryptDestroyHash(hash_); if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_, 0); }
    bool Add(const void* data, DWORD size) {
        return hash_ && BCryptHashData(hash_, reinterpret_cast<PUCHAR>(const_cast<void*>(data)), size, 0) >= 0;
    }
    std::string Finish() {
        std::array<unsigned char, 32> hash{};
        if (!hash_ || BCryptFinishHash(hash_, hash.data(), static_cast<ULONG>(hash.size()), 0) < 0) return {};
        const char hex[] = "0123456789abcdef";
        std::string text;
        for (const auto value : hash) { text += hex[value >> 4]; text += hex[value & 15]; }
        return text;
    }
};
struct NativeFile {
    HANDLE value = INVALID_HANDLE_VALUE;
    ~NativeFile() { Close(); }
    void Close() { if (value != INVALID_HANDLE_VALUE) { CloseHandle(value); value = INVALID_HANDLE_VALUE; } }
};
bool CheckFile(HANDLE file, const ManifestResult& release) {
    LARGE_INTEGER length{}, start{};BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(file,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
    if (!GetFileSizeEx(file, &length) || static_cast<std::uint64_t>(length.QuadPart) != release.installer.size ||
        !SetFilePointerEx(file, start, nullptr, FILE_BEGIN)) return false;
    Sha256 hash;
    std::array<char, 65536> buffer{};
    DWORD count = 0;
    for (;;) {
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr)) return false;
        if (!count) break;
        if (!hash.Add(buffer.data(), count)) return false;
    }
    auto expected = release.installer.sha256;
    std::transform(expected.begin(), expected.end(), expected.begin(), [](unsigned char c) {
        return static_cast<char>(c >= 'A' && c <= 'F' ? c + ('a' - 'A') : c);
    });
    const auto actual = hash.Finish();
    return actual.size() == 64 && actual == expected;
}
constexpr wchar_t CacheMarker[]=L".ayu-update-cache";
constexpr char CacheMarkerBytes[]="Ayu Desktop update cache v1";
constexpr wchar_t SetupName[]=L"AyuSetup.exe";
bool Ordinary(const std::filesystem::path& path,bool directory) noexcept {
    const auto attrs=GetFileAttributesW(path.c_str());
    return attrs!=INVALID_FILE_ATTRIBUTES&&!(attrs&FILE_ATTRIBUTE_REPARSE_POINT)&&
        ((attrs&FILE_ATTRIBUTE_DIRECTORY)!=0)==directory;
}
bool CacheName(std::wstring_view name) noexcept {
    constexpr std::wstring_view prefix=L"AyuUpdate-";
    return name.size()==prefix.size()+32&&name.substr(0,prefix.size())==prefix&&
        std::all_of(name.begin()+prefix.size(),name.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f');});
}
bool CacheMarked(const std::filesystem::path& dir) {
    if(!Ordinary(dir,true)||!CacheName(dir.filename().wstring())||!Ordinary(dir/CacheMarker,false))return false;
    NativeFile file;file.value=CreateFileW((dir/CacheMarker).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file.value==INVALID_HANDLE_VALUE)return false;
    std::array<char,sizeof(CacheMarkerBytes)> bytes{};DWORD read=0;
    return ReadFile(file.value,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)&&
        read==sizeof(CacheMarkerBytes)-1&&std::string_view(bytes.data(),read)==CacheMarkerBytes;
}
void CleanCache(const std::filesystem::path& dir) noexcept {
    try{
        if(!CacheMarked(dir))return;
        std::error_code ec;
        for(std::filesystem::directory_iterator i(dir,ec),end;!ec&&i!=end;i.increment(ec)){
            const auto name=i->path().filename().wstring();
            if((name!=CacheMarker&&name!=SetupName&&name!=L"installer.part")||!Ordinary(i->path(),false))return;
        }
        if(ec)return;
        // Never recurse or delete an unknown entry or a reparse point.
        for(const auto* name:{L"installer.part",SetupName}){
            const auto file=dir/name;
            if(GetFileAttributesW(file.c_str())!=INVALID_FILE_ATTRIBUTES&&!DeleteFileW(file.c_str()))return;
        }
        if(DeleteFileW((dir/CacheMarker).c_str()))RemoveDirectoryW(dir.c_str());
    }catch(...){}
}
std::filesystem::path TempRoot(){
    wchar_t buffer[32768]{};const DWORD length=GetTempPathW(32768,buffer);
    return length&&length<32768?std::filesystem::path(buffer):std::filesystem::path{};
}
void PruneUpdateCaches() noexcept {
    try{
        const auto root=TempRoot();if(root.empty())return;
        std::error_code ec;
        for(std::filesystem::directory_iterator i(root,ec),end;!ec&&i!=end;i.increment(ec))
            if(CacheName(i->path().filename().wstring()))CleanCache(i->path());
    }catch(...){}
}
bool WriteNewFile(const std::filesystem::path& path,std::string_view contents) {
    NativeFile file;
    file.value=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    DWORD written=0;
    return file.value!=INVALID_HANDLE_VALUE&&WriteFile(file.value,contents.data(),static_cast<DWORD>(contents.size()),&written,nullptr)&&
        written==contents.size()&&FlushFileBuffers(file.value);
}
bool MarkInternet(const std::filesystem::path& file,std::string_view source){
    // WinHTTP does not automatically add Mark of the Web. Preserve Windows
    // SmartScreen/security prompts for downloaded unsigned executables.
    const auto marker=std::string("[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=")+std::string(source)+"\r\n";
    return WriteNewFile(file.wstring()+L":Zone.Identifier",marker);
}
struct PartialCleanup{
    std::filesystem::path path;
    ~PartialCleanup(){if(!path.empty())DeleteFileW(path.c_str());}
};
std::optional<std::wstring> RedirectLocation(HINTERNET request) {
    DWORD bytes=0;
    WinHttpQueryHeaders(request,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,nullptr,&bytes,WINHTTP_NO_HEADER_INDEX);
    if(GetLastError()!=ERROR_INSUFFICIENT_BUFFER||bytes<sizeof(wchar_t)||bytes>32768)return {};
    std::wstring value(bytes/sizeof(wchar_t),L'\0');
    if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,value.data(),&bytes,WINHTTP_NO_HEADER_INDEX))return {};
    value.resize(bytes/sizeof(wchar_t));
    while(!value.empty()&&value.back()==L'\0')value.pop_back();
    if(value.empty()||!std::all_of(value.begin(),value.end(),[](wchar_t c){return c>32&&c<127;}))return {};
    std::string narrow;narrow.reserve(value.size());
    for(const auto c:value)narrow.push_back(static_cast<char>(c));
    return IsAyuReleaseRedirectUrl(narrow)?std::optional<std::wstring>(std::move(value)):std::nullopt;
}
class UpdateInstaller final : public IUpdateInstaller {
    bool verification_;
    std::filesystem::path directory_, prepared_;
public:
    explicit UpdateInstaller(bool verification):verification_(verification){if(!verification_)PruneUpdateCaches();}
    ~UpdateInstaller(){if(!directory_.empty())CleanCache(directory_);}
    PreparedUpdate Download(const ManifestResult& release,const Cancellation& cancel,
                            const std::function<void(int)>& progress) override {
        if(verification_)return {{},"update-verification"};
        if(release.update.status!="available"||!release.error.empty()||
           !IsAyuReleaseAssetUrl(release.installer.url)||release.installer.sha256.size()!=64||
           release.installer.size<2||release.installer.size>1073741824)return {{},"update-manifest"};
        try{
            if(!directory_.empty()){CleanCache(directory_);directory_.clear();prepared_.clear();}
            const auto root=TempRoot();if(root.empty())return {{},"update-cache"};
            std::array<unsigned char,16> random{};
            if(BCryptGenRandom(nullptr,random.data(),static_cast<ULONG>(random.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
                return {{},"update-cache"};
            std::wstring suffix;
            for(auto c:random){suffix+=L"0123456789abcdef"[c>>4];suffix+=L"0123456789abcdef"[c&15];}
            directory_=root/(L"AyuUpdate-"+suffix);
            if(!CreateDirectoryW(directory_.c_str(),nullptr)){directory_.clear();return {{},"update-cache"};}
            if(!WriteNewFile(directory_/CacheMarker,CacheMarkerBytes)){RemoveDirectoryW(directory_.c_str());directory_.clear();return {{},"update-cache"};}
            const auto partial=directory_/L"installer.part";
            PartialCleanup cleanup{partial};
            NativeFile file;
            file.value=CreateFileW(partial.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file.value==INVALID_HANDLE_VALUE)return {{},"update-cache"};
            InternetHandle session(WinHttpOpen(L"AyuDesktopUpdate/1.0.2",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC));
            if(!session.value||!WinHttpSetTimeouts(session.value,5000,10000,15000,60000))return {{},"update-network"};
            const auto deadline=Clock::now()+std::chrono::minutes(30);
            std::wstring url(release.installer.url.begin(),release.installer.url.end());
            for(int hop=0;hop<4;++hop){
                if(cancel.cancelled)return {{},"update-cancelled"};
                URL_COMPONENTS parts{};parts.dwStructSize=sizeof(parts);
                parts.dwHostNameLength=parts.dwUrlPathLength=parts.dwExtraInfoLength=
                    parts.dwUserNameLength=parts.dwPasswordLength=static_cast<DWORD>(-1);
                if(!WinHttpCrackUrl(url.c_str(),0,0,&parts)||parts.nScheme!=INTERNET_SCHEME_HTTPS||
                    parts.nPort!=INTERNET_DEFAULT_HTTPS_PORT||parts.dwUserNameLength||parts.dwPasswordLength)return {{},"update-manifest"};
                const std::wstring host(parts.lpszHostName,parts.dwHostNameLength);
                std::wstring path(parts.lpszUrlPath,parts.dwUrlPathLength);
                if(parts.dwExtraInfoLength)path.append(parts.lpszExtraInfo,parts.dwExtraInfoLength);
                InternetHandle connection(WinHttpConnect(session.value,host.c_str(),parts.nPort,0));
                if(!connection.value)return {{},"update-network"};
                Request request(WinHttpOpenRequest(connection.value,L"GET",path.c_str(),nullptr,
                    WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
                DWORD redirects=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
                DWORD disabled=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
                DWORD autologon=WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
                if(!request.Attach()||!WinHttpSetOption(request.Get(),WINHTTP_OPTION_REDIRECT_POLICY,&redirects,sizeof(redirects))||
                    !WinHttpSetOption(request.Get(),WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))||
                    !WinHttpSetOption(request.Get(),WINHTTP_OPTION_AUTOLOGON_POLICY,&autologon,sizeof(autologon)))return {{},"update-network"};
                request.Begin();
                if(!request.Await(WinHttpSendRequest(request.Get(),L"Accept-Encoding: identity\r\n",static_cast<DWORD>(-1),
                    WINHTTP_NO_REQUEST_DATA,0,0,reinterpret_cast<DWORD_PTR>(&request)),
                    WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE,cancel,deadline))return {{},request.Error(cancel,deadline)};
                request.Begin();
                if(!request.Await(WinHttpReceiveResponse(request.Get(),nullptr),WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE,cancel,deadline))
                    return {{},request.Error(cancel,deadline)};
                DWORD status=0,length=sizeof(status);
                if(!WinHttpQueryHeaders(request.Get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX,&status,&length,WINHTTP_NO_HEADER_INDEX))return {{},"update-response"};
                if(status>=300&&status<400){
                    auto next=RedirectLocation(request.Get());if(!next||hop==3)return {{},"update-redirect"};
                    url=std::move(*next);continue;
                }
                if(status!=200)return {{},"update-http"};
                DWORD expectedSize=0;length=sizeof(expectedSize);
                if(WinHttpQueryHeaders(request.Get(),WINHTTP_QUERY_CONTENT_LENGTH|WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX,&expectedSize,&length,WINHTTP_NO_HEADER_INDEX)&&expectedSize!=release.installer.size)
                    return {{},"update-response"};
                std::uint64_t received=0;Sha256 hash;int reported=-1;
                for(;;){
                    request.Begin();
                    if(!request.Await(WinHttpReadData(request.Get(),request.buffer.data(),static_cast<DWORD>(request.buffer.size()),nullptr),
                        WINHTTP_CALLBACK_STATUS_READ_COMPLETE,cancel,deadline))return {{},request.Error(cancel,deadline)};
                    const DWORD bytes=request.Bytes();if(!bytes)break;
                    if(bytes>request.buffer.size()||received+bytes>release.installer.size)return {{},"update-response"};
                    DWORD written=0;
                    if(!WriteFile(file.value,request.buffer.data(),bytes,&written,nullptr)||written!=bytes||!hash.Add(request.buffer.data(),bytes))
                        return {{},"update-cache"};
                    received+=bytes;
                    const int percent=static_cast<int>(received*100/release.installer.size);
                    if(percent!=reported&&progress){reported=percent;progress(percent);}
                }
                auto expected=release.installer.sha256;
                std::transform(expected.begin(),expected.end(),expected.begin(),[](unsigned char c){return static_cast<char>(c>='A'&&c<='F'?c+32:c);});
                if(cancel.cancelled)return {{},"update-cancelled"};
                if(received!=release.installer.size||hash.Finish()!=expected)return {{},"update-checksum"};
                if(!FlushFileBuffers(file.value))return {{},"update-cache"};
                file.Close();
                const auto output=directory_/SetupName;
                if(!MoveFileExW(partial.c_str(),output.c_str(),MOVEFILE_WRITE_THROUGH))return {{},"update-cache"};
                if(!MarkInternet(output,release.installer.url)){DeleteFileW(output.c_str());return {{},"update-cache"};}
                prepared_=output;
                return {prepared_.wstring(),{}};
            }
            return {{},"update-redirect"};
        }catch(...){return {{},"update-cache"};}
    }
    std::string Launch(const PreparedUpdate& update,const ManifestResult& release,const std::wstring& installDirectory) override {
        if(verification_)return "update-verification";
        if(!update.error.empty()||prepared_.empty()||update.path!=prepared_.wstring()||
           !IsAyuReleaseAssetUrl(release.installer.url)||!Ordinary(prepared_,false)||
           installDirectory.empty()||installDirectory.find(L'"')!=std::wstring::npos||
           !std::filesystem::path(installDirectory).is_absolute())return "update-installer";
        NativeFile file;
        file.value=CreateFileW(prepared_.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file.value==INVALID_HANDLE_VALUE||!CheckFile(file.value,release))return "update-checksum";
        // Only an explicit user install command can reach this. Never suppress
        // the normal installer UI, UAC, or SmartScreen for the unsigned version.
        const HRESULT initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        SHELLEXECUTEINFOW info{};info.cbSize=sizeof(info);info.fMask=SEE_MASK_NOCLOSEPROCESS;
        info.lpVerb=L"open";info.lpFile=update.path.c_str();info.lpDirectory=installDirectory.c_str();info.nShow=SW_SHOWNORMAL;
        const bool launched=ShellExecuteExW(&info)!=FALSE;
        const DWORD error=launched?ERROR_SUCCESS:GetLastError();
        if(SUCCEEDED(initialized))CoUninitialize();
        if(!launched)return error==ERROR_CANCELLED?"update-install-cancelled":"update-installer";
        if(info.hProcess)CloseHandle(info.hProcess);
        // Keep it while the installer runs; the next Ayu launch will remove
        // this marked cache when Windows no longer holds the EXE open.
        directory_.clear();prepared_.clear();
        return {};
    }
};}
std::shared_ptr<application_settings::IUpdateTransport> CreateApplicationUpdateTransport(bool verification) {
    return std::make_shared<UpdateTransport>(verification);
}
std::shared_ptr<application_settings::IUpdateInstaller> CreateApplicationUpdateInstaller(bool verification) {
    return std::make_shared<UpdateInstaller>(verification);
}
bool VerifyApplicationUpdateFile(const std::wstring& path, const application_settings::ManifestResult& release) {
    NativeFile file;
    file.value = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    return file.value != INVALID_HANDLE_VALUE && CheckFile(file.value, release);
}
}
