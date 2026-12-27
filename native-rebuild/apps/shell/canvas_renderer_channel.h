#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <cstring>
#include <type_traits>

namespace lume::shell::canvas_renderer {
inline constexpr DWORD Magic=0x41595543u,Version=1;
// Inherited anonymous mapping; one producer/consumer per direction. Only
// Interlocked publication crosses process boundaries. No named network ports,
// broad process handle access, injected code, or global input listener.
template<std::size_t Slots,std::size_t MaxBytes>
struct Queue {
    struct Slot { DWORD length;char data[MaxBytes]; };
    volatile LONG readIndex,writeIndex;
    Slot slots[Slots];
    bool Push(std::string_view value){
        if(value.empty()||value.size()>MaxBytes)return false;
        const LONG write=InterlockedCompareExchange(&writeIndex,0,0);
        const LONG read=InterlockedCompareExchange(&readIndex,0,0);
        if(write<0||read<0||write>=static_cast<LONG>(Slots)||read>=static_cast<LONG>(Slots))return false;
        const LONG next=(write+1)%static_cast<LONG>(Slots);
        if(next==read)return false;
        auto& slot=slots[static_cast<std::size_t>(write)];
        std::memcpy(slot.data,value.data(),value.size());slot.length=static_cast<DWORD>(value.size());
        InterlockedExchange(&writeIndex,next);return true;
    }
    enum class PopResult{Empty,Value,Invalid};
    PopResult Pop(std::string& result){
        const LONG read=InterlockedCompareExchange(&readIndex,0,0);
        const LONG write=InterlockedCompareExchange(&writeIndex,0,0);
        if(read<0||write<0||read>=static_cast<LONG>(Slots)||write>=static_cast<LONG>(Slots))return PopResult::Invalid;
        if(read==write)return PopResult::Empty;
        const auto& slot=slots[static_cast<std::size_t>(read)];
        if(!slot.length||slot.length>MaxBytes)return PopResult::Invalid;
        result.assign(slot.data,slot.length);
        InterlockedExchange(&readIndex,(read+1)%static_cast<LONG>(Slots));return PopResult::Value;
    }
};
using CommandQueue=Queue<12,128*1024>;
using EventQueue=Queue<5,1024*1024>;
struct Channel {
    DWORD magic,version,ownerPid,rendererPid;
    volatile LONG closed;
    CommandQueue commands;
    EventQueue events;
};
static_assert(std::is_standard_layout_v<Channel>,"shared channel is a fixed memory layout");
inline std::string Utf8(std::wstring_view w){
    if(w.empty())return {};
    if(w.size()>1024*1024)return {};
    const int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,w.data(),static_cast<int>(w.size()),nullptr,0,nullptr,nullptr);
    if(n<=0)return {};
    std::string value(static_cast<size_t>(n),'\0');
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,w.data(),static_cast<int>(w.size()),value.data(),n,nullptr,nullptr))return {};
    return value;
}
inline std::wstring Wide(std::string_view s){
    if(s.empty()||s.size()>1024*1024)return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0);
    if(n<=0)return {};
    std::wstring value(static_cast<size_t>(n),L'\0');
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),value.data(),n))return {};
    return value;
}
struct Handle {
    HANDLE h=nullptr;
    Handle()=default;
    explicit Handle(HANDLE value):h(value){}
    ~Handle(){Reset();}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
    Handle(Handle&& other)noexcept:h(other.h){other.h=nullptr;}
    Handle& operator=(Handle&& other)noexcept{if(this!=&other){Reset();h=other.h;other.h=nullptr;}return *this;}
    void Reset(HANDLE v=nullptr){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=v;}
    explicit operator bool()const{return h&&h!=INVALID_HANDLE_VALUE;}
};
inline HANDLE ParseHandle(const wchar_t* text){
    if(!text||!*text)return nullptr;
    wchar_t* end=nullptr;unsigned long long value=wcstoull(text,&end,10);
    if(!value||!end||*end||value>static_cast<unsigned long long>(UINT_PTR(-1)))return nullptr;
    auto h=reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(value));DWORD flags=0;
    return h!=INVALID_HANDLE_VALUE&&GetHandleInformation(h,&flags)?h:nullptr;
}
inline std::wstring HandleArg(HANDLE h){return std::to_wstring(reinterpret_cast<UINT_PTR>(h));}
}