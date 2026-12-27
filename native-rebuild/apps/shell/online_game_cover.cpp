#include "apps/shell/online_game_cover.h"
#include "vendor/nlohmann/json.hpp"
#include <winhttp.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <shlwapi.h>
#include <algorithm>
#include <array>
#include <memory>
#include <mutex>
#include <set>
#include <future>

namespace lume::shell::online_game_cover {
namespace {
using Microsoft::WRL::ComPtr;
using Json=nlohmann::json;
constexpr size_t SearchLimit=256*1024,AssetLimit=64*1024,ImageLimit=4*1024*1024,CandidateLimit=24;
constexpr ULONGLONG RequestTimeout=8000,DownloadTimeout=16000;
constexpr wchar_t StoreHost[]=L"store.steampowered.com",ImageHost[]=L"shared.fastly.steamstatic.com",LegacyImageHost[]=L"cdn.cloudflare.steamstatic.com",MetadataHost[]=L"api.steampowered.com",GogCatalogHost[]=L"catalog.gog.com",GogImagesHost[]=L"images.gog-statics.com";
std::wstring Wide(std::string_view data){
    if(data.empty()||data.size()>4096)return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data.data(),static_cast<int>(data.size()),nullptr,0);
    if(n<=0)return {};std::wstring value(static_cast<size_t>(n),L'\0');
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data.data(),static_cast<int>(data.size()),value.data(),n)==n?value:std::wstring{};
}
std::string Trim(std::string value){
    while(!value.empty()&&static_cast<unsigned char>(value.front())<=32)value.erase(value.begin());
    while(!value.empty()&&static_cast<unsigned char>(value.back())<=32)value.pop_back();
    return value;
}
bool SafeName(std::string_view name){
    const auto title=Wide(name);
    return !title.empty()&&title.size()<=300&&!std::any_of(title.begin(),title.end(),[](wchar_t c){return c<32||c==127;});
}
std::string NarrowAscii(const wchar_t* text,size_t count){
    std::string result;result.reserve(count);
    for(size_t i=0;i<count;++i){auto c=text[i];if(c==0)break;if(c>127)return {};result.push_back(static_cast<char>(c));}
    for(char& c:result)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    return result;
}
struct Internet { HINTERNET handle=nullptr;~Internet(){if(handle)WinHttpCloseHandle(handle);} };
struct Exchange {
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    std::mutex mutex;DWORD completed=0,error=0,count=0;
    std::array<char,16*1024> buffer{};
    ~Exchange(){if(event)CloseHandle(event);}
};
using Context=std::shared_ptr<Exchange>;
void CALLBACK Status(HINTERNET,DWORD_PTR context,DWORD status,LPVOID info,DWORD bytes){
    if(!context)return;
    auto* holder=reinterpret_cast<Context*>(context);auto state=*holder;
    if(status==WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING){delete holder;return;}
    {
        std::lock_guard<std::mutex> guard(state->mutex);
        if(status==WINHTTP_CALLBACK_STATUS_REQUEST_ERROR&&bytes>=sizeof(WINHTTP_ASYNC_RESULT))state->error=static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError;
        else if(status==WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE||status==WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE||status==WINHTTP_CALLBACK_STATUS_READ_COMPLETE){
            state->completed=status;if(status==WINHTTP_CALLBACK_STATUS_READ_COMPLETE)state->count=bytes;
        }else return;
    }
    if(state->event)SetEvent(state->event);
}
bool Await(const Context& state,DWORD expected,const CancelSignal& cancel,ULONGLONG deadline,DWORD* count=nullptr){
    if(!state->event||!cancel.Handle())return false;
    HANDLE handles[]={cancel.Handle(),state->event};
    for(;;){
        if(cancel.Cancelled())return false;
        const auto now=GetTickCount64();if(now>=deadline)return false;
        {
            std::lock_guard<std::mutex> guard(state->mutex);
            if(state->error)return false;
            if(state->completed==expected){state->completed=0;if(count)*count=state->count;return true;}
        }
        const auto wait=WaitForMultipleObjects(2,handles,FALSE,static_cast<DWORD>(deadline-now));
        if(wait!=WAIT_OBJECT_0+1)return false;
    }
}
Reply Get(Host which,std::wstring_view path,size_t limit,const CancelSignal& cancel,ULONGLONG overallDeadline=0){
    const auto now=GetTickCount64();if(cancel.Cancelled()||path.empty()||!cancel.Handle()||(overallDeadline&&now>=overallDeadline))return {};
    const auto deadline=overallDeadline?std::min(now+RequestTimeout,overallDeadline):now+RequestTimeout;
    Internet session{WinHttpOpen(L"AyuGameCover/1.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC)};
    if(!session.handle||!WinHttpSetTimeouts(session.handle,2500,2500,2500,2500))return {};
    DWORD tls=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    tls|=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
    if(!WinHttpSetOption(session.handle,WINHTTP_OPTION_SECURE_PROTOCOLS,&tls,sizeof(tls))){
        tls=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        if(!WinHttpSetOption(session.handle,WINHTTP_OPTION_SECURE_PROTOCOLS,&tls,sizeof(tls)))return {};
    }
    DWORD retries=0;if(!WinHttpSetOption(session.handle,WINHTTP_OPTION_CONNECT_RETRIES,&retries,sizeof(retries)))return {};
    Internet connection{WinHttpConnect(session.handle,which==Host::Store?StoreHost:which==Host::AssetMetadata?MetadataHost:which==Host::Images?ImageHost:which==Host::GogCatalog?GogCatalogHost:which==Host::GogImages?GogImagesHost:LegacyImageHost,INTERNET_DEFAULT_HTTPS_PORT,0)};
    if(!connection.handle)return {};const std::wstring target(path);
    Internet req{WinHttpOpenRequest(connection.handle,L"GET",target.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE)};
    if(!req.handle)return {};
    DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    DWORD redirects=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if(!WinHttpSetOption(req.handle,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))||
       !WinHttpSetOption(req.handle,WINHTTP_OPTION_REDIRECT_POLICY,&redirects,sizeof(redirects)))return {};
    auto state=std::make_shared<Exchange>();if(!state->event)return {};
    if(WinHttpSetStatusCallback(req.handle,Status,WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS|WINHTTP_CALLBACK_FLAG_HANDLES,0)==WINHTTP_INVALID_STATUS_CALLBACK)return {};
    auto* holder=new Context(state);DWORD_PTR context=reinterpret_cast<DWORD_PTR>(holder);
    if(!WinHttpSetOption(req.handle,WINHTTP_OPTION_CONTEXT_VALUE,&context,sizeof(context))){delete holder;return {};}
    const auto* accept=which==Host::Store||which==Host::AssetMetadata||which==Host::GogCatalog?L"Accept: application/json\r\n":L"Accept: image/jpeg, image/png\r\n";
    if(cancel.Cancelled()||!WinHttpSendRequest(req.handle,accept,static_cast<DWORD>(-1),WINHTTP_NO_REQUEST_DATA,0,0,context)||
       !Await(state,WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE,cancel,deadline)||!WinHttpReceiveResponse(req.handle,nullptr)||
       !Await(state,WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE,cancel,deadline))return {};
    Reply reply;DWORD status=0,size=sizeof(status);
    if(!WinHttpQueryHeaders(req.handle,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))return {};
    reply.status=status;if(status!=200)return reply;
    wchar_t type[256]{};size=sizeof(type);
    if(!WinHttpQueryHeaders(req.handle,WINHTTP_QUERY_CONTENT_TYPE,WINHTTP_HEADER_NAME_BY_INDEX,type,&size,WINHTTP_NO_HEADER_INDEX))return {};
    reply.contentType=NarrowAscii(type,size/sizeof(wchar_t));
    for(;;){
        if(cancel.Cancelled()||!WinHttpReadData(req.handle,state->buffer.data(),static_cast<DWORD>(state->buffer.size()),nullptr))return {};
        DWORD count=0;if(!Await(state,WINHTTP_CALLBACK_STATUS_READ_COMPLETE,cancel,deadline,&count))return {};
        if(!count)break;
        if(count>state->buffer.size()||reply.body.size()>limit||count>limit-reply.body.size())return {};
        reply.body.append(state->buffer.data(),count);
    }
    return cancel.Cancelled()?Reply{}:reply;
}
std::wstring Escape(std::string_view value){
    constexpr wchar_t hex[]=L"0123456789ABCDEF";std::wstring escaped;
    for(unsigned char c:value){
        if((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')escaped.push_back(c);
        else{escaped.push_back(L'%');escaped.push_back(hex[c>>4]);escaped.push_back(hex[c&15]);}
    }
    return escaped;
}
bool Hash(std::string_view value){
    return value.size()==40&&std::all_of(value.begin(),value.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');});
}
std::string ShortTitle(std::string title){
    auto shortened=Trim(std::move(title));
    auto colon=shortened.find(':');const auto chineseColon=shortened.find(u8"\uff1a");
    if(chineseColon!=std::string::npos&&(colon==std::string::npos||chineseColon<colon))colon=chineseColon;
    if(colon!=std::string::npos&&colon>2)shortened=Trim(shortened.substr(0,colon));
    auto lower=shortened;for(auto& c:lower)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    for(const std::string_view suffix:{" complete edition"," game of the year edition"," goty edition"," deluxe edition"," remastered"," ultimate edition"," enhanced edition",u8"\u5e74\u5ea6\u7248",u8"\u5b8c\u6574\u7248",u8"\u8c6a\u534e\u7248",u8"\u7ec8\u6781\u7248"}){
        if(shortened.size()>suffix.size()+2&&lower.compare(lower.size()-suffix.size(),suffix.size(),suffix)==0){
            shortened=Trim(shortened.substr(0,shortened.size()-suffix.size()));break;
        }
    }
    return shortened;
}
bool Han(std::wstring_view text){return std::any_of(text.begin(),text.end(),[](wchar_t c){return (c>=0x3400&&c<=0x9fff)||(c>=0xf900&&c<=0xfaff);});}
std::wstring NormalTitle(std::string_view text,bool compact){
    auto wide=Wide(text);if(wide.empty())return {};
    CharLowerBuffW(wide.data(),static_cast<DWORD>(wide.size()));
    std::wstring result;
    for(wchar_t c:wide){
        WORD type=0;GetStringTypeW(CT_CTYPE1,&c,1,&type);
        if(type&(C1_ALPHA|C1_DIGIT)){result.push_back(c);}
        else if(!compact&&!result.empty()&&result.back()!=L' ')result.push_back(L' ');
    }
    if(!result.empty()&&result.back()==L' ')result.pop_back();
    if(!compact&&result.rfind(L"the ",0)==0)result.erase(0,4);
    return result;
}
bool RelevantTitle(std::string_view query,std::string_view name){
    const bool compact=Han(Wide(query));
    const auto title=NormalTitle(name,compact);
    if(title.empty())return false;
    const auto match=[&](const std::string_view key){
        const auto wanted=NormalTitle(key,compact);
        if(wanted.empty())return false;
        if(!compact){
            // Full word boundaries retain numbers: Witcher 3 never matches
            // Witcher 2 or Witcher 30. Titles and edition suffixes may extend it.
            return (L" "+title+L" ").find(L" "+wanted+L" ")!=std::wstring::npos;
        }
        for(size_t at=title.find(wanted);at!=std::wstring::npos;at=title.find(wanted,at+1)){
            const size_t end=at+wanted.size();const auto digit=[](wchar_t ch){return ch>=L'0'&&ch<=L'9';};
            if((at==0||!digit(wanted.front())||!digit(title[at-1]))&&(end==title.size()||!digit(wanted.back())||!digit(title[end])))return true;
        }
        return false;
    };
    if(match(query))return true;
    const auto shortened=ShortTitle(std::string(query));
    const auto normalized=NormalTitle(shortened,compact);
    // Never allow a shortened query that has discarded all core letters.
    return shortened!=query&&std::any_of(normalized.begin(),normalized.end(),[](wchar_t c){WORD type=0;GetStringTypeW(CT_CTYPE1,&c,1,&type);return (type&C1_ALPHA)!=0;})&&match(shortened);
}
std::wstring GogPosterPath(std::string_view url){
    constexpr std::string_view prefix="https://images.gog-statics.com/";
    if(url.rfind(prefix,0)!=0)return {};
    url.remove_prefix(prefix.size());
    if(url.size()!=68||(url.substr(64)!=".jpg"&&url.substr(64)!=".png"))return {};
    if(!std::all_of(url.begin(),url.begin()+64,[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}))return {};
    return Wide("/"+std::string(url));
}
std::wstring GogSearchPath(std::string_view query){
    return L"/v1/catalog?limit=24&query="+Escape(query)+L"&productType=in:game,pack&page=1";
}
SearchResult GogSearchOnce(std::string_view query,const CancelSignal& cancel,const Transport& fixture){
    if(cancel.Cancelled())return {{},"cancelled"};
    const auto path=GogSearchPath(query);
    const auto response=fixture?fixture(Host::GogCatalog,path,SearchLimit,cancel):Get(Host::GogCatalog,path,SearchLimit,cancel);
    if(cancel.Cancelled())return {{},"cancelled"};
    if(response.status!=200||response.body.size()>SearchLimit||response.contentType.find("application/json")!=0)return {{},"search-unavailable"};
    const auto json=Json::parse(response.body,nullptr,false);
    if(!json.is_object()||!json.contains("products")||!json["products"].is_array())return {{},"search-format"};
    SearchResult result;std::set<std::string> known;size_t inspected=0;
    for(const auto& product:json["products"]){
        if(++inspected>64||result.candidates.size()>=CandidateLimit)break;
        if(!product.is_object()||!product.contains("id")||!product["id"].is_string()||!product.contains("title")||!product["title"].is_string()||
           !product.contains("productType")||!product["productType"].is_string()||(product["productType"]!="game"&&product["productType"]!="pack"))continue;
        const auto id=product["id"].get<std::string>(),title=product["title"].get<std::string>();
        if(!ValidAppId(id)||!SafeName(title)||!RelevantTitle(query,title)||!known.insert(id).second)continue;
        std::wstring poster,horizontal;
        if(product.contains("coverVertical")&&product["coverVertical"].is_string())poster=GogPosterPath(product["coverVertical"].get<std::string>());
        // Only catalog's validated vertical JPEG; a horizontal banner or
        // arbitrary URL can never be passed along to the transport.
        if(product.contains("coverHorizontal")&&product["coverHorizontal"].is_string())horizontal=GogPosterPath(product["coverHorizontal"].get<std::string>());
        result.candidates.push_back({"gog-"+id,title,std::move(poster),std::move(horizontal)});
    }
    return result;
}
SearchResult GogSearch(std::string_view query,const CancelSignal& cancel,const Transport& fixture){
    auto first=GogSearchOnce(query,cancel,fixture);
    if(cancel.Cancelled()||!first.candidates.empty())return first;
    const auto shortened=ShortTitle(std::string(query));
    return shortened!=query&&!shortened.empty()?GogSearchOnce(shortened,cancel,fixture):first;
}
bool PortraitFilename(std::string_view name,bool landscape){
    if(name.size()>80||name.size()<4||(name.substr(name.size()-4)!=".jpg"&&name.substr(name.size()-4)!=".png"))return false;
    name.remove_suffix(4);
    const std::vector<std::string_view> bases=landscape?std::vector<std::string_view>{"main_capsule","capsule_616x353","header"}:std::vector<std::string_view>{"library_capsule","library_600x900"};
    for(const auto base:bases){
        if(name.rfind(base,0)!=0)continue;
        auto suffix=name.substr(base.size());
        if(suffix.empty()||suffix=="_2x")return true;
        if(suffix.size()>3&&suffix.substr(suffix.size()-3)=="_2x")suffix.remove_suffix(3);
        const auto locale=[](std::string_view value){
            if(value.size()<2||value.size()>25||value.front()!='_')return false;
            value.remove_prefix(1);
            return std::all_of(value.begin(),value.end(),[](char c){return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-';});
        };
        // Valve uses numbered alternate asset filenames for seasonal store
        // artwork, e.g. the official header_alt_assets_11.jpg. Accept only
        // this literal marker, a short numeric index, and at most one
        // optional existing locale suffix. Do not permit arbitrary paths.
        constexpr std::string_view variant="_alt_assets_";
        if(const auto at=suffix.find(variant);at!=std::string_view::npos){
            const auto before=suffix.substr(0,at);auto tail=suffix.substr(at+variant.size());
            const auto split=tail.find('_');const auto after=split==std::string_view::npos?std::string_view{}:tail.substr(split);
            const auto number=split==std::string_view::npos?tail:tail.substr(0,split);
            if(!before.empty()&&!after.empty())return false;
            return (before.empty()||locale(before))&&(after.empty()||locale(after))&&number.size()>=1&&number.size()<=4&&
                std::all_of(number.begin(),number.end(),[](char c){return c>='0'&&c<='9';});
        }
        return locale(suffix);
    }
    return false;
}
// Metadata may put a hash in the template, filename, or neither. Construct
// only a same-AppID path on the fixed HTTPS CDN, never the server's own URL.
std::wstring MetadataPortrait(std::string_view id,std::string_view format,std::string_view file,bool landscape){
    if(!ValidAppId(id)||format.size()>180||file.size()>140)return {};
    const std::string prefix="steam/apps/"+std::string(id)+"/";
    if(format.rfind(prefix,0)!=0)return {};
    format.remove_prefix(prefix.size());
    std::string_view stamp;
    if(const auto q=format.find('?');q!=std::string_view::npos){
        stamp=format.substr(q);format=format.substr(0,q);
        if(stamp.rfind("?t=",0)!=0||stamp.size()<4||stamp.size()>19||
           !std::all_of(stamp.begin()+3,stamp.end(),[](char c){return c>='0'&&c<='9';}))return {};
    }
    constexpr std::string_view token="${FILENAME}";
    std::string_view formatHash,fileHash;
    if(format!=token){
        if(format.size()<=41||format[40]!='/'||format.substr(41)!=token||!Hash(format.substr(0,40)))return {};
        formatHash=format.substr(0,40);
    }
    if(const auto slash=file.find('/');slash!=std::string_view::npos){
        if(slash!=40||!Hash(file.substr(0,slash)))return {};
        fileHash=file.substr(0,slash);file.remove_prefix(slash+1);
    }
    if(!formatHash.empty()&&!fileHash.empty())return {};
    if(!PortraitFilename(file,landscape))return {};
    const auto hash=formatHash.empty()?fileHash:formatHash;
    return Wide("/store_item_assets/"+prefix+(hash.empty()?std::string{}:std::string(hash)+"/")+std::string(file)+std::string(stamp));
}
struct AssetPaths{std::vector<std::wstring> paths;bool resolved=false;};
AssetPaths ParseAssets(const Reply& response,std::string_view id,bool landscape){
    AssetPaths result;
    if(response.status!=200||response.body.size()>AssetLimit||response.contentType.find("application/json")!=0)return result;
    try{
        const auto json=Json::parse(response.body,nullptr,false);
        if(!json.is_object()||!json.contains("response")||!json["response"].is_object())return result;
        const auto& data=json["response"];if(!data.contains("store_items")||!data["store_items"].is_array())return result;
        size_t inspected=0;
        for(const auto& item:data["store_items"]){
            if(++inspected>8)break;
            if(!item.is_object()||!item.contains("appid")||!item["appid"].is_number_unsigned()||std::to_string(item["appid"].get<uint64_t>())!=id)continue;
            if(!item.contains("assets")||!item["assets"].is_object())return result;
            const auto& assets=item["assets"];
            if(!assets.contains("asset_url_format")||!assets["asset_url_format"].is_string())return result;
            const auto format=assets["asset_url_format"].get<std::string>();bool invalid=false;
            const std::vector<const char*> keys=landscape?std::vector<const char*>{"main_capsule_2x","main_capsule","header_2x","header"}:std::vector<const char*>{"library_capsule_2x","library_capsule"};
            for(const auto* key:keys){
                if(!assets.contains(key))continue;
                if(!assets[key].is_string()){invalid=true;continue;}
                const auto file=assets[key].get<std::string>();if(file.empty())continue;
                auto path=MetadataPortrait(id,format,file,landscape);
                if(path.empty()){invalid=true;continue;}
                if(std::find(result.paths.begin(),result.paths.end(),path)==result.paths.end())result.paths.push_back(std::move(path));
            }
            result.resolved=!invalid;return result;
        }
    }catch(...){}
    return result;
}
bool PortraitImage(std::string_view bytes,bool landscape){
    if(bytes.size()<8||bytes.size()>ImageLimit)return false;
    const bool jpeg=static_cast<unsigned char>(bytes[0])==0xff&&static_cast<unsigned char>(bytes[1])==0xd8;
    const bool png=bytes.substr(0,8)==std::string_view("\x89PNG\r\n\x1a\n",8);
    if(!jpeg&&!png)return false;
    struct Apartment{HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Apartment(){if(SUCCEEDED(hr))CoUninitialize();}} apt;
    if(FAILED(apt.hr)&&apt.hr!=RPC_E_CHANGED_MODE)return false;
    ComPtr<IStream> stream;stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()),static_cast<UINT>(bytes.size())));
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICFormatConverter> converter;
    UINT w=0,h=0;GUID format{};
    if(!stream||FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder))||
       FAILED(decoder->GetContainerFormat(&format))||(jpeg?format!=GUID_ContainerFormatJpeg:format!=GUID_ContainerFormatPng)||FAILED(decoder->GetFrame(0,&frame))||
       FAILED(frame->GetSize(&w,&h))||(landscape?(w<220||h<150||w>2700||h>1800||static_cast<uint64_t>(h)*12<w*3u||static_cast<uint64_t>(h)*6>w*5u):(w<150||h<220||w>1800||h>2700||static_cast<uint64_t>(w)*2<h||static_cast<uint64_t>(w)*6>static_cast<uint64_t>(h)*5))||
       FAILED(factory->CreateFormatConverter(&converter))||FAILED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return false;
    std::vector<BYTE> decoded(static_cast<size_t>(w)*h*4u);
    return SUCCEEDED(converter->CopyPixels(nullptr,w*4,static_cast<UINT>(decoded.size()),decoded.data()));
}
}
static std::string EncodePreview(std::string_view bytes,bool landscape,bool thumbnail){
    try{
        if(!PortraitImage(bytes,landscape))return {};
        struct Apartment{HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Apartment(){if(SUCCEEDED(hr))CoUninitialize();}} apt;
        if(FAILED(apt.hr)&&apt.hr!=RPC_E_CHANGED_MODE)return {};
        ComPtr<IStream> source;source.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()),static_cast<UINT>(bytes.size())));
        ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;
        UINT width=0,height=0;
        if(!source||FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
           FAILED(factory->CreateDecoderFromStream(source.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder))||
           FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&width,&height))||!width||!height)return {};
        const size_t cap=thumbnail?12000u:96u*1024u;
        const std::array<UINT,3> sizes=thumbnail?std::array<UINT,3>{144u,108u,80u}:std::array<UINT,3>{600u,450u,300u};
        for(const UINT maxHeight:sizes){
            const UINT dimension=landscape?std::min(width,maxHeight):std::min(height,maxHeight);
            const UINT w=landscape?dimension:std::max(1u,static_cast<UINT>(static_cast<uint64_t>(width)*dimension/height));
            const UINT h=landscape?std::max(1u,static_cast<UINT>(static_cast<uint64_t>(height)*dimension/width)):dimension;
            ComPtr<IWICBitmapScaler> scaler;ComPtr<IWICFormatConverter> converter;ComPtr<IStream> encoded;
            ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> output;ComPtr<IPropertyBag2> options;
            if(FAILED(factory->CreateBitmapScaler(&scaler))||FAILED(scaler->Initialize(frame.Get(),w,h,WICBitmapInterpolationModeFant))||
               FAILED(factory->CreateFormatConverter(&converter))||FAILED(converter->Initialize(scaler.Get(),GUID_WICPixelFormat24bppBGR,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))||
               FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&encoded))||FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg,nullptr,&encoder))||
               FAILED(encoder->Initialize(encoded.Get(),WICBitmapEncoderNoCache))||FAILED(encoder->CreateNewFrame(&output,&options)))return {};
            if(options){wchar_t label[]=L"ImageQuality";PROPBAG2 prop{};prop.pstrName=label;VARIANT quality{};quality.vt=VT_R4;quality.fltVal=.72f;options->Write(1,&prop,&quality);}
            WICPixelFormatGUID pixel=GUID_WICPixelFormat24bppBGR;
            if(FAILED(output->Initialize(options.Get()))||FAILED(output->SetSize(w,h))||FAILED(output->SetPixelFormat(&pixel))||
               FAILED(output->WriteSource(converter.Get(),nullptr))||FAILED(output->Commit())||FAILED(encoder->Commit()))return {};
            STATSTG stat{};if(FAILED(encoded->Stat(&stat,STATFLAG_NONAME))||stat.cbSize.QuadPart==0)return {};
            if(stat.cbSize.QuadPart>cap)continue;
            std::string compressed(static_cast<size_t>(stat.cbSize.QuadPart),'\0');LARGE_INTEGER zero{};ULONG read=0;
            if(FAILED(encoded->Seek(zero,STREAM_SEEK_SET,nullptr))||FAILED(encoded->Read(compressed.data(),static_cast<ULONG>(compressed.size()),&read))||read!=compressed.size())return {};
            constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string result="data:image/jpeg;base64,";result.reserve(result.size()+((compressed.size()+2)/3)*4);
            for(size_t i=0;i<compressed.size();i+=3){
                const auto first=static_cast<unsigned char>(compressed[i]);
                const auto second=i+1<compressed.size()?static_cast<unsigned char>(compressed[i+1]):0u;
                const auto third=i+2<compressed.size()?static_cast<unsigned char>(compressed[i+2]):0u;
                const unsigned value=(static_cast<unsigned>(first)<<16)|(second<<8)|third;
                result.push_back(alphabet[(value>>18)&63u]);result.push_back(alphabet[(value>>12)&63u]);
                result.push_back(i+1<compressed.size()?alphabet[(value>>6)&63u]:'=');
                result.push_back(i+2<compressed.size()?alphabet[value&63u]:'=');
            }
            return result;
        }
    }catch(...){}
    return {};
}

