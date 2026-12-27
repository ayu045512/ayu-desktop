#pragma once
#include "apps/shell/canvas_renderer_channel.h"
#include "vendor/nlohmann/json.hpp"
#include <functional>
#include <optional>
#include <vector>
#include <filesystem>

namespace lume::shell::canvas_renderer {
using Json=nlohmann::json;
class Client {
public:
    Client()=default;~Client(){Stop();}
    Client(const Client&)=delete;Client& operator=(const Client&)=delete;
    bool Start(const std::filesystem::path& exe,const std::wstring& privateDesktop={});
    bool Alive()const;
    DWORD Pid()const{return process_?GetProcessId(process_.h):0;}
    std::optional<unsigned> Send(Json message);
    std::vector<Json> Poll();
    std::optional<Json> Call(Json message,DWORD timeout,const std::function<void(Json)>& event);
    void Stop();
    HANDLE DuplicateForRenderer(HANDLE source);
    void CloseRendererHandle(HANDLE remote);
    bool Wake(){return Alive()&&SetEvent(command_.h)!=FALSE;}
private:
    Handle mapping_,command_,stop_,parent_,process_,job_;
    Channel* channel_=nullptr;unsigned nextId_=1;bool broken_=false;
};
}