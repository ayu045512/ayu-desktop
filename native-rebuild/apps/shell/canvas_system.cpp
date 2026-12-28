#include "platform/windows/widget_ui/visual_frame_timer.h"
#include <winsock2.h>
#include "platform/windows/widget_ui/widget_hover_settings.h"
#include <ws2tcpip.h>
#include "apps/shell/canvas_system.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/material/selection_outline.h"
#include "vendor/nlohmann/json.hpp"
#include <windowsx.h>
#include <shellapi.h>
#include <bluetoothapis.h>
#include <wlanapi.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <iphlpapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <set>
#include <thread>

#pragma comment(lib, "wlanapi.lib")
#pragma comment(lib, "bthprops.lib")
#pragma comment(lib, "dxva2.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace lume::shell {
namespace hover_settings=platform::windows::widget_hover;
namespace {
using Microsoft::WRL::ComPtr;
using platform::windows::VisualFrameTimer;
using platform::windows::VisualAnimationMilliseconds;
using platform::windows::WindowsTheme;
enum class Kind : unsigned {
    Recycle, Bluetooth, Wifi, Volume, Battery, Brightness, Network, Settings,
    Mute, Airplane, Ethernet, Display, Storage, DateTime, Vpn, Hotspot,
    Apps, Accessibility, Notifications, Updates, Power, TaskManager, DeviceManager, Clipboard
};
constexpr std::size_t kCount=24;
constexpr UINT_PTR kTimer=0x7a61, kHoverTimer=0x7a62;
using Slots=std::array<Kind,3>;
constexpr Slots kDefault{Kind::Recycle,Kind::Bluetooth,Kind::Wifi};
constexpr UINT kStyleCommand=0x5310;
struct StyleSize{int width,height;};
struct SystemConfig{
    Slots slots=kDefault;
    std::size_t count=3;
    std::array<StyleSize,3> sizes{{{180,180},{300,220},{420,152}}};
};
constexpr std::array<const wchar_t*,kCount> kLabels{
    L"回收站",L"蓝牙",L"Wi-Fi",L"音量",L"电池",L"亮度",L"网络",L"设置",
    L"静音状态",L"飞行模式",L"有线网络",L"显示分辨率",L"系统盘空间",L"日期时间",L"VPN",L"移动热点",
    L"应用管理",L"辅助功能",L"通知",L"Windows 更新",L"电源和节能",L"任务管理器",L"设备管理器",L"剪贴板"
};
constexpr std::array<const wchar_t*,kCount> kTargets{
    L"shell:RecycleBinFolder",L"ms-settings:bluetooth",L"ms-settings:network-wifi",
    L"ms-settings:sound",L"ms-settings:batterysaver",L"ms-settings:display",
    L"ms-settings:network-status",L"ms-settings:",
    L"ms-settings:sound",L"ms-settings:network-airplanemode",L"ms-settings:network-ethernet",L"ms-settings:display",
    L"ms-settings:storagesense",L"ms-settings:dateandtime",L"ms-settings:network-vpn",L"ms-settings:network-mobilehotspot",
    L"ms-settings:appsfeatures",L"ms-settings:easeofaccess",L"ms-settings:notifications",L"ms-settings:windowsupdate",
    L"ms-settings:powersleep",L"Taskmgr.exe",L"devmgmt.msc",L"ms-settings:clipboard"
};
constexpr std::array<const char*,kCount> kIds{
    "recycle","bluetooth","wifi","volume","battery","brightness","network","settings",
    "mute","airplane","ethernet","display","storage","datetime","vpn","hotspot","apps",
    "accessibility","notifications","updates","power","taskmanager","devicemanager","clipboard"
};
std::size_t Index(Kind k){return static_cast<std::size_t>(k);}
constexpr std::array<const char*,kCount> kLabelsUtf8{
    u8"\u56de\u6536\u7ad9",u8"\u84dd\u7259","Wi-Fi",u8"\u97f3\u91cf",u8"\u7535\u6c60",u8"\u4eae\u5ea6",u8"\u7f51\u7edc",u8"\u8bbe\u7f6e",
    u8"静音状态",u8"飞行模式",u8"有线网络",u8"显示分辨率",u8"系统盘空间",u8"日期时间","VPN",u8"移动热点",
    u8"应用管理",u8"辅助功能",u8"通知",u8"Windows 更新",u8"电源和节能",u8"任务管理器",u8"设备管理器",u8"剪贴板"
};
std::optional<std::size_t> SlotField(const nlohmann::json& fields,const char* key){
    const auto value=fields.find(key);
    if(value==fields.end()||!value->is_number_integer()||*value<0||*value>=3)return {};
    return value->get<std::size_t>();
}
std::optional<Kind> KindField(const nlohmann::json& fields){
    const auto value=fields.find("id");
    if(value==fields.end()||!value->is_string())return {};
    const auto id=value->get_ref<const std::string&>();
    const auto found=std::find_if(kIds.begin(),kIds.end(),[&](const char* v){return id==v;});
    if(found==kIds.end())return {};
    return static_cast<Kind>(found-kIds.begin());
}
// Settings-only shortcuts never pretend to know a Windows feature's state.
const wchar_t* ShortcutCaption(Kind kind){
    switch(kind){
    case Kind::Settings:return L"系统设置";
    case Kind::Airplane:case Kind::Vpn:case Kind::Hotspot:case Kind::Apps:
    case Kind::Accessibility:case Kind::Notifications:case Kind::Updates:case Kind::Clipboard:return L"打开设置";
    case Kind::TaskManager:case Kind::DeviceManager:return L"打开系统工具";
    default:return nullptr;
    }
}
void OpenKind(HWND owner,Kind kind){
    // Use an absolute system image/document path for standard tools, never a
    // current-directory or PATH search. Every other action opens settings.
    if(kind==Kind::TaskManager||kind==Kind::DeviceManager){
        wchar_t directory[MAX_PATH]{};
        const UINT size=GetSystemDirectoryW(directory,MAX_PATH);
        if(!size||size>=MAX_PATH)return;
        const auto target=std::wstring(directory,size)+L"\\"+kTargets[Index(kind)];
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",target.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            MessageBoxW(owner,L"无法打开 Windows 工具，请检查系统权限。",L"系统组件",MB_OK|MB_ICONWARNING);
        return;
    }
    if(reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",kTargets[Index(kind)],nullptr,nullptr,SW_SHOWNORMAL))<=32)
        MessageBoxW(owner,L"无法打开对应系统功能，请检查 Windows 设置。",L"系统组件",MB_OK|MB_ICONWARNING);
}
struct Reading {std::wstring value=L"读取中…";std::wstring extra{};bool recycleHasItems=false;int volumePercent=-1;};
using Readings=std::array<Reading,3>;
Readings Initial(const Slots& slots){
    Readings result;
    for(std::size_t i=0;i<slots.size();++i)if(const auto caption=ShortcutCaption(slots[i]))result[i].value=caption;
    return result;
}
std::wstring DecodeSsid(const DOT11_SSID& ssid){
    if(!ssid.uSSIDLength || ssid.uSSIDLength>DOT11_SSID_MAX_LENGTH)return {};
    const auto* bytes=reinterpret_cast<const char*>(ssid.ucSSID);
    const int count=static_cast<int>(ssid.uSSIDLength);
    UINT cp=CP_UTF8;DWORD flags=MB_ERR_INVALID_CHARS;
    int size=MultiByteToWideChar(cp,flags,bytes,count,nullptr,0);
    if(!size){cp=CP_ACP;flags=0;size=MultiByteToWideChar(cp,flags,bytes,count,nullptr,0);}
    if(!size)return {};
    std::wstring result(static_cast<std::size_t>(size),L'\0');
    if(!MultiByteToWideChar(cp,flags,bytes,count,result.data(),size))return {};
    for(auto& c:result)if(c<0x20||c==0x7f)c=L' ';
    return result;
}
Reading Wifi(){
    HANDLE client=nullptr;DWORD negotiated=0;
    if(WlanOpenHandle(2,nullptr,&negotiated,&client)!=ERROR_SUCCESS)return {L"状态不可用"};
    WLAN_INTERFACE_INFO_LIST* list=nullptr;
    const DWORD status=WlanEnumInterfaces(client,nullptr,&list);
    Reading reading{L"状态不可用"};
    if(status==ERROR_SUCCESS&&list){
        reading.value=list->dwNumberOfItems?L"未连接":L"无 Wi-Fi 适配器";
        for(DWORD i=0;i<list->dwNumberOfItems;++i){
            const auto& iface=list->InterfaceInfo[i];
            if(iface.isState!=wlan_interface_state_connected)continue;
            DWORD size=0;PVOID out=nullptr;WLAN_OPCODE_VALUE_TYPE op{};
            reading={L"已连接 · 名称不可用"};
            if(WlanQueryInterface(client,&iface.InterfaceGuid,wlan_intf_opcode_current_connection,nullptr,&size,&out,&op)==ERROR_SUCCESS&&out&&size>=sizeof(WLAN_CONNECTION_ATTRIBUTES)){
                const auto& a=*static_cast<WLAN_CONNECTION_ATTRIBUTES*>(out);
                auto ssid=DecodeSsid(a.wlanAssociationAttributes.dot11Ssid);
                if(!ssid.empty())reading.value=std::move(ssid);
                const auto quality=a.wlanAssociationAttributes.wlanSignalQuality;
                if(quality<=100)reading.extra=L"信号 "+std::to_wstring(quality)+L"%";
            }
            if(out)WlanFreeMemory(out);
            if(reading.value!=L"已连接 · 名称不可用"||!reading.extra.empty())break;
        }
    }
    if(list)WlanFreeMemory(list);
    WlanCloseHandle(client,nullptr);
    return reading;
}
Reading Bluetooth(){
    BLUETOOTH_FIND_RADIO_PARAMS params{sizeof(params)};
    HANDLE radio=nullptr;
    HBLUETOOTH_RADIO_FIND radios=BluetoothFindFirstRadio(&params,&radio);
    if(!radios)return {GetLastError()==ERROR_NO_MORE_ITEMS?L"无可用适配器":L"状态不可用"};
    std::set<ULONGLONG> seen;
    std::wstring firstName;
    bool complete=true;
    do{
        BLUETOOTH_DEVICE_SEARCH_PARAMS query{};
        query.dwSize=sizeof(query);query.fReturnConnected=TRUE;
        query.fIssueInquiry=FALSE;query.hRadio=radio;
        BLUETOOTH_DEVICE_INFO info{};info.dwSize=sizeof(info);
        auto find=BluetoothFindFirstDevice(&query,&info);
        if(find){
            do{
                if(info.fConnected&&seen.insert(info.Address.ullLong).second&&firstName.empty()){
                    const auto end=std::find(std::begin(info.szName),std::end(info.szName),L'\0');
                    firstName.assign(std::begin(info.szName),end);
                    if(firstName.size()>80)firstName.resize(80);
                    for(auto& ch:firstName)if(ch<0x20||ch==0x7f)ch=L' ';
                }
                info.dwSize=sizeof(info);
            }while(BluetoothFindNextDevice(find,&info));
            if(GetLastError()!=ERROR_NO_MORE_ITEMS)complete=false;
            BluetoothFindDeviceClose(find);
        }else if(GetLastError()!=ERROR_NO_MORE_ITEMS)complete=false;
        CloseHandle(radio);radio=nullptr;
    }while(BluetoothFindNextRadio(radios,&radio));
    if(GetLastError()!=ERROR_NO_MORE_ITEMS)complete=false;
    BluetoothFindRadioClose(radios);
    if(!complete)return {L"状态不可用"};
    // The Win32 Bluetooth APIs enumerate classic Bluetooth, not all LE peripherals.
    if(!firstName.empty()&&seen.size()>1)firstName+=L" +"+std::to_wstring(seen.size()-1);
    return {L"已连接 "+std::to_wstring(seen.size())+L" 台",std::move(firstName)};
}
std::wstring ByteSize(ULONGLONG bytes){
    constexpr const wchar_t* units[]={L"B",L"KiB",L"MiB",L"GiB",L"TiB"};
    double value=static_cast<double>(bytes);unsigned unit=0;
    while(value>=1024&&unit<4){value/=1024;++unit;}
    if(unit==0)return std::to_wstring(bytes)+L" B";
    const auto tenths=static_cast<ULONGLONG>(std::llround(value*10));
    auto text=std::to_wstring(tenths/10);
    if(tenths%10)text+=L"."+std::to_wstring(tenths%10);
    return text+L" "+units[unit];
}
Reading Recycle(){
    SHQUERYRBINFO info{};info.cbSize=sizeof(info);
    if(FAILED(SHQueryRecycleBinW(nullptr,&info))||info.i64NumItems<0)return {L"状态不可用"};
    return {std::to_wstring(info.i64NumItems)+L" 个项目",
        info.i64Size>=0?L"大小 "+ByteSize(static_cast<ULONGLONG>(info.i64Size)):std::wstring{},info.i64NumItems>0};
}
std::wstring Battery(){
    SYSTEM_POWER_STATUS info{};
    if(!GetSystemPowerStatus(&info))return L"状态不可用";
    if(info.BatteryFlag!=255&&(info.BatteryFlag&128))return L"无电池";
    if(info.BatteryLifePercent>100)return L"电量不可用";
    auto reading=std::to_wstring(info.BatteryLifePercent)+L"%";
    if(info.BatteryFlag!=255&&(info.BatteryFlag&8))reading+=L" · 充电";
    else if(info.ACLineStatus==1)reading+=L" · 接电";
    return reading;
}
Reading Volume(bool muteOnly=false){
    ComPtr<IMMDeviceEnumerator> devices;ComPtr<IMMDevice> device;ComPtr<IAudioEndpointVolume> endpoint;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&devices)))
        ||FAILED(devices->GetDefaultAudioEndpoint(eRender,eMultimedia,&device))
        ||FAILED(device->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_INPROC_SERVER,nullptr,reinterpret_cast<void**>(endpoint.GetAddressOf()))))
        return {L"音量不可用"};
    float volume=0;BOOL muted=FALSE;
    const bool muteKnown=SUCCEEDED(endpoint->GetMute(&muted));
    if(muteOnly)return {!muteKnown?L"静音状态不可用":muted?L"已静音":L"未静音"};
    if(FAILED(endpoint->GetMasterVolumeLevelScalar(&volume))||!std::isfinite(volume))return {L"音量不可用"};
    const int percent=static_cast<int>(std::lround(std::clamp(volume,0.f,1.f)*100));
    auto label=std::to_wstring(percent)+L"%";
    if(muteKnown&&muted)label+=L" \u00b7 \u5df2\u9759\u97f3";
    return {std::move(label),{},false,percent};
}
std::wstring Brightness(){
    // Monitor DDC/CI support differs by display. Never fabricate a value.
    const HMONITOR monitor=MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY);
    DWORD count=0;
    if(!monitor||!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor,&count)||!count||count>16)return L"亮度不可读取";
    std::array<PHYSICAL_MONITOR,16> physical{};
    if(!GetPhysicalMonitorsFromHMONITOR(monitor,count,physical.data()))return L"亮度不可读取";
    DWORD minimum=0,current=0,maximum=0;
    const bool ok=GetMonitorBrightness(physical.front().hPhysicalMonitor,&minimum,&current,&maximum)!=FALSE;
    DestroyPhysicalMonitors(count,physical.data());
    if(!ok||maximum<=minimum||current<minimum||current>maximum)return L"亮度不可读取";
    return std::to_wstring(static_cast<int>(std::lround((static_cast<double>(current)-minimum)*100/(maximum-minimum))))+L"% · 主显示器";
}
std::wstring Network(){
    MIB_IF_TABLE2* table=nullptr;
    if(GetIfTable2(&table)!=NO_ERROR||!table)return L"状态不可用";
    bool wifi=false,ethernet=false,any=false;
    for(ULONG i=0;i<table->NumEntries;++i){
        const auto& item=table->Table[i];
        if(item.OperStatus!=IfOperStatusUp||item.Type==IF_TYPE_SOFTWARE_LOOPBACK)continue;
        any=true;
        if(item.Type==IF_TYPE_IEEE80211)wifi=true;
        if(item.Type==IF_TYPE_ETHERNET_CSMACD&&item.InterfaceAndOperStatusFlags.HardwareInterface)ethernet=true;
    }
    FreeMibTable(table);
    if(ethernet&&wifi)return L"有线 + Wi-Fi";
    if(ethernet)return L"有线已连接";
    if(wifi)return L"Wi-Fi 已连接";
    return any?L"其他接口已连接":L"未连接";
}
std::wstring Ethernet(){
    MIB_IF_TABLE2* table=nullptr;
    if(GetIfTable2(&table)!=NO_ERROR||!table)return L"状态不可用";
    bool present=false,connected=false;
    for(ULONG i=0;i<table->NumEntries;++i){
        const auto& item=table->Table[i];
        if(item.Type!=IF_TYPE_ETHERNET_CSMACD||!item.InterfaceAndOperStatusFlags.HardwareInterface)continue;
        present=true;if(item.OperStatus==IfOperStatusUp){connected=true;break;}
    }
    FreeMibTable(table);
    return connected?L"已连接":present?L"未连接":L"无物理有线网卡";
}
std::wstring Display(){
    DEVMODEW mode{};mode.dmSize=sizeof(mode);
    if(!EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&mode)||!mode.dmPelsWidth||!mode.dmPelsHeight)
        return L"分辨率不可用";
    return std::to_wstring(mode.dmPelsWidth)+L"×"+std::to_wstring(mode.dmPelsHeight)+L" · 主屏";
}
std::wstring Storage(){
    wchar_t windows[MAX_PATH]{},volume[MAX_PATH]{};
    const UINT size=GetWindowsDirectoryW(windows,MAX_PATH);
    if(!size||size>=MAX_PATH||!GetVolumePathNameW(windows,volume,MAX_PATH))return L"容量不可用";
    ULARGE_INTEGER available{};
    if(!GetDiskFreeSpaceExW(volume,&available,nullptr,nullptr))return L"容量不可用";
    constexpr auto gib=1024ull*1024*1024, mib=1024ull*1024;
    std::wstring prefix;
    if(volume[0]&&volume[1]==L':')prefix=std::wstring(volume,2)+L" ";
    if(available.QuadPart>=gib)return prefix+std::to_wstring(available.QuadPart/gib)+L" GiB 可用";
    return prefix+std::to_wstring(available.QuadPart/mib)+L" MiB 可用";
}
std::wstring DateTime(){
    SYSTEMTIME now{};GetLocalTime(&now);
    wchar_t value[40]{};
    swprintf_s(value,L"%u/%u %02u:%02u",static_cast<unsigned>(now.wMonth),
        static_cast<unsigned>(now.wDay),static_cast<unsigned>(now.wHour),static_cast<unsigned>(now.wMinute));
    return value;
}
std::wstring Power(){
    SYSTEM_POWER_STATUS info{};
    if(!GetSystemPowerStatus(&info))return L"状态不可用";
    if(info.SystemStatusFlag==1)return L"节电模式";
    if(info.ACLineStatus==1)return L"已接通电源";
    if(info.ACLineStatus==0)return L"未接通电源";
    return L"电源状态不可用";
}
Reading Sample(Kind kind){
    if(const auto caption=ShortcutCaption(kind))return {caption};
    switch(kind){
    case Kind::Recycle:return Recycle();
    case Kind::Bluetooth:return Bluetooth();
    case Kind::Wifi:return Wifi();
    case Kind::Volume:return Volume();
    case Kind::Battery:return {Battery()};
    case Kind::Brightness:return {Brightness()};
    case Kind::Network:return {Network()};
    case Kind::Mute:return Volume(true);
    case Kind::Ethernet:return {Ethernet()};
    case Kind::Display:return {Display()};
    case Kind::Storage:return {Storage()};
    case Kind::DateTime:return {DateTime()};
    case Kind::Power:return {Power()};
    default:break;
    }
    return {L"状态不可用"};
}
// Only changes requested by an explicit click/wheel reach the worker.
enum class Control { ToggleMute, VolumeStep, BrightnessStep, VolumeAbsolute };
bool ApplyControl(Control control,int steps){
    if(control==Control::BrightnessStep){
        const auto monitor=MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY);
        DWORD count=0;
        if(!monitor||!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor,&count)||!count||count>16)return false;
        std::array<PHYSICAL_MONITOR,16> physical{};
        if(!GetPhysicalMonitorsFromHMONITOR(monitor,count,physical.data()))return false;
        DWORD lo=0,cur=0,hi=0;
        const auto handle=physical.front().hPhysicalMonitor;
        bool ok=GetMonitorBrightness(handle,&lo,&cur,&hi)!=FALSE&&hi>lo&&cur>=lo&&cur<=hi;
        if(ok){
            const double delta=static_cast<double>(hi-lo)*.05*steps;
            const auto target=static_cast<DWORD>(std::llround(std::clamp(static_cast<double>(cur)+delta,static_cast<double>(lo),static_cast<double>(hi))));
            ok=SetMonitorBrightness(handle,target)!=FALSE;
        }
        DestroyPhysicalMonitors(count,physical.data());
        return ok;
    }
    ComPtr<IMMDeviceEnumerator> devices;ComPtr<IMMDevice> device;ComPtr<IAudioEndpointVolume> endpoint;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&devices)))||
        FAILED(devices->GetDefaultAudioEndpoint(eRender,eMultimedia,&device))||
        FAILED(device->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_INPROC_SERVER,nullptr,reinterpret_cast<void**>(endpoint.GetAddressOf()))))return false;
    if(control==Control::ToggleMute){
        BOOL mute=FALSE;return SUCCEEDED(endpoint->GetMute(&mute))&&SUCCEEDED(endpoint->SetMute(!mute,nullptr));
    }
    if(control==Control::VolumeAbsolute)
        return SUCCEEDED(endpoint->SetMasterVolumeLevelScalar(static_cast<float>(std::clamp(steps,0,100))/100.f,nullptr));
    float value=0;
    return SUCCEEDED(endpoint->GetMasterVolumeLevelScalar(&value))&&std::isfinite(value)&&
        SUCCEEDED(endpoint->SetMasterVolumeLevelScalar(std::clamp(value+.05f*static_cast<float>(steps),0.f,1.f),nullptr));
}
struct WorkerState{
    std::mutex mutex;std::condition_variable cv;
    bool stopped=false,active=false,dirty=true;
    std::vector<std::pair<Control,int>> controls;
    unsigned long long generation=0,revision=0;
    Slots slots=kDefault;
    std::size_t count=3;
    Readings result=Initial(kDefault);
};
void Worker(std::shared_ptr<WorkerState> state){
    const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    std::unique_lock<std::mutex> lock(state->mutex);
    while(!state->stopped){
        state->cv.wait(lock,[&]{return state->stopped||state->active;});
        if(state->stopped)break;
        const Slots slots=state->slots;const auto generation=state->generation;const auto count=state->count;
        state->dirty=false;
        auto controls=std::move(state->controls);state->controls.clear();
        lock.unlock();
        for(const auto& control:controls){
            {std::lock_guard<std::mutex> guard(state->mutex);if(state->stopped||!state->active||state->generation!=generation)break;}
            ApplyControl(control.first,control.second);
        }
        Readings result;
        // Same feature in more than one slot shares its single status read.
        for(std::size_t i=0;i<count;++i){
            bool copied=false;
            for(std::size_t j=0;j<i;++j)if(slots[i]==slots[j]){result[i]=result[j];copied=true;break;}
            if(!copied){
                {std::lock_guard<std::mutex> guard(state->mutex);if(state->stopped||!state->active||state->generation!=generation)break;}
                try{result[i]=Sample(slots[i]);}catch(...){result[i]={L"状态不可用"};}
            }
        }
        lock.lock();
        if(state->stopped)break;
        if(state->active&&generation==state->generation){
            bool changed=false;
            for(std::size_t i=0;i<count;++i)if(result[i].value!=state->result[i].value||result[i].extra!=state->result[i].extra||result[i].recycleHasItems!=state->result[i].recycleHasItems||result[i].volumePercent!=state->result[i].volumePercent)changed=true;
            if(changed){state->result=std::move(result);++state->revision;}
        }
        state->cv.wait_for(lock,std::chrono::seconds(8),[&]{return state->stopped||!state->active||state->dirty;});
    }
    lock.unlock();
    if(SUCCEEDED(com))CoUninitialize();
}
std::optional<std::size_t> ParseCount(const nlohmann::json& value){
    if(!value.is_number_integer()||value<1||value>3)return {};
    return value.get<std::size_t>();
}
bool ValidSize(int w,int h){return w>=140&&w<=1400&&h>=120&&h<=700;}
SystemConfig LoadConfig(const std::string& path){
    SystemConfig result;std::string value;
    platform::windows::LocalSettingsFileStore files;
    if(path.empty()||!files.ReadBounded(path,1024,value))return result;
    const auto j=nlohmann::json::parse(value,nullptr,false);
    // The original 3-item array is still valid; count and dimensions use defaults.
    const auto slots=j.is_object()?j.find("slots"):j.end();
    const auto* entries=j.is_array()?&j:slots!=j.end()?&*slots:nullptr;
    if(!entries||!entries->is_array()||entries->size()!=3)return result;
    for(std::size_t i=0;i<result.slots.size();++i){
        if(!(*entries)[i].is_string())return {};
        const auto id=(*entries)[i].get<std::string>();
        const auto found=std::find_if(kIds.begin(),kIds.end(),[&](const char* v){return id==v;});
        if(found==kIds.end())return {};
        result.slots[i]=static_cast<Kind>(found-kIds.begin());
    }
    if(j.is_object()){
        if(const auto countValue=j.find("count");countValue!=j.end())if(const auto count=ParseCount(*countValue))result.count=*count;
        if(const auto sizes=j.find("sizes");sizes!=j.end()&&sizes->is_array()&&sizes->size()==3){
            for(std::size_t i=0;i<3;++i){
                const auto& size=(*sizes)[i];
                if(!size.is_array()||size.size()!=2||!size[0].is_number_integer()||!size[1].is_number_integer()||
                    size[0]<140||size[0]>1400||size[1]<120||size[1]>700)continue;
                const int w=size[0].get<int>(),h=size[1].get<int>();
                if(ValidSize(w,h))result.sizes[i]={w,h};
            }
        }
    }
    return result;
}
bool SaveConfig(const std::string& path,const SystemConfig& config){
    if(path.empty())return true;
    platform::windows::LocalSettingsFileStore files;
    nlohmann::json slots=nlohmann::json::array(),sizes=nlohmann::json::array();
    for(const auto kind:config.slots)slots.push_back(kIds[Index(kind)]);
    for(const auto size:config.sizes)sizes.push_back({size.width,size.height});
    const nlohmann::json j{{"slots",std::move(slots)},{"count",config.count},{"sizes",std::move(sizes)}};
    const auto pending=path+".tmp";
    if(files.Write(pending,j.dump())&&files.Rename(pending,path))return true;
    files.Remove(pending);return false;
}
void Icon(WidgetCanvas& c,Kind kind,float cx,float cy,float size,std::uint32_t ink){
    const auto line=[&](float x,float y,float xx,float yy,float thickness=2.f){c.Line(cx+x*size,cy+y*size,cx+xx*size,cy+yy*size,ink,1,thickness*size/30.f);};
    const auto arc=[&](float radius,float thickness,float start,float sweep){c.AnnularSector(cx,cy,radius*size-thickness*size/30.f,radius*size,start,sweep,ink);};
    switch(kind){
    case Kind::Recycle:
        line(-.32f,-.24f,.32f,-.24f);line(-.14f,-.32f,.14f,-.32f);
        line(-.24f,-.23f,-.18f,.28f);line(.24f,-.23f,.18f,.28f);
        line(-.18f,.28f,.18f,.28f);line(-.07f,-.12f,-.05f,.17f);
        line(.07f,-.12f,.05f,.17f);break;
    case Kind::Bluetooth:
        line(0,-.40f,0,.40f);line(0,-.40f,.25f,-.15f);line(.25f,-.15f,-.28f,.28f);
        line(0,.40f,.25f,.16f);line(.25f,.16f,-.28f,-.28f);break;
    case Kind::Wifi:
        // The arcs share an apex below the center, like the system Wi-Fi glyph.
        c.AnnularSector(cx,cy+.30f*size,.55f*size,.61f*size,307,106,ink);
        c.AnnularSector(cx,cy+.30f*size,.37f*size,.43f*size,307,106,ink);
        c.AnnularSector(cx,cy+.30f*size,.19f*size,.25f*size,307,106,ink);
        c.Ellipse({cx-.046f*size,cy+.25f*size,.092f*size,.092f*size},ink);break;
    case Kind::Volume:
        c.Polygon({cx-.35f*size,cy-.13f*size,cx-.18f*size,cy-.13f*size,cx+.02f*size,cy-.32f*size,cx+.02f*size,cy+.32f*size,cx-.18f*size,cy+.13f*size,cx-.35f*size,cy+.13f*size},ink);
        c.AnnularSector(cx-.04f*size,cy,.22f*size,.27f*size,40,100,ink);
        c.AnnularSector(cx-.04f*size,cy,.36f*size,.41f*size,40,100,ink);break;
    case Kind::Battery:
        line(-.35f,-.20f,.27f,-.20f);line(-.35f,.20f,.27f,.20f);
        line(-.35f,-.20f,-.35f,.20f);line(.27f,-.20f,.27f,.20f);
        line(.34f,-.08f,.34f,.08f,3.f);c.Rounded({cx-.26f*size,cy-.11f*size,.40f*size,.22f*size},2,ink);break;
    case Kind::Brightness:{
        arc(.21f,2,0,360);
        constexpr float pi=3.14159265358979323846f;
        for(int i=0;i<8;++i){const float a=static_cast<float>(i)*pi/4.f;line(.28f*std::cos(a),.28f*std::sin(a),.40f*std::cos(a),.40f*std::sin(a));}
        break;}
    case Kind::Network:
        arc(.36f,2,0,360);line(-.34f,0,.34f,0);line(0,-.34f,0,.34f);
        c.AnnularSector(cx-.13f*size,cy,.29f*size,.33f*size,44,92,ink);
        c.AnnularSector(cx+.13f*size,cy,.29f*size,.33f*size,224,92,ink);break;
    case Kind::Settings:{
        arc(.27f,2.3f,0,360);arc(.10f,2.0f,0,360);
        constexpr float pi=3.14159265358979323846f;
        for(int i=0;i<8;++i){const float a=static_cast<float>(i)*pi/4.f;line(.24f*std::cos(a),.24f*std::sin(a),.38f*std::cos(a),.38f*std::sin(a),3.2f);}
        break;}
    case Kind::Mute:
        c.Polygon({cx-.35f*size,cy-.13f*size,cx-.18f*size,cy-.13f*size,cx+.02f*size,cy-.32f*size,cx+.02f*size,cy+.32f*size,cx-.18f*size,cy+.13f*size,cx-.35f*size,cy+.13f*size},ink);
        line(.16f,-.14f,.37f,.14f);line(.37f,-.14f,.16f,.14f);break;
    case Kind::Airplane:
        c.Polygon({cx,cy-.41f*size,cx+.06f*size,cy-.27f*size,cx+.06f*size,cy-.09f*size,cx+.39f*size,cy+.10f*size,
            cx+.39f*size,cy+.19f*size,cx+.06f*size,cy+.085f*size,cx+.06f*size,cy+.25f*size,cx+.16f*size,cy+.34f*size,
            cx+.16f*size,cy+.40f*size,cx,cy+.34f*size,cx-.16f*size,cy+.40f*size,cx-.16f*size,cy+.34f*size,
            cx-.06f*size,cy+.25f*size,cx-.06f*size,cy+.085f*size,cx-.39f*size,cy+.19f*size,cx-.39f*size,cy+.10f*size,
            cx-.06f*size,cy-.09f*size,cx-.06f*size,cy-.27f*size},ink);break;
    case Kind::Ethernet:
        line(-.32f,-.27f,.32f,-.27f);line(-.32f,-.27f,-.32f,.20f);line(.32f,-.27f,.32f,.20f);
        line(-.32f,.20f,-.15f,.20f);line(.32f,.20f,.15f,.20f);
        line(-.15f,.20f,-.15f,.34f);line(.15f,.20f,.15f,.34f);line(-.15f,.34f,.15f,.34f);
        for(float pin:{-.15f,-.05f,.05f,.15f})line(pin,-.16f,pin,.01f);break;
    case Kind::Display:
        line(-.38f,-.28f,.38f,-.28f);line(-.38f,-.28f,-.38f,.19f);line(.38f,-.28f,.38f,.19f);
        line(-.38f,.19f,.38f,.19f);line(0,.19f,0,.34f);line(-.20f,.34f,.20f,.34f);break;
    case Kind::Storage:
        c.Outline({cx-.36f*size,cy-.26f*size,.72f*size,.52f*size},4,ink,ink,1,1.8f);
        line(-.32f,.10f,.32f,.10f);line(.05f,.18f,.24f,.18f);
        c.Ellipse({cx-.25f*size,cy+.15f*size,.06f*size,.06f*size},ink);break;
    case Kind::DateTime:
        arc(.35f,2,0,360);line(0,0,0,-.22f);line(0,0,.17f,.08f);break;
    case Kind::Vpn:
        c.AnnularSector(cx,cy-.11f*size,.17f*size,.24f*size,270,180,ink);
        c.Outline({cx-.28f*size,cy-.08f*size,.56f*size,.39f*size},4,ink,ink,1,2);
        c.Ellipse({cx-.05f*size,cy+.02f*size,.10f*size,.10f*size},ink);line(0,.09f,0,.19f);break;
    case Kind::Hotspot:
        arc(.34f,2,225,90);arc(.34f,2,45,90);arc(.21f,2,225,90);arc(.21f,2,45,90);
        c.Ellipse({cx-.065f*size,cy-.065f*size,.13f*size,.13f*size},ink);break;
    case Kind::Apps:
        for(float dx:{-.32f,.05f})for(float dy:{-.32f,.05f})
            c.Rounded({cx+dx*size,cy+dy*size,.27f*size,.27f*size},2,ink);break;
    case Kind::Accessibility:
        c.Ellipse({cx-.085f*size,cy-.39f*size,.17f*size,.17f*size},ink);
        line(-.33f,-.16f,0,-.09f);line(0,-.09f,.33f,-.16f);line(0,-.09f,0,.12f);
        line(0,.12f,-.20f,.39f);line(0,.12f,.20f,.39f);break;
    case Kind::Notifications:
        line(-.28f,.16f,.28f,.16f);line(-.25f,.16f,-.17f,.03f);line(.25f,.16f,.17f,.03f);
        line(-.17f,.03f,-.17f,-.12f);line(.17f,.03f,.17f,-.12f);
        c.AnnularSector(cx,cy-.12f*size,.15f*size,.21f*size,270,180,ink);
        c.Ellipse({cx-.065f*size,cy+.22f*size,.13f*size,.10f*size},ink);break;
    case Kind::Updates:
        arc(.33f,2.4f,210,145);arc(.33f,2.4f,30,145);
        line(-.06f,-.33f,-.19f,-.19f);line(-.06f,-.33f,-.23f,-.39f);
        line(.06f,.33f,.19f,.19f);line(.06f,.33f,.23f,.39f);break;
    case Kind::Power:
        line(-.16f,-.32f,-.16f,-.10f);line(.16f,-.32f,.16f,-.10f);
        line(-.28f,-.10f,.28f,-.10f);line(-.21f,-.10f,-.21f,.07f);line(.21f,-.10f,.21f,.07f);
        c.AnnularSector(cx,cy+.07f*size,.15f*size,.21f*size,90,180,ink);line(0,.27f,0,.39f);break;
    case Kind::TaskManager:
        line(-.36f,-.31f,-.36f,.31f);line(-.36f,.31f,.36f,.31f);
        line(-.29f,.10f,-.13f,-.09f);line(-.13f,-.09f,.02f,.06f);line(.02f,.06f,.20f,-.24f);line(.20f,-.24f,.34f,-.11f);break;
    case Kind::DeviceManager:
        c.Outline({cx-.29f*size,cy-.29f*size,.58f*size,.58f*size},4,ink,ink,1,1.8f);
        c.Rounded({cx-.14f*size,cy-.14f*size,.28f*size,.28f*size},3,ink);
        for(float pin:{-.16f,0.f,.16f}){line(pin,-.29f,pin,-.40f);line(pin,.29f,pin,.40f);line(-.29f,pin,-.40f,pin);line(.29f,pin,.40f,pin);}break;
    case Kind::Clipboard:
        c.Outline({cx-.28f*size,cy-.28f*size,.56f*size,.63f*size},4,ink,ink,1,1.8f);
        c.Rounded({cx-.15f*size,cy-.36f*size,.30f*size,.15f*size},2,ink);
        line(-.16f,-.10f,.16f,-.10f);line(-.16f,.04f,.16f,.04f);line(-.16f,.18f,.12f,.18f);break;
    }
}
std::wstring FitText(WidgetCanvas& c,std::wstring t,float width,float size){
    if(c.MeasureText(t,size)<=width)return t;
    while(!t.empty()){
        t.pop_back();
        // Do not split UTF-16 surrogate pair.
        if(!t.empty()&&t.back()>=0xd800&&t.back()<=0xdbff)t.pop_back();
        if(c.MeasureText(t+L"…",size)<=width)return t+L"…";
    }
    return {};
}
enum class SlotAction { Open, Clear, Decrease, Increase, ToggleMute, VolumeSlider };
struct ActionButton {
    WidgetRect rect{};
    SlotAction action=SlotAction::Open;
    std::size_t slot=0;
    bool enabled=false;
};
class SystemFeature final : public CanvasFeature {
public:
    explicit SystemFeature(const std::string& path,std::optional<SystemCanvasTestPorts> test=std::nullopt)
        :path_(path.empty()?std::string{}:path+".system-slots"),config_(LoadConfig(path_)),test_(std::move(test)),readings_(InitialReadings()){}
    ~SystemFeature() override {Stop();}
    void Draw(WidgetCanvas& c,float w,float h) override{
        if(!hover_settings::Get(HoverScope()).item)for(std::size_t i=0;i<lift_.size();++i)lift_[i]=Target(i);
        lastWidth_=static_cast<int>(std::lround(w));lastHeight_=static_cast<int>(std::lround(h));
        const auto theme=WindowsTheme();
        const std::uint32_t ink=theme.foreground,secondary=theme.secondary;
        const auto count=config_.count;
        const float margin=std::clamp(std::min(w,h)*.065f,9.f,15.f),gap=5.f,n=static_cast<float>(count);
        const bool rows=count==1?w>=1.45f*h:count==2?w<2.35f*h:(w<250.f||h>w*.85f);
        const float width=std::max(1.f,rows?w-margin*2:(w-margin*2-gap*(n-1))/n);
        const float height=std::max(1.f,rows?(h-margin*2-gap*(n-1))/n:h-margin*2);
        cells_.fill({});buttons_.fill({});
        for(std::size_t i=0;i<count;++i){
            const float x=margin+(rows?0.f:(width+gap)*static_cast<float>(i));
            const float y=margin+(rows?(height+gap)*static_cast<float>(i):0.f);
            cells_[i]={x,y,width,height};
            const Kind kind=config_.slots[i];
            const auto& reading=readings_[i];
            const auto status=(slideAction_==static_cast<int>(i*2+1)&&kind==Kind::Volume)
                ?std::to_wstring(slidePercent_)+L"%":reading.value;
            const bool single=count==1,recycle=kind==Kind::Recycle;
            const bool volume=kind==Kind::Volume,adjust=kind==Kind::Brightness;
            const bool side=rows&&!single;
            // Two controls only when both targets and the status remain spacious.
            const bool pair=(recycle&&single)||(adjust&&(side?width>=210.f:width>=72.f));
            const int actions=pair?2:1;
            const float pad=side?4.f:std::max(3.f,width*.06f),buttonGap=4.f;
            const float buttonHeight=side?std::clamp(height-6.f,18.f,32.f):
                std::clamp(height*.18f,22.f,34.f);
            const float sideWidth=side?(volume?std::clamp(width*.38f,43.f,104.f):pair?70.f:width>=170.f?62.f:width>=115.f?36.f:23.f):0.f;
            const float available=side?sideWidth:width-pad*2;
            const float buttonWidth=std::max(1.f,(available-buttonGap*static_cast<float>(actions-1))/static_cast<float>(actions));
            const float buttonY=side?y+(height-buttonHeight)/2:y+height-buttonHeight-2.f;
            const float buttonX=side?x+width-sideWidth-pad:x+pad;
            WidgetRect body{x+1.f,y+1.f,std::max(1.f,side?buttonX-x-5.f:width-2.f),
                std::max(1.f,side?height-2.f:buttonY-y-7.f)};
            const float lift=lift_[i],amount=hover_settings::ItemAmount(HoverScope(),lift),raise=std::min(2.f,body.height*.06f)*amount,grow=1.f+.09f*amount;
            const float radius=std::clamp(std::min(body.width,body.height)*.13f,3.f,13.f);
            if(lift>.001f&&body.width>4&&body.height>4){
                const WidgetRect panel{body.x,body.y,body.width,body.height};
                c.Rounded({panel.x,panel.y+1.f,panel.width,panel.height},radius,0x091622,.20f*lift);
                c.Rounded(panel,radius,theme.dark?0x9bc5e1:0xeaf7ff,(theme.dark?.21f:.36f)*lift);
                c.Outline({panel.x+.55f,panel.y+.55f,panel.width-1.1f,panel.height-1.1f},std::max(1.f,radius-.55f),0xffffff,0x526778,.6f*lift,1.1f);
                const auto outline=platform::windows::selection_outline::Get();
                if(outline.mode!=platform::windows::selection_outline::Mode::Off){
                    const auto end=outline.mode==platform::windows::selection_outline::Mode::Solid?outline.colorA:outline.colorB;
                    c.Outline({panel.x+1,panel.y+1,panel.width-2,panel.height-2},std::max(1.f,radius-1),outline.colorA,end,.92f*lift,1.4f);
                }
            }
            const std::wstring label=kind==Kind::Bluetooth?L"\u84dd\u7259 \u00b7 \u7ecf\u5178":kLabels[Index(kind)];
            auto textLine=[&](const std::wstring& text,WidgetRect rect,float size,std::uint32_t color,WidgetTextWeight weight,WidgetTextAlign align){
                c.Text(FitText(c,text,std::max(1.f,rect.width-2.f),size),rect,size,color,1,weight,align);
            };
            const bool clipped=c.PushClip(body);
            // Standard cards retain icon + title + status; compact stacked
            // rows reserve the full independent side action before measuring text.
            if((rows&&!recycle)||side){
                const float iconSize=std::max(8.f,std::min({body.width*.22f,body.height*.58f,single?67.f:42.f}));
                const float left=body.x+std::max(2.f,body.width*.035f),tx=left+iconSize+3.f;
                const float tw=std::max(1.f,body.x+body.width-tx-2.f);
                const bool showExtra=count<=2&&!reading.extra.empty()&&body.height>=58.f;
                const float title=std::clamp(body.height*.24f,8.f,single?22.f:16.f);
                const float detail=std::clamp(body.height*.22f,8.f,single?22.f:13.f);
                const float extra=std::clamp(body.height*.17f,8.f,12.f);
                const float stack=title+detail+3.f+(showExtra?extra+2.f:0.f);
                const float top=body.y+std::max(0.f,(body.height-stack)/2)-raise;
                Icon(c,kind,left+iconSize/2,body.y+body.height/2-raise,iconSize*grow,ink);
                textLine(label,{tx,top,tw,title+1},title,ink,WidgetTextWeight::Semibold,WidgetTextAlign::Left);
                textLine(status,{tx,top+title+2,tw,detail+1},detail,secondary,WidgetTextWeight::Medium,WidgetTextAlign::Left);
                if(showExtra)textLine(reading.extra,{tx,top+title+detail+4,tw,extra+1},extra,secondary,WidgetTextWeight::Normal,WidgetTextAlign::Left);
            }else{
                const float title=std::clamp(std::min(body.width*.13f,body.height*.18f),8.f,single?19.f:15.f);
                const float detail=std::clamp(std::min(body.width*.14f,body.height*.18f),8.f,single?23.f:13.f);
                const float extra=std::clamp(body.height*.12f,8.f,13.f);
                const bool showExtra=count<=2&&!reading.extra.empty()&&body.height>=78.f;
                const float reserved=title+detail+(showExtra?extra+2.f:0.f)+9.f;
                const float iconSize=std::max(6.f,std::min({body.width*.44f,body.height*.40f,body.height-reserved-4.f,single?68.f:40.f}));
                const float stack=iconSize+reserved;
                const float top=body.y+std::max(1.f,(body.height-stack)/2)-raise;
                Icon(c,kind,body.x+body.width/2,top+iconSize/2,iconSize*grow,ink);
                textLine(label,{body.x+2,top+iconSize+3,body.width-4,title+1},title,ink,WidgetTextWeight::Semibold,WidgetTextAlign::Center);
                textLine(status,{body.x+2,top+iconSize+title+5,body.width-4,detail+1},detail,secondary,WidgetTextWeight::Medium,WidgetTextAlign::Center);
                if(showExtra)textLine(reading.extra,{body.x+2,top+iconSize+title+detail+7,body.width-4,extra+1},extra,secondary,WidgetTextWeight::Normal,WidgetTextAlign::Center);
            }
            if(clipped)c.PopClip();

            for(int j=0;j<actions;++j){
                const auto pos=i*2+static_cast<std::size_t>(j);
                const WidgetRect rect{buttonX+(buttonWidth+buttonGap)*static_cast<float>(j),buttonY,buttonWidth,buttonHeight};
                SlotAction op=SlotAction::Open;
                std::wstring caption=L"\u6253\u5f00";
                if(kind==Kind::Wifi||kind==Kind::Bluetooth)caption=L"\u8fde\u63a5";
                else if(!recycle)caption=L"\u8bbe\u7f6e";
                if(volume){op=SlotAction::VolumeSlider;caption=L"";}
                else if(pair&&adjust){op=j?SlotAction::Increase:SlotAction::Decrease;caption=j?L"+":L"\u2212";}
                else if(recycle&&j==1){op=SlotAction::Clear;caption=L"\u6e05\u7a7a";}
                else if(kind==Kind::Mute){op=SlotAction::ToggleMute;caption=L"\u5207\u6362";}
                const bool enabled=op==SlotAction::Clear?reading.recycleHasItems:op==SlotAction::VolumeSlider?reading.volumePercent>=0:true;
                buttons_[pos]={rect,op,i,enabled};
                const int actionId=static_cast<int>(pos)+1;
                const bool hot=hoverAction_==actionId,down=pressedAction_==actionId;
                const float opacity=enabled?1.f:.43f;
                const float corner=std::min(8.f,buttonHeight*.28f);
                const bool direct=op==SlotAction::Decrease||op==SlotAction::Increase||op==SlotAction::ToggleMute;
                c.Rounded(rect,corner,theme.dark?0xb0d6f2:0x426786,(down?.36f:hot?.29f:.15f)*opacity);
                c.Outline({rect.x+.5f,rect.y+.5f,rect.width-1,rect.height-1},corner,0xffffff,0x7292ac,(hot?.70f:.47f)*opacity,1.f);
                if(op==SlotAction::VolumeSlider){
                    const float left=rect.x+SliderInset(rect),right=rect.x+rect.width-SliderInset(rect);
                    const float cy=rect.y+rect.height/2,span=std::max(1.f,right-left);
                    const int shown=slideAction_==actionId?slidePercent_:reading.volumePercent;
                    const float value=static_cast<float>(std::clamp(shown,0,100))/100.f;
                    const float thumb=left+span*value,sz=std::clamp(rect.height*.35f,5.f,10.f);
                    c.Rounded({left,cy-2.f,span,4.f},2.f,secondary,.38f*opacity);
                    if(shown>=0&&thumb>left)c.Rounded({left,cy-2.f,thumb-left,4.f},2.f,0x398ee8,opacity);
                    if(shown>=0){
                        c.Ellipse({thumb-sz/2,cy-sz/2,sz,sz},theme.dark?0xe8f6ff:0x2462a6,opacity);
                    }
                    continue;
                }
                const auto color=op==SlotAction::Clear?(theme.dark?0xffa397:0xa9342e):ink;
                if(rect.width<31.f&&!direct){
                    const float cx=rect.x+rect.width/2,cy=rect.y+rect.height/2;
                    c.Line(cx-2,cy-4,cx+3,cy,color,opacity,1.5f);c.Line(cx+3,cy,cx-2,cy+4,color,opacity,1.5f);
                }else c.Text(FitText(c,caption,rect.width-4,std::clamp(buttonHeight*.43f,9.f,15.f)),
                    {rect.x+2,rect.y+1,rect.width-4,rect.height-2},std::clamp(buttonHeight*.43f,9.f,15.f),color,opacity,WidgetTextWeight::Medium,WidgetTextAlign::Center);
            }
        }
    }

