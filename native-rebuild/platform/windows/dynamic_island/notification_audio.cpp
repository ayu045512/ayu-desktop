#include "platform/windows/dynamic_island/notification_audio.h"
#include <windows.h>

namespace lume::platform::windows {
// The legacy countdown uses a visual clock and one Windows system sound.
// No audio file is embedded or copied, and no chime plays if dismissed early.
struct NotificationAudio::Impl {
    ULONGLONG start = 0;
    bool active = false;
    mutable bool signaled = false;

    unsigned Position() const {
        if (!active) return 0;
        const auto elapsed = GetTickCount64() - start;
        if (!signaled && elapsed >= 5000 && elapsed < NotificationAudio::DurationMilliseconds) {
            signaled = true;
            MessageBeep(MB_OK);
        }
        return static_cast<unsigned>((std::min)(elapsed, static_cast<ULONGLONG>(NotificationAudio::DurationMilliseconds)));
    }
};
NotificationAudio::NotificationAudio() : impl_(std::make_unique<Impl>()) {}
NotificationAudio::~NotificationAudio() { Stop(); }
bool NotificationAudio::PlayOffWork() {
    Stop();
    impl_->start = GetTickCount64();
    impl_->active = true;
    return true;
}
void NotificationAudio::Stop() { impl_->active=false; impl_->signaled=false; }
bool NotificationAudio::Playing() const {
    return impl_->active && impl_->Position() < DurationMilliseconds;
}
float NotificationAudio::Level() const { return 0.f; }
std::optional<unsigned> NotificationAudio::PositionMilliseconds() const {
    if (!impl_->active) return {};
    return impl_->Position();
}
} // namespace lume::platform::windows
