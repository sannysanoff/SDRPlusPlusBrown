#pragma once

#include <string>

// RtAudio's CoreAudio backend caches stream_.bufferSize at openStream() time
// and passes that stale frame count to the user callback even if another client
// changes kAudioDevicePropertyBufferFrameSize on the shared HAL device, while
// only copying mDataByteSize bytes to CoreAudio (dropping the remaining frames).
// Watch the HAL device's actual buffer frame size so the callback consumes the
// exact number of frames CoreAudio will actually play.
class CoreAudioPeriodWatch {
public:
    CoreAudioPeriodWatch();
    ~CoreAudioPeriodWatch();

    void start(const std::string& rtDeviceName, bool isDefaultOutput, unsigned int negotiatedFrames);
    void stop();
    unsigned int frames() const;

private:
    struct Impl;
    Impl* impl;
};