    bool InteractiveAt(float x,float y) override{return Hit(x,y)>=0;}
    bool DragBodyAt(float x,float y) override{
        const int action=HitButton(x,y);
        // Ordinary click-to-open controls can become a native component move;
        // the continuous volume slider keeps exclusive pointer handling.
        return Hit(x,y)>=0&&(!action||buttons_[static_cast<std::size_t>(action-1)].action!=SlotAction::VolumeSlider);
    }
    void Running(HWND hwnd,bool on) override{
        if(!on){Stop();return;}
        if(hwnd_==hwnd&&worker_)return;
        if(suspendedForHost_&&worker_){
            hwnd_=hwnd;suspendedForHost_=false;seenRevision_=0;
            {std::lock_guard<std::mutex> lock(worker_->mutex);++worker_->generation;worker_->active=visible_;
             worker_->slots=config_.slots;worker_->count=config_.count;worker_->dirty=true;worker_->controls.clear();}
            worker_->cv.notify_one();Paint();if(visible_&&hwnd_)SetTimer(hwnd_,kTimer,1000,nullptr);return;
        }
        Stop();hwnd_=hwnd;
        // NativeWidgetWindow paints before its owner starts the feature.
        // Stop() invalidates old action rectangles; repaint immediately so
        // the first displayed button matches its hit rectangle on a cold
        // start, even if the asynchronous sampler takes seconds.
        Paint();
        if(test_)return; // isolated fixture must not query live Windows state
        worker_=std::make_shared<WorkerState>();
        worker_->slots=config_.slots;worker_->count=config_.count;worker_->result=readings_;worker_->active=visible_;
        try{std::thread(Worker,worker_).detach();}
        catch(...){worker_.reset();}
        if(visible_&&hwnd_&&worker_)SetTimer(hwnd_,kTimer,1000,nullptr);
    }
    void SuspendHost(HWND)override{
        if(hwnd_){if(IsWindow(hwnd_)){KillTimer(hwnd_,kTimer);hoverFrames_.Stop();if(GetCapture()==hwnd_)ReleaseCapture();}}
        hwnd_=nullptr;visible_=false;suspendedForHost_=true;hover_=pressed_=-1;hoverAction_=pressedAction_=0;
        slideAction_=0;slidePercent_=-1;buttons_.fill({});lift_.fill(0);hoverTick_=0;
        // Keep the existing sampler paused across a shell replacement. A slow
        // driver query may finish, but no new sampler or control operation starts.
        if(worker_){std::lock_guard<std::mutex> lock(worker_->mutex);++worker_->generation;worker_->active=false;
            worker_->controls.clear();worker_->dirty=true;worker_->cv.notify_one();}
    }
    void Visible(bool on) override{
        visible_=on;
        if(worker_){
            {std::lock_guard<std::mutex> lock(worker_->mutex);if(worker_->active!=on)++worker_->generation;if(!on)worker_->controls.clear();worker_->active=on;worker_->dirty=true;}
            worker_->cv.notify_one();
        }
        if(hwnd_){
            if(on&&worker_)SetTimer(hwnd_,kTimer,1000,nullptr);
            else {KillTimer(hwnd_,kTimer);hoverFrames_.Stop();}
        }
        if(!on){hover_=pressed_=-1;hoverAction_=pressedAction_=0;slideAction_=0;slidePercent_=-1;lift_.fill(0);hoverTick_=0;}
    }
    std::optional<LRESULT> Event(HWND hwnd,UINT message,WPARAM w,LPARAM l) override{
        if(message==WM_TIMER&&w==kHoverTimer){
            const auto frameDone=hoverFrames_.FinishFrame();if(hoverFrames_.Active())StepHover(hwnd);
            return 0;
        }
        if(message==WM_TIMER&&w==kTimer){
            if(worker_&&visible_){
                bool changed=false;
                {std::lock_guard<std::mutex> lock(worker_->mutex);
                 if(seenRevision_!=worker_->revision){readings_=worker_->result;seenRevision_=worker_->revision;changed=true;}}
                if(changed)Paint();
            }
            return 0;
        }
        if(message==WM_TIMECHANGE||message==WM_POWERBROADCAST||message==WM_SETTINGCHANGE){
            Request();return {};
        }
        const auto coordinates=[&]{
            const UINT queried=GetDpiForWindow(hwnd);const UINT dpi=queried?queried:96u;
            return std::pair<float,float>{static_cast<float>(GET_X_LPARAM(l))*96.f/dpi,static_cast<float>(GET_Y_LPARAM(l))*96.f/dpi};
        };
        const auto hit=[&]{const auto [x,y]=coordinates();return Hit(x,y);};
        const auto buttonHit=[&]{const auto [x,y]=coordinates();return HitButton(x,y);};
        const auto moved=[&]{
            return std::abs(GET_X_LPARAM(l)-pressPoint_.x)>=std::max(1,GetSystemMetrics(SM_CXDRAG))||
                   std::abs(GET_Y_LPARAM(l)-pressPoint_.y)>=std::max(1,GetSystemMetrics(SM_CYDRAG));
        };
        if(test_&&test_->trace&&(message==WM_LBUTTONDOWN||message==WM_LBUTTONUP)){
            const auto [x,y]=coordinates();
            test_->trace(message,x,y,hit(),buttonHit(),pressed_,pressedAction_);
        }
        if(message==WM_MOUSEMOVE){
            if(slideAction_){
                if(w&MK_LBUTTON){const auto [x,y]=coordinates();(void)y;UpdateSlider(x);return 0;}
                slideAction_=0;slidePercent_=-1;Paint();
            }
            // If locked, NativeWidgetWindow deliberately does not move the
            // card. A held-and-moved ordinary control must still not fire.
            if((pressed_>=0||pressedAction_)&&(!(w&MK_LBUTTON)||moved())){
                pressed_=-1;pressedAction_=0;
                if(GetCapture()==hwnd)ReleaseCapture();
                AnimateHover(hwnd);
            }
            const int action=buttonHit(),next=action?-1:hit();
            if(next!=hover_||action!=hoverAction_){hover_=next;hoverAction_=action;AnimateHover(hwnd);}
            // Allow the existing NativeWidgetWindow hover/close handling as well.
            return {};
        }
        if(message==WM_MOUSELEAVE){
            const bool changed=hover_>=0||hoverAction_||pressedAction_||slideAction_;
            slideAction_=0;slidePercent_=-1;
            hover_=-1;hoverAction_=0;
            // The passive desktop HWND does not need (and may not obtain)
            // foreground capture for independent buttons. Leaving cancels.
            pressedAction_=0;
            if(GetCapture()!=hwnd)pressed_=-1;
            if(changed)AnimateHover(hwnd);
            return {};
        }
        if(message==WM_SETCURSOR&&LOWORD(l)==HTCLIENT){
            POINT pt{};if(GetCursorPos(&pt)&&ScreenToClient(hwnd,&pt)){const auto dpi=GetDpiForWindow(hwnd);
                if(Hit(static_cast<float>(pt.x)*96.f/(dpi?dpi:96u),static_cast<float>(pt.y)*96.f/(dpi?dpi:96u))>=0){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}}
        }
        if(message==WM_MOUSEWHEEL){
            POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ScreenToClient(hwnd,&pt);
            const auto actualDpi=GetDpiForWindow(hwnd);const auto dpi=actualDpi?actualDpi:96u;
            const int cell=Hit(static_cast<float>(pt.x)*96.f/dpi,static_cast<float>(pt.y)*96.f/dpi);
            if(cell>=0){
                const auto kind=config_.slots[static_cast<std::size_t>(cell)];
                if(kind==Kind::Volume||kind==Kind::Brightness){
                    const int steps=GET_WHEEL_DELTA_WPARAM(w)/WHEEL_DELTA;
                    if(steps)ControlKind(kind,steps);
                    return 0;
                }
            }
            return {};
        }
        if(message==WM_LBUTTONDOWN||message==WM_LBUTTONDBLCLK){
            pressPoint_={GET_X_LPARAM(l),GET_Y_LPARAM(l)};pressDouble_=message==WM_LBUTTONDBLCLK;
            const int action=buttonHit();
            if(action&&buttons_[static_cast<std::size_t>(action-1)].action==SlotAction::VolumeSlider){
                const auto button=buttons_[static_cast<std::size_t>(action-1)];
                if(button.enabled){slideAction_=action;slidePercent_=-1;hoverAction_=action;
                    const auto [x,y]=coordinates();(void)y;UpdateSlider(x);}
                return 0;
            }
            if(action){
                hover_=-1;hoverAction_=action;pressedAction_=buttons_[static_cast<std::size_t>(action-1)].enabled?action:0;
                // On a no-activate desktop HWND foreground capture may be
                // refused. A matched in-window button release needs no capture.
                pressed_=-1;
                AnimateHover(hwnd);return 0; // Disabled Clear does not open the bin.
            }
            const int cell=hit();if(cell<0)return {};
            pressed_=cell;hover_=cell;if(!test_)SetCapture(hwnd);AnimateHover(hwnd);return 0;
        }
        if(message==WM_LBUTTONUP&&slideAction_){
            const auto [x,y]=coordinates();(void)y;UpdateSlider(x);
            slideAction_=0;slidePercent_=-1;Paint();return 0;
        }
        if(message==WM_LBUTTONUP&&pressedAction_){
            const int action=pressedAction_,to=buttonHit();
            pressedAction_=0;hoverAction_=to;
            if(GetCapture()==hwnd)ReleaseCapture();
            if(action==to&&!moved()){
                const auto button=buttons_[static_cast<std::size_t>(action-1)];
                if(button.enabled&&button.slot<config_.count){
                    const auto kind=config_.slots[button.slot];
                    // A system-settings arrow is an opener, not a quick
                    // control. It uses the second release of a double-click,
                    // whereas explicit quick controls retain a single click.
                    switch(button.action){
                    case SlotAction::Open:if(kind==Kind::Recycle?!pressDouble_:pressDouble_)Open(hwnd,kind);break;
                    case SlotAction::Clear:if(!pressDouble_)ConfirmClear(hwnd);break;
                    case SlotAction::Decrease:if(!pressDouble_)ControlKind(kind,-1);break;
                    case SlotAction::Increase:if(!pressDouble_)ControlKind(kind,1);break;
                    case SlotAction::ToggleMute:if(!pressDouble_)ControlKind(kind,0);break;
                    case SlotAction::VolumeSlider:break;
                    }
                }
            }
            AnimateHover(hwnd);return 0;
        }
        if(message==WM_LBUTTONUP&&pressed_>=0){
            const int from=pressed_,to=hit();pressed_=-1;hover_=to;
            if(GetCapture()==hwnd)ReleaseCapture();
            if(from==to&&!buttonHit()&&!moved()&&pressDouble_){const auto kind=config_.slots[static_cast<std::size_t>(to)];if(kind==Kind::Mute)ControlKind(kind,0);else Open(hwnd,kind);}
            // Slot ordering remains in settings; dragging the desktop surface
            // is reserved for moving the component, never changing functions.
            AnimateHover(hwnd);return 0;
        }
        if(message==WM_CAPTURECHANGED&&(pressed_>=0||pressedAction_||slideAction_)){pressed_=-1;pressedAction_=0;slideAction_=0;slidePercent_=-1;AnimateHover(hwnd);}
        return {};
    }
    UINT Menu(HWND owner,POINT point)override{
        const bool locked=host_.locked&&host_.locked();
        return LumeWidgetMenu::ShowCanvasStyle(owner,point,locked,
            {L"\u5355\u9879\u663e\u793a",L"\u53cc\u9879\u663e\u793a",L"\u4e09\u9879\u663e\u793a"},
            static_cast<int>(config_.count)-1,kStyleCommand+1);
    }
    void Command(UINT command)override{
        if(command>kStyleCommand&&command<=kStyleCommand+3)SetCount(command-kStyleCommand);
    }
    nlohmann::json Settings()const override{
        nlohmann::json slots=nlohmann::json::array(),choices=nlohmann::json::array();
        for(const auto kind:config_.slots)slots.push_back(kIds[Index(kind)]);
        for(std::size_t i=0;i<kCount;++i)choices.push_back({{"id",kIds[i]},{"label",kLabelsUtf8[i]}});
        return {{"slots",std::move(slots)},{"choices",std::move(choices)},{"count",config_.count}};
    }
    bool HandleSetting(const std::string& action,const nlohmann::json& fields,HWND)override{
        if(!fields.is_object())return false;
        if(action=="setCount"){
            if(fields.size()!=1)return false;
            const auto value=fields.find("count");
            if(value==fields.end())return false;
            const auto count=ParseCount(*value);
            return count&&SetCount(*count);
        }
        auto next=config_.slots;
        if(action=="select"){
            if(fields.size()!=2)return false;
            const auto slot=SlotField(fields,"slot");const auto kind=KindField(fields);
            if(!slot||!kind||*slot>=config_.count)return false;
            next[*slot]=*kind;
        }else if(action=="swap"){
            if(fields.size()!=2)return false;
            const auto from=SlotField(fields,"from"),to=SlotField(fields,"to");
            if(!from||!to||*from>=config_.count||*to>=config_.count)return false;
            std::swap(next[*from],next[*to]);
        }else if(action=="reset"){
            if(!fields.empty())return false;
            next=kDefault;
        }else return false;
        return Apply(next);
    }
private:
    Readings InitialReadings()const{
        auto result=Initial(config_.slots);
        if(test_)for(std::size_t i=0;i<config_.slots.size();++i){
            // Synthetic, bounded display values only for the explicit test
            // factory. No system query and no real actions in this fixture.
            if(config_.slots[i]==Kind::Recycle)result[i]={test_->recycleHasItems?L"6 个项目":L"0 个项目",
                test_->recycleHasItems?L"大小 2.5 MiB":L"大小 0 B",test_->recycleHasItems};
            else if(config_.slots[i]==Kind::Wifi)result[i]={L"FixtureNet",L"信号 78%"};
            else if(config_.slots[i]==Kind::Volume)result[i]={L"42%",{},false,42};
            else if(config_.slots[i]==Kind::Bluetooth)result[i]={L"已连接 1 台",L"Fixture Headset"};
        }
        return result;
    }
    static float SliderInset(const WidgetRect& rect){return std::clamp(rect.width*.10f,5.f,9.f);}
    void UpdateSlider(float x){
        if(slideAction_<=0||static_cast<std::size_t>(slideAction_)>buttons_.size())return;
        const auto button=buttons_[static_cast<std::size_t>(slideAction_-1)];
        if(button.action!=SlotAction::VolumeSlider||!button.enabled)return;
        const float inset=SliderInset(button.rect);
        const int value=static_cast<int>(std::lround(std::clamp((x-button.rect.x-inset)/std::max(1.f,button.rect.width-2*inset),0.f,1.f)*100));
        if(value==slidePercent_)return;
        slidePercent_=value;
        if(test_){if(test_->control)test_->control("volume-absolute",value);Paint();return;}
        if(worker_){
            {std::lock_guard<std::mutex> lock(worker_->mutex);
             // Coalesce pending absolute values during a drag; never fill the
             // action queue with out-of-date intermediate slider positions.
             auto& controls=worker_->controls;
             if(!controls.empty()&&controls.back().first==Control::VolumeAbsolute)controls.back().second=value;
             else if(controls.size()<16)controls.emplace_back(Control::VolumeAbsolute,value);
             worker_->dirty=true;}
            worker_->cv.notify_one();
        }
        Paint();
    }
    void ControlKind(Kind kind,int steps){
        if(test_){if(test_->control)test_->control(kIds[Index(kind)],steps);return;}
        if(!worker_)return;
        const auto action=kind==Kind::Mute?Control::ToggleMute:kind==Kind::Volume?Control::VolumeStep:Control::BrightnessStep;
        {std::lock_guard<std::mutex> lock(worker_->mutex);
         if(worker_->controls.size()<16)worker_->controls.emplace_back(action,std::clamp(steps,-5,5));
         worker_->dirty=true;}
        worker_->cv.notify_one();
    }
    void Open(HWND owner,Kind kind){
        if(test_){if(test_->open)test_->open(kIds[Index(kind)]);return;}
        OpenKind(owner,kind);
    }
    int HitButton(float x,float y)const{
        for(std::size_t i=0;i<buttons_.size();++i){
            const auto& r=buttons_[i].rect;
            if(x>=r.x&&x<r.x+r.width&&y>=r.y&&y<r.y+r.height)return static_cast<int>(i)+1;
        }
        return 0;
    }
    void ConfirmClear(HWND owner){
        // Permanent deletion is never an implicit click through the widget,
        // action request, startup step, or worker task. Only a click/release
        // on the visible Clear button followed by an explicit Yes may do it.
        if(config_.count!=1||config_.slots[0]!=Kind::Recycle||!readings_[0].recycleHasItems)return;
        if(test_){
            if(test_->confirmClear&&test_->confirmClear()&&test_->clear)test_->clear();
            return;
        }
        if(MessageBoxW(owner,L"将永久清空所有磁盘回收站内的文件，无法通过回收站恢复。确定清空吗？",
            L"确认清空回收站",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2|MB_SETFOREGROUND)!=IDYES)return;
        const HRESULT result=SHEmptyRecycleBinW(owner,nullptr,SHERB_NOCONFIRMATION);
        if(FAILED(result)&&result!=HRESULT_FROM_WIN32(ERROR_CANCELLED))
            MessageBoxW(owner,L"清空回收站未成功，请检查 Windows 权限或稍后重试。",L"阿虞桌面",MB_OK|MB_ICONWARNING);
        Request();
    }
    int Hit(float x,float y)const{
        for(std::size_t i=0;i<config_.count;++i){const auto& r=cells_[i];
            if(x>=r.x&&x<r.x+r.width&&y>=r.y&&y<r.y+r.height)return static_cast<int>(i);}
        return -1;
    }
    uint32_t HoverScope()const{return host_.hoverScope?host_.hoverScope:platform::windows::glass_scope::CanvasSystem;}
    float Target(std::size_t slot)const{
        if(slot>=config_.count)return 0;
        const auto index=static_cast<int>(slot);
        return pressed_==index?.35f:hover_==index?1.f:0.f;
    }
    void AnimateHover(HWND hwnd){
        if(!hover_settings::Get(HoverScope()).item||!visible_||!hwnd||(!hoverTick_&&!hoverFrames_.Start(hwnd,kHoverTimer,16))){
            if(hwnd)hoverFrames_.Stop();
            for(std::size_t i=0;i<lift_.size();++i)lift_[i]=Target(i);
            hoverTick_=0;Paint();return;
        }
        if(!hoverTick_)hoverTick_=VisualAnimationMilliseconds();
        StepHover(hwnd);
    }
    void StepHover(HWND /*hwnd*/){
        if(!visible_){hoverFrames_.Stop();hoverTick_=0;return;}
        if(!hover_settings::Get(HoverScope()).item){hoverFrames_.Stop();hoverTick_=0;for(std::size_t i=0;i<lift_.size();++i)lift_[i]=Target(i);Paint();return;}
        const auto now=VisualAnimationMilliseconds();
        const auto elapsed=std::clamp(now-hoverTick_,.5,48.);
        hoverTick_=now;
        const float mix=1.f-std::exp(-static_cast<float>(elapsed)/40.f*hover_settings::Rate(HoverScope()));
        bool moving=false;
        for(std::size_t i=0;i<lift_.size();++i){
            const float end=Target(i);
            lift_[i]+=(end-lift_[i])*mix;
            if(std::abs(end-lift_[i])<.018f)lift_[i]=end;
            else moving=true;
        }
        Paint();
        if(!moving){hoverFrames_.Stop();hoverTick_=0;}
    }
    void Paint(){if(host_.repaint)host_.repaint();}
    void Request(){
        if(!worker_)return;
        {std::lock_guard<std::mutex> lock(worker_->mutex);worker_->dirty=true;}
        worker_->cv.notify_one();
    }
    void Stop(){
        suspendedForHost_=false;if(hwnd_){KillTimer(hwnd_,kTimer);hoverFrames_.Stop();}
        hwnd_=nullptr;hover_=pressed_=-1;hoverAction_=pressedAction_=0;slideAction_=0;slidePercent_=-1;buttons_.fill({});lift_.fill(0);hoverTick_=0;
        if(worker_){
            {std::lock_guard<std::mutex> lock(worker_->mutex);worker_->stopped=true;worker_->active=false;}
            worker_->cv.notify_one();
            // A synchronous local driver query may still be finishing. The worker
            // owns only its shared state, never the feature, callback or HWND.
            worker_.reset();
        }
        seenRevision_=0;
    }
    void Adopt(const SystemConfig& next){
        const bool countChanged=config_.count!=next.count;
        if(pressedAction_&&hwnd_&&GetCapture()==hwnd_)ReleaseCapture();
        hoverAction_=pressedAction_=0;slideAction_=0;slidePercent_=-1;buttons_.fill({});
        config_=next;readings_=InitialReadings();
        if(countChanged){
            // Style shape may change while the mouse is down. No stale slot
            // should be activated, dragged or sampled after the change.
            if(hwnd_&&GetCapture()==hwnd_)ReleaseCapture();
            if(hwnd_)hoverFrames_.Stop();
            hover_=pressed_=-1;lift_.fill(0);hoverTick_=0;cells_.fill({});
            lastWidth_=lastHeight_=0;
        }
        if(worker_){
            {std::lock_guard<std::mutex> lock(worker_->mutex);worker_->slots=config_.slots;worker_->count=config_.count;worker_->result=readings_;worker_->controls.clear();++worker_->generation;++worker_->revision;worker_->dirty=true;}
            worker_->cv.notify_one();
        }
    }
    bool Apply(const Slots& next){
        if(next==config_.slots)return true;
        auto updated=config_;updated.slots=next;
        if(!SaveConfig(path_,updated))return false;
        Adopt(updated);Paint();if(host_.notify)host_.notify();
        return true;
    }
    bool SetCount(std::size_t count){
        if(count<1||count>3)return false;
        if(count==config_.count)return true;
        const auto previous=config_;
        auto next=config_;
        if(hwnd_&&ValidSize(lastWidth_,lastHeight_))next.sizes[config_.count-1]={lastWidth_,lastHeight_};
        next.count=count;
        if(!SaveConfig(path_,next))return false;
        Adopt(next);
        const auto size=config_.sizes[count-1];
        if(host_.resize&&!host_.resize(size.width,size.height)){
            // Geometry apply is already transactional on the host. Preserve
            // the previous style too if the associated resize fails.
            if(SaveConfig(path_,previous))Adopt(previous);
            Paint();if(host_.notify)host_.notify();
            return false;
        }
        Paint();if(host_.notify)host_.notify();
        return true;
    }
    std::string path_;
    SystemConfig config_;
    int lastWidth_=0,lastHeight_=0;
    std::optional<SystemCanvasTestPorts> test_;
    Readings readings_;
    std::array<WidgetRect,3> cells_{};
    std::array<ActionButton,6> buttons_{};
    int hoverAction_=0,pressedAction_=0,slideAction_=0,slidePercent_=-1;
    POINT pressPoint_{};bool pressDouble_=false;
    std::array<float,3> lift_{};
    VisualFrameTimer hoverFrames_;double hoverTick_=0;
    std::shared_ptr<WorkerState> worker_;
    HWND hwnd_=nullptr;
    bool visible_=false,suspendedForHost_=false;
    int hover_=-1,pressed_=-1;
    unsigned long long seenRevision_=0;
};
}
std::unique_ptr<CanvasFeature> MakeSystemCanvasFeature(const std::string& path){return std::make_unique<SystemFeature>(path);}
std::unique_ptr<CanvasFeature> MakeSystemCanvasFeatureForTest(const std::string& path,SystemCanvasTestPorts ports){
    return std::make_unique<SystemFeature>(path,std::move(ports));
}
}


