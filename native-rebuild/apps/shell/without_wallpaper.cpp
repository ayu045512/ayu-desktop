// QY: a null lifecycle adapter. No catalog, download, import, playback or wallpaper changes.
#include "apps/shell/wallpaper_session.h"
namespace lume::shell {
struct WallpaperSession::Impl {};
WallpaperSession::WallpaperSession(HINSTANCE,WallpaperSessionOptions,Notify){}
WallpaperSession::~WallpaperSession()=default;
bool WallpaperSession::Restore(){return true;}
void WallpaperSession::SetGameIdle(bool){}
bool WallpaperSession::SetPerformanceSettings(const application_settings::Preferences::PerformanceSettings&){return true;}
bool WallpaperSession::SetBalancedMode(bool){return true;}
void WallpaperSession::HandlePage(const ui::WallpaperPageCommand&,HWND){}
void WallpaperSession::HandleDroppedFiles(std::vector<std::wstring>){}
std::wstring WallpaperSession::State()const{return {};}
bool WallpaperSession::IsOfficialId(std::string_view)const{return false;}
std::wstring WallpaperSession::MediaDirectory()const{return {};}
bool WallpaperSession::HasWork()const{return false;}
void WallpaperSession::Shutdown(){}
}
