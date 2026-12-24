#include "platform/windows/taskbar/taskbar_payload.h"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace lume::platform::windows {
namespace {
struct Entry { const wchar_t* file; const char* x64; const char* arm64; };
constexpr Entry Files[] = {
    {L"Assets/SplashScreen.jpeg", "2E18F60892B528DE45B01A79DD07C45CBF5760539663F5FEA74115DEDB137CC4", "2E18F60892B528DE45B01A79DD07C45CBF5760539663F5FEA74115DEDB137CC4"},
    {L"Assets/SplashScreen.scale-400.jpeg", "4C9634AC99EF09BA7A503E269C6FE388323D9C20627E04C5DB339BBF5CA3B738", "4C9634AC99EF09BA7A503E269C6FE388323D9C20627E04C5DB339BBF5CA3B738"},
    {L"ExplorerHooks.dll", "6D58F3C95DF0157AD357AE6954A657DE92CCB7CD0F0589817CC2964BC34CC589", "4204C6AF06BC48B7E4B5FB917C851E68441C9C92C5D64871D6D1CBB6733E574B"},
    {L"ExplorerTAP.dll", "D3A3C5DB371FA1D3AFC2F6C90E33C00297F374B0446A0DBB5F40AEB9CE7C2AA1", "4AE1718C76BC1030D0977291CA45BA5D15F2D698981B6DDDD5AAD4002B28957F"},
    {L"AyuTaskbarCore.exe", "7D09072E68A4DD9D70C01BFD39186A745523466BA9CBE31CFED91E004DD74884", "8720454FBEDAFC0CBA6C44E8D37266D16797F752927B8657FAA7C99E76BC24FF"},
    {L"ProgramLog.dll", "0A15895ED3F9456AF75DC8AD4EC70769429B1734C8C2ECBDACE322C2547C8629", "E2E255126A1D120DDF0160231717E02A1FA6749926617AB0A11863C935D70245"},
    {L"resources.pri", "18E547BCD38F54C8380BAF8A1781347262DDCAC480C6D27D1BFC7489C23257AC", "18E547BCD38F54C8380BAF8A1781347262DDCAC480C6D27D1BFC7489C23257AC"},
    {L"Xaml.dll", "E5BBB0767E5735466F9E13F4C6A441CC50DF891CEB8E39D23B676C676A9511E3", "9B4BC015E4E654E26F5FA8E1E929422B64EB0BF279331EB2F41C4DD88592B6C3"},
    {L"msvcp140.dll", "0F885B509A685D2BBFA652FED26B5FB31D88FBDAB0A978C641D1C7B8AA460AA9", "045FAEAB0B5710816AE160EA20DAE8495FFC11BB51FECA15D22AAF7FF3752CB3"},
    {L"msvcp140_atomic_wait.dll", "640B2AEFCED484D0368EEA5BDD06ADDD0658A3A70A49256E560D6923B404A479", "4384E35592B7BE1F0B80718EBA2F779060D73C3E232EB1BFADF8A4CB9B14601F"},
    {L"vcruntime140.dll", "D5E4D9A3E835FA679450145D6A7D94E36573A509317111904D9B3712C30D9066", "D8A8513921544569837E400D37CC71302819967AE6DEFA932266A7ECB41DBAF9"},
    {L"vcruntime140_1.dll", "1F2D41C4AA5DB0BC33EBF7B66D72943A817D7CE6CBE880502A9403823633093F", nullptr},
    {L"frameworks/VCLibs.appx", "9C17B521F9D690A1F504DA5108ED6EEC5669EB3A8FD1331EEF43E40D84E74283", "C73D0F55DDA331F9DCBEFC99FF5A420B62120773D2917387639382AA478533EE"},
    {L"frameworks/Microsoft.UI.Xaml.2.8.appx", "1421DBA0B7F1DA87E6AD52E17C25D38BCD2159BD7F91C85034CFA837238ABAAA", "052AB1507191902467340A3856BE4A77C3A6AD51A7A33CAE54CC1F5C813E500A"}
};
#if defined(LUME_USE_SIGNED_TASKBAR_PAYLOAD)
#include "signed_taskbar_hashes.h"
#else
constexpr auto ManifestHash = "1BC054719DD06C939E44733EFB5E04188B2ADEFDA514B2E564ADB7DE299FF0D6";
#endif
constexpr auto SettingsHash = "A315CA5250A566015ECCC0FE6D7E21C2B4EF571E70B878667C85F3E6D4054AAA";
const char* ExpectedHash(const Entry& file, bool arm64) {
#if defined(LUME_USE_SIGNED_TASKBAR_PAYLOAD)
    for (const auto& signedFile : SignedFiles)
        if (std::wstring_view{file.file} == signedFile.file) return arm64 ? signedFile.arm64 : signedFile.x64;
#endif
    return arm64 ? file.arm64 : file.x64;
}
bool NoReparse(const std::filesystem::path& path) {
    if (!path.is_absolute()) return false;
    auto current = path.root_path();
    for (const auto& component : path.relative_path()) {
        if (component == L".." || component == L".") return false;
        current /= component;
        const DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return true;
}
bool HashMatches(const std::filesystem::path& path, const char* expected) {
    if (!NoReparse(path)) return false;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto length = input.tellg();
    if (length < 0 || length > 32 * 1024 * 1024) return false;
    input.seekg(0);
    BCRYPT_ALG_HANDLE algorithm = nullptr; BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    DWORD size = 0, copied = 0;
    bool ok = BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&size),
                               sizeof(size), &copied, 0) >= 0;
    std::vector<unsigned char> object(ok ? size : 0);
    if (ok) ok = BCryptCreateHash(algorithm, &hash, object.data(), size, nullptr, 0, 0) >= 0;
    std::array<char, 65536> bytes{};
    while (ok && input) {
        input.read(bytes.data(), bytes.size());
        if (input.gcount() > 0)
            ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(bytes.data()),
                                static_cast<ULONG>(input.gcount()), 0) >= 0;
    }
    if (!input.eof()) ok = false;
    std::array<unsigned char, 32> digest{};
    if (ok) ok = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) return false;
    std::string actual; actual.reserve(64);
    for (const auto value : digest) {
        actual.push_back("0123456789ABCDEF"[value >> 4]);
        actual.push_back("0123456789ABCDEF"[value & 15]);
    }
    return actual == expected;
}
bool StageFile(const std::filesystem::path& source, const std::filesystem::path& target, const char* hash) {
    if (!NoReparse(source) || !NoReparse(target)) return false;
    if (HashMatches(target, hash)) return true;
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    if (error || !NoReparse(target.parent_path())) return false;
    const auto temporary = std::filesystem::path(target.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    if (!NoReparse(temporary) || !CopyFileW(source.c_str(), temporary.c_str(), FALSE)) return false;
    const bool ok = HashMatches(temporary, hash) &&
        MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) DeleteFileW(temporary.c_str());
    return ok;
}
}  // namespace
taskbar::Error VerifyTaskbarPayload(const std::filesystem::path& root, bool arm64) {
    if (root.empty() || !NoReparse(root)) return taskbar::Error::MissingPayload;
    if (!HashMatches(root / L"SHA256SUMS.txt", ManifestHash) ||
        !HashMatches(root / L"settings.json", SettingsHash)) return taskbar::Error::PayloadIntegrity;
    for (const auto& file : Files) {
        const auto hash = ExpectedHash(file, arm64);
        if (hash && !HashMatches(root / (arm64 ? L"arm64" : L"x64") / file.file, hash))
            return taskbar::Error::PayloadIntegrity;
    }
    return taskbar::Error::None;
}
taskbar::Error StageTaskbarPayload(const TaskbarPaths& paths, bool arm64,
                                  const std::atomic_bool& cancel,
                                  std::filesystem::path& executable) {
    if (cancel) return taskbar::Error::Cancelled;
    const auto verified = VerifyTaskbarPayload(paths.payloadRoot, arm64);
    if (verified != taskbar::Error::None) return verified;
    if (paths.cacheRoot.empty() || !NoReparse(paths.cacheRoot)) return taskbar::Error::MissingPayload;
    const auto architecture = arm64 ? L"arm64" : L"x64";
    const auto destination = paths.cacheRoot / L"2026.1" / architecture;
    for (const auto& file : Files) {
        if (cancel) return taskbar::Error::Cancelled;
        const auto hash = ExpectedHash(file, arm64);
        if (!hash) continue;
        if (!StageFile(paths.payloadRoot / architecture / file.file, destination / file.file,
                       hash)) return taskbar::Error::PayloadIntegrity;
    }
    if (!StageFile(paths.payloadRoot / L"settings.json", destination / L"settings.json", SettingsHash))
        return taskbar::Error::PayloadIntegrity;
    executable = destination / L"AyuTaskbarCore.exe";
    return taskbar::Error::None;
}
taskbar::Error StageClassicAccentHook(const TaskbarPaths& paths,const std::atomic_bool& cancel,
                                      std::filesystem::path& library) {
    if(cancel)return taskbar::Error::Cancelled;
    if(!paths.allowSystemEffects||paths.payloadRoot.empty()||paths.cacheRoot.empty()||
       !NoReparse(paths.payloadRoot)||!NoReparse(paths.cacheRoot))return taskbar::Error::MissingPayload;
    if(!HashMatches(paths.payloadRoot/L"SHA256SUMS.txt",ManifestHash))return taskbar::Error::PayloadIntegrity;
    for(const auto& entry:Files)if(std::wstring_view(entry.file)==L"ExplorerHooks.dll"){
        const auto hash=ExpectedHash(entry,false);
        const auto source=paths.payloadRoot/L"x64"/entry.file;
        // Cache a verified copy so an Explorer-owned DLL can never lock the
        // installed application's update directory. No frameworks/core needed.
        const auto target=paths.cacheRoot/L"2026.1"/L"x64"/entry.file;
        if(!hash||!HashMatches(source,hash)||!StageFile(source,target,hash))return taskbar::Error::PayloadIntegrity;
        library=target;return taskbar::Error::None;
    }
    return taskbar::Error::MissingPayload;
}
}  // namespace lume::platform::windows
