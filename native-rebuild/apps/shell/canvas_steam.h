#pragma once
#include "apps/shell/canvas_feature.h"
#include "apps/shell/online_game_cover.h"
namespace lume::shell {
std::unique_ptr<CanvasFeature> MakeSteamCanvasFeature(const std::string& path);
std::unique_ptr<CanvasFeature> MakeSteamCanvasFeatureForTest(const std::string& path,std::function<std::wstring(HWND)> picker={},std::function<std::wstring(HWND)> programPicker={},std::function<std::wstring(HWND)> folderPicker={},std::function<void(const std::string&)> launch={},online_game_cover::Transport onlineFixture={},bool failGameWriteForTest=false,std::wstring downloadsForTest={});
std::unique_ptr<CanvasFeature> MakeGameCoverCanvasFeature(const std::string& path);
std::unique_ptr<CanvasFeature> MakeGameCoverCanvasFeatureForTest(const std::string& path,std::function<void(const std::string&)> launch,std::function<std::wstring(HWND)> pickCover={},std::function<std::wstring(HWND)> pickProgram={},std::function<std::wstring(HWND)> pickFolder={},online_game_cover::Transport onlineFixture={},bool failGameWriteForTest=false,std::wstring downloadsForTest={});
}