std::string PreviewData(std::string_view bytes,bool landscape){return EncodePreview(bytes,landscape,false);}
std::string ThumbnailData(std::string_view bytes,bool landscape){return EncodePreview(bytes,landscape,true);}

CancelSignal::CancelSignal():event_(CreateEventW(nullptr,TRUE,FALSE,nullptr)){}
CancelSignal::~CancelSignal(){if(event_)CloseHandle(event_);}
void CancelSignal::Cancel()const{if(event_)SetEvent(event_);}
bool CancelSignal::Cancelled()const{return !event_||WaitForSingleObject(event_,0)==WAIT_OBJECT_0;}
bool ValidQuery(std::string_view title){
    if(title.size()>512||title.find('\\')!=std::string_view::npos||title.find("://")!=std::string_view::npos||title.find('\0')!=std::string_view::npos)return false;
    const auto clean=Trim(std::string(title));if(clean.empty()||clean.size()>512||!SafeName(clean))return false;
    // Reject drive, UNC and URL-like inputs. The only outbound user value is
    // a game title, never a launch program or filesystem location.
    if(clean.size()>=3&&clean[1]==':'&&(clean[2]=='/'||clean[2]=='\\'))return false;
    return clean.front()!='/';
}
bool ValidAppId(std::string_view id){
    if(id.empty()||id.size()>10||id.front()=='0')return false;
    uint64_t value=0;for(char c:id){if(c<'0'||c>'9')return false;value=value*10+static_cast<unsigned>(c-'0');}
    return value<=UINT32_MAX;
}
bool ValidCandidateId(std::string_view id){
    return ValidAppId(id)||(id.rfind("gog-",0)==0&&ValidAppId(id.substr(4)));
}
std::wstring SearchPath(std::string_view title,bool english){
    if(!ValidQuery(title))return {};
    return L"/api/storesearch/?term="+Escape(Trim(std::string(title)))+(english?L"&l=english&cc=US":L"&l=schinese&cc=US");
}
std::wstring AssetMetadataPath(std::string_view id,bool english){
    if(!ValidAppId(id))return {};
    const std::string json="{\"ids\":[{\"appid\":"+std::string(id)+"}],\"context\":{\"language\":\""+(english?"english":"schinese")+"\",\"country_code\":\"US\"},\"data_request\":{\"include_assets\":true}}";
    return L"/IStoreBrowseService/GetItems/v1/?input_json="+Escape(json);
}
std::wstring PortraitPath(std::string_view id){
    if(!ValidAppId(id))return {};
    return L"/store_item_assets/steam/apps/"+std::wstring(id.begin(),id.end())+L"/library_600x900.jpg";
}
static SearchResult SteamSearch(std::string title,const CancelSignal& cancel,const Transport& fixture){
    try{
        if(cancel.Cancelled())return {{},"cancelled"};
        if(!ValidQuery(title))return {{},"invalid-search"};
        title=Trim(std::move(title));
        const auto shortened=ShortTitle(title);
        const bool english=std::all_of(title.begin(),title.end(),[](unsigned char c){return c<128;});
        const auto deadline=GetTickCount64()+DownloadTimeout;
        SearchResult result;std::set<std::string> known;bool validResponse=false;
        for(const auto& query:{title,shortened}){
            if(query!=title&&(!result.candidates.empty()||query.empty()))break;
            for(const bool language:{english,!english}){
                if(cancel.Cancelled())return {{},"cancelled"};
                if(GetTickCount64()>=deadline||result.candidates.size()>=CandidateLimit)break;
                const auto path=SearchPath(query,language);
                const auto response=fixture?fixture(Host::Store,path,SearchLimit,cancel):Get(Host::Store,path,SearchLimit,cancel,deadline);
                if(cancel.Cancelled())return {{},"cancelled"};
                if(response.status!=200||response.body.size()>SearchLimit||response.contentType.find("application/json")!=0)continue;
                const auto json=Json::parse(response.body,nullptr,false);
                if(!json.is_object()||!json.contains("items")||!json["items"].is_array())continue;
                validResponse=true;size_t count=0;
                for(const auto& item:json["items"]){
                    if(++count>64||result.candidates.size()>=CandidateLimit)break;
                    if(!item.is_object()||!item.contains("type")||!item["type"].is_string()||item["type"]!="app"||
                       !item.contains("id")||!item["id"].is_number_unsigned()||!item.contains("name")||!item["name"].is_string())continue;
                    const auto id=std::to_string(item["id"].get<uint64_t>());const auto name=item["name"].get<std::string>();
                    if(ValidAppId(id)&&SafeName(name)&&RelevantTitle(title,name)&&known.insert(id).second)result.candidates.push_back({id,name});
                }
            }
            if(shortened==title)break;
        }
        if(!validResponse)return {{},"search-unavailable"};
        const auto wanted=Wide(Trim(title));
        std::stable_partition(result.candidates.begin(),result.candidates.end(),[&](const Candidate& c){return CompareStringOrdinal(Wide(c.name).c_str(),-1,wanted.c_str(),-1,TRUE)==CSTR_EQUAL;});
        return result;
    }catch(...){return {{},"search-format"};}
}
SearchResult Search(std::string title,const CancelSignal& cancel,const Transport& fixture,std::string_view source){
    if(!ValidQuery(title))return {{},"invalid-search"};
    if(cancel.Cancelled())return {{},"cancelled"};
    try{
        title=Trim(std::move(title));
        // Two short-lived provider requests, only during explicit search.
        // A slow/offline provider cannot consume the other's deadline.
        const auto query=title;
        if(source=="steam")return SteamSearch(title,cancel,fixture);
        if(source=="gog")return GogSearch(title,cancel,fixture);
        if(source!="all")return {{},"invalid-search"};
        auto gogFuture=std::async(std::launch::async,[query,&cancel,&fixture]{
            try{return GogSearch(query,cancel,fixture);}catch(...){return SearchResult{{},"search-format"};}
        });
        auto steam=SteamSearch(title,cancel,fixture);
        auto gog=gogFuture.get();
        if(cancel.Cancelled())return {{},"cancelled"};
        SearchResult result;
        // Interleave so both sources remain selectable even if one has many results.
        for(size_t i=0;result.candidates.size()<CandidateLimit&&(i<steam.candidates.size()||i<gog.candidates.size());++i){
            if(i<steam.candidates.size())result.candidates.push_back(std::move(steam.candidates[i]));
            if(result.candidates.size()<CandidateLimit&&i<gog.candidates.size())result.candidates.push_back(std::move(gog.candidates[i]));
        }
        if(result.candidates.empty()&&!steam.error.empty()&&!gog.error.empty())result.error="search-unavailable";
        else if(!steam.error.empty()||!gog.error.empty())result.error="partial-search";
        return result;
    }catch(...){return {{},"search-unavailable"};}
}
DownloadResult Download(std::string id,const CancelSignal& cancel,const Transport& fixture,bool landscape){
    try{
        if(cancel.Cancelled())return {{},"cancelled"};
        const auto fixed=landscape&&ValidAppId(id)?L"/store_item_assets/steam/apps/"+std::wstring(id.begin(),id.end())+L"/header.jpg":PortraitPath(id);
        const auto metadataPath=AssetMetadataPath(id);
        if(fixed.empty()||metadataPath.empty())return {{},"invalid-candidate"};
        const auto deadline=GetTickCount64()+DownloadTimeout;
        const auto request=[&](Host host,const std::wstring& path,size_t limit){
            if(cancel.Cancelled()||GetTickCount64()>=deadline)return Reply{};
            return fixture?fixture(host,path,limit,cancel):Get(host,path,limit,cancel,deadline);
        };
        auto metadata=ParseAssets(request(Host::AssetMetadata,metadataPath,AssetLimit),id,landscape);
        if(cancel.Cancelled())return {{},"cancelled"};
        bool malformedImage=false,failed=false;
        const auto image=[&](Reply response)->std::string{
            if(response.status!=200){if(response.status!=404)failed=true;return {};}
            if((response.contentType.find("image/jpeg")!=0&&response.contentType.find("image/png")!=0)||!PortraitImage(response.body,landscape)){malformedImage=true;return {};}
            return std::move(response.body);
        };
        // Current localized, high-resolution library capsule first; old
        // fixed paths only as compatibility fallback for the same AppID.
        for(const auto& path:metadata.paths){
            auto bytes=image(request(Host::Images,path,ImageLimit));
            if(cancel.Cancelled())return {{},"cancelled"};
            if(!bytes.empty())return {std::move(bytes),{}};
        }
        const auto fallbackMeta=ParseAssets(request(Host::AssetMetadata,AssetMetadataPath(id,true),AssetLimit),id,landscape);
        metadata.resolved=metadata.resolved||fallbackMeta.resolved;
        for(const auto& path:fallbackMeta.paths){
            if(std::find(metadata.paths.begin(),metadata.paths.end(),path)!=metadata.paths.end())continue;
            auto localized=image(request(Host::Images,path,ImageLimit));
            if(cancel.Cancelled())return {{},"cancelled"};
            if(!localized.empty())return {std::move(localized),{}};
        }
        auto response=request(Host::Images,fixed,ImageLimit);
        if(cancel.Cancelled())return {{},"cancelled"};
        const bool legacyFallback=response.status==404;
        auto bytes=image(std::move(response));if(!bytes.empty())return {std::move(bytes),{}};
        if(legacyFallback){
            const auto legacy=L"/steam/apps/"+std::wstring(id.begin(),id.end())+(landscape?L"/header.jpg":L"/library_600x900.jpg");
            bytes=image(request(Host::ImagesLegacy,legacy,ImageLimit));
            if(cancel.Cancelled())return {{},"cancelled"};
            if(!bytes.empty())return {std::move(bytes),{}};
        }
        if(malformedImage)return {{},"poster-invalid"};
        if(failed)return {{},"download-unavailable"};
        if(!metadata.resolved)return {{},"metadata-unavailable"};
        return {{},"poster-unavailable"};
    }catch(...){return {{}, "poster-invalid"};}
}
DownloadResult DownloadCandidate(const Candidate& candidate,const CancelSignal& cancel,const Transport& fixture,bool landscape){
    if(ValidAppId(candidate.id))return Download(candidate.id,cancel,fixture,landscape);
    if(!ValidCandidateId(candidate.id))return {{},"invalid-candidate"};
    if(cancel.Cancelled())return {{},"cancelled"};
    const auto& posterPath=landscape?candidate.horizontalPath:candidate.posterPath;
    if(posterPath.empty())return {{},"poster-unavailable"};
    // Re-validate the exact path from the private catalog record. No URL is
    // accepted from the manager or persisted settings.
    const auto narrow=NarrowAscii(posterPath.c_str(),posterPath.size());
    if(GogPosterPath("https://images.gog-statics.com"+narrow)!=posterPath)return {{},"metadata-unavailable"};
    try{
        auto reply=fixture?fixture(Host::GogImages,posterPath,ImageLimit,cancel):Get(Host::GogImages,posterPath,ImageLimit,cancel);
        if(cancel.Cancelled())return {{},"cancelled"};
        if(reply.status==404)return {{},"poster-unavailable"};
        if(reply.status!=200)return {{},"download-unavailable"};
        if((reply.contentType.find("image/jpeg")!=0&&reply.contentType.find("image/png")!=0)||!PortraitImage(reply.body,landscape))return {{},"poster-invalid"};
        return {std::move(reply.body),{}};
    }catch(...){return {{},"download-unavailable"};}
}

}
