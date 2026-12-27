#pragma once
#include <atomic>
#include <cstdint>

namespace lume::platform::windows::selection_outline {
enum class Mode : uint8_t { Off=0, Gradient=1, Solid=2 };
struct Settings {
    Mode mode=Mode::Off;
    uint32_t colorA=0x7389ff, colorB=0x21d8c5;
};
inline std::atomic<uint64_t> value{(uint64_t(0x21d8c5)<<24)|0x7389ffu};
inline Settings Get() noexcept {
    const auto packed=value.load(std::memory_order_relaxed);
    return {static_cast<Mode>((packed>>48)&3),static_cast<uint32_t>(packed&0xffffffu),static_cast<uint32_t>((packed>>24)&0xffffffu)};
}
inline void Set(Settings settings) noexcept {
    const auto mode=static_cast<uint8_t>(settings.mode);
    value.store((uint64_t(mode<=2?mode:0)<<48)|(uint64_t(settings.colorB&0xffffffu)<<24)|(settings.colorA&0xffffffu),std::memory_order_relaxed);
}
} // namespace lume::platform::windows::selection_outline
