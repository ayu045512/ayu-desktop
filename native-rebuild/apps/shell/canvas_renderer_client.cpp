#include "apps/shell/canvas_renderer_client.h"
#include "platform/windows/widget_ui/widget_snap_protocol.h"
#include <array>
#include <limits>
namespace lume::shell::canvas_renderer {
bool Client::Start(const std::filesystem::path& exe,const std::wstring& desktop){
    Stop();broken_=false;nextId_=1;
    if(!exe.is_absolute()||!std::filesystem::is_regular_file(exe))return false;
    SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,TRUE};
    mapping_.Reset(CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,static_cast<DWORD>(sizeof(Channel)),nullptr));
    command_.Reset(CreateEventW(&sa,FALSE,FALSE,nullptr));stop_.Reset(CreateEventW(&sa,TRUE,FALSE,nullptr));
    HANDLE parent=nullptr;if(!DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&parent,
        SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,TRUE,0))return false;
    parent_.Reset(parent);
    if(!mapping_||!command_||!stop_||!parent_)return false;
    channel_=static_cast<Channel*>(MapViewOfFile(mapping_.h,FILE_MAP_ALL_ACCESS,0,0,sizeof(Channel)));
    if(!channel_)return false;
    // A fresh anonymous page-file mapping is zero-filled by Windows. Avoid
    // faulting every multi-megabyte unused queue slot into the working set.
    channel_->magic=Magic;channel_->version=Version;channel_->ownerPid=GetCurrentProcessId();
    job_.Reset(CreateJobObjectW(nullptr,nullptr));JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    // Only the renderer is owned by Ayu's lifetime. Games, external apps,
    // URLs and folders launched by its widgets must never inherit this job.
    // Keep guaranteed renderer cleanup without killing launched programs.
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if(!job_||!SetInformationJobObject(job_.h,JobObjectExtendedLimitInformation,&limits,sizeof limits)){Stop();return false;}
    SIZE_T bytes=0;InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
    std::vector<std::uint8_t> buffer(bytes);auto* attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    if(!bytes||!InitializeProcThreadAttributeList(attributes,1,0,&bytes)){Stop();return false;}
    struct CloseAttributes{LPPROC_THREAD_ATTRIBUTE_LIST p;~CloseAttributes(){DeleteProcThreadAttributeList(p);}} close{attributes};
    HANDLE handles[]{mapping_.h,command_.h,stop_.h,parent_.h};
    if(!UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof handles,nullptr,nullptr)){Stop();return false;}
    STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.lpAttributeList=attributes;
    std::wstring desktopCopy=desktop;if(!desktopCopy.empty())si.StartupInfo.lpDesktop=desktopCopy.data();
    auto path=exe.wstring();
    std::wstring command=L"\""+path+L"\" "+HandleArg(mapping_.h)+L" "+HandleArg(command_.h)+L" "+HandleArg(stop_.h)+L" "+HandleArg(parent_.h);
    PROCESS_INFORMATION pi{};
    if(!CreateProcessW(path.c_str(),command.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_SUSPENDED|CREATE_NO_WINDOW,
        nullptr,exe.parent_path().c_str(),&si.StartupInfo,&pi)){Stop();return false;}
    process_.Reset(pi.hProcess);Handle thread(pi.hThread);
    if(!AssignProcessToJobObject(job_.h,process_.h)){
        TerminateProcess(process_.h,99);WaitForSingleObject(process_.h,1500);Stop();return false;
    }
    channel_->rendererPid=pi.dwProcessId;
    for(HANDLE h:handles)SetHandleInformation(h,HANDLE_FLAG_INHERIT,0);
    parent_.Reset(); // child keeps its separately inherited real parent handle
    if(ResumeThread(thread.h)==DWORD(-1)){Stop();return false;}
    platform::windows::widget_snap::SetPeerProcess(pi.dwProcessId);
    return true;
}
bool Client::Alive()const{
    return !broken_&&channel_&&process_&&WaitForSingleObject(process_.h,0)==WAIT_TIMEOUT&&
        InterlockedCompareExchange(&channel_->closed,0,0)==0;
}
std::optional<unsigned> Client::Send(Json message){
    if(!Alive()||!message.is_object())return {};
    unsigned id=nextId_++;if(!nextId_)nextId_=1;
    message["id"]=id;
    const auto data=message.dump(-1,' ',false,Json::error_handler_t::replace);
    if(!channel_->commands.Push(data))return {};
    if(!SetEvent(command_.h)){broken_=true;return {};}
    return id;
}
std::vector<Json> Client::Poll(){
    std::vector<Json> messages;if(!channel_)return messages;
    std::string value;
    for(unsigned i=0;i<64;++i){
        const auto pop=channel_->events.Pop(value);
        if(pop==EventQueue::PopResult::Empty)break;
        if(pop==EventQueue::PopResult::Invalid){broken_=true;break;}
        auto message=Json::parse(value,nullptr,false);
        if(!message.is_object()||!message.contains("type")||!message["type"].is_string()){broken_=true;break;}
        messages.push_back(std::move(message));
    }
    return messages;
}
std::optional<Json> Client::Call(Json message,DWORD timeout,const std::function<void(Json)>& event){
    const auto id=Send(std::move(message));if(!id)return {};
    const auto until=GetTickCount64()+timeout;
    do{
        auto messages=Poll();std::optional<Json> reply;
        for(auto& packet:messages){
            if(packet.value("type",std::string{})=="reply"&&packet.value("id",0u)==*id)reply=std::move(packet);
            else if(event)event(std::move(packet));
        }
        if(reply)return reply;
        if(!Alive())break;
        Sleep(5);
    }while(GetTickCount64()<until);
    return {};
}
HANDLE Client::DuplicateForRenderer(HANDLE source){
    if(!Alive()||!source)return nullptr;HANDLE remote=nullptr;
    return DuplicateHandle(GetCurrentProcess(),source,process_.h,&remote,0,FALSE,DUPLICATE_SAME_ACCESS)?remote:nullptr;
}
void Client::CloseRendererHandle(HANDLE remote){
    if(!process_||!remote)return;
    HANDLE local=nullptr;
    if(DuplicateHandle(process_.h,remote,GetCurrentProcess(),&local,0,FALSE,DUPLICATE_SAME_ACCESS|DUPLICATE_CLOSE_SOURCE)&&local)CloseHandle(local);
}
void Client::Stop(){
    if(process_&&platform::windows::widget_snap::peerPid.load()==GetProcessId(process_.h))platform::windows::widget_snap::SetPeerProcess(0);
    if(stop_)SetEvent(stop_.h);
    if(process_&&WaitForSingleObject(process_.h,1200)!=WAIT_OBJECT_0){
        if(job_)TerminateJobObject(job_.h,99);
        WaitForSingleObject(process_.h,1200);
    }
    process_.Reset();job_.Reset();parent_.Reset();command_.Reset();stop_.Reset();
    if(channel_){UnmapViewOfFile(channel_);channel_=nullptr;}
    mapping_.Reset();broken_=false;
}
}