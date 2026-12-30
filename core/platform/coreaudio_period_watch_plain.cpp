// Plain implementation of CoreAudioPeriodWatch: no device watcher, the frame
// count stays at the value the audio stream was opened with.
#include <platform/coreaudio_period_watch.h>

#include <atomic>
#include <string>

struct CoreAudioPeriodWatch::Impl {
    std::atomic<unsigned int> currentFrames{0};
};

CoreAudioPeriodWatch::CoreAudioPeriodWatch() : impl(new Impl()) {}

CoreAudioPeriodWatch::~CoreAudioPeriodWatch() {
    delete impl;
}

void CoreAudioPeriodWatch::start(const std::string& rtDeviceName, bool isDefaultOutput, unsigned int negotiatedFrames) {
    (void)rtDeviceName;
    (void)isDefaultOutput;
    impl->currentFrames.store(negotiatedFrames, std::memory_order_relaxed);
}

void CoreAudioPeriodWatch::stop() {
    impl->currentFrames.store(0, std::memory_order_relaxed);
}

unsigned int CoreAudioPeriodWatch::frames() const {
    return impl->currentFrames.load(std::memory_order_relaxed);
}
