// Client-side RtAudio header used in shlibs mode. The class mirrors the public
// RtAudio 6.0 API used by the audio modules; the methods are implemented in
// rtaudio_client.cpp as calls to the shlibs server.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#define RTAUDIO_VERSION_MAJOR 6
#define RTAUDIO_VERSION_MINOR 0
#define RTAUDIO_VERSION "6.0.0"

typedef unsigned long RtAudioFormat;
#define RTAUDIO_SINT8 0x1
#define RTAUDIO_SINT16 0x2
#define RTAUDIO_SINT24 0x4
#define RTAUDIO_SINT32 0x8
#define RTAUDIO_FLOAT32 0x10
#define RTAUDIO_FLOAT64 0x20

typedef unsigned int RtAudioStreamFlags;
#define RTAUDIO_NONINTERLEAVED 0x1
#define RTAUDIO_MINIMIZE_LATENCY 0x2
#define RTAUDIO_HOG_DEVICE 0x4
#define RTAUDIO_SCHEDULE_REALTIME 0x8
#define RTAUDIO_ALSA_USE_DEFAULT 0x10

typedef unsigned int RtAudioStreamStatus;
#define RTAUDIO_INPUT_OVERFLOW 0x1
#define RTAUDIO_OUTPUT_UNDERFLOW 0x2

enum RtAudioErrorType {
    RTAUDIO_NO_ERROR = 0,
    RTAUDIO_WARNING,
    RTAUDIO_UNKNOWN_ERROR,
    RTAUDIO_NO_DEVICES_FOUND,
    RTAUDIO_INVALID_DEVICE,
    RTAUDIO_DEVICE_DISCONNECT,
    RTAUDIO_MEMORY_ERROR,
    RTAUDIO_INVALID_PARAMETER,
    RTAUDIO_INVALID_USE,
    RTAUDIO_DRIVER_ERROR,
    RTAUDIO_SYSTEM_ERROR,
    RTAUDIO_THREAD_ERROR
};

typedef int (*RtAudioCallback)(void* outputBuffer, void* inputBuffer, unsigned int nFrames, double streamTime,
                               RtAudioStreamStatus status, void* userData);

typedef std::function<void(RtAudioErrorType type, const std::string& errorText)> RtAudioErrorCallback;

class RtAudio {
public:
    enum Api {
        UNSPECIFIED = 0,
        MACOSX_CORE,
        LINUX_ALSA,
        UNIX_JACK,
        LINUX_PULSE,
        LINUX_OSS,
        WINDOWS_ASIO,
        WINDOWS_WASAPI,
        WINDOWS_DS,
        RTAUDIO_DUMMY,
        NUM_APIS
    };

    struct DeviceInfo {
        unsigned int ID{};
        std::string name;
        unsigned int outputChannels{};
        unsigned int inputChannels{};
        unsigned int duplexChannels{};
        bool isDefaultOutput{false};
        bool isDefaultInput{false};
        std::vector<unsigned int> sampleRates;
        unsigned int currentSampleRate{};
        unsigned int preferredSampleRate{};
        RtAudioFormat nativeFormats{};
    };

    struct StreamParameters {
        unsigned int deviceId{};
        unsigned int nChannels{};
        unsigned int firstChannel{};
    };

    struct StreamOptions {
        RtAudioStreamFlags flags{};
        unsigned int numberOfBuffers{};
        std::string streamName;
        int priority{};
    };

    RtAudio(RtAudio::Api api = UNSPECIFIED);
    ~RtAudio();

    RtAudio(const RtAudio&) = delete;
    RtAudio& operator=(const RtAudio&) = delete;

    unsigned int getDeviceCount(void);
    std::vector<unsigned int> getDeviceIds(void);
    DeviceInfo getDeviceInfo(unsigned int deviceId);
    unsigned int getDefaultInputDevice(void);
    unsigned int getDefaultOutputDevice(void);

    RtAudioErrorType openStream(StreamParameters* outputParameters, StreamParameters* inputParameters,
                                RtAudioFormat format, unsigned int sampleRate, unsigned int* bufferFrames,
                                RtAudioCallback callback, void* userData = NULL, StreamOptions* options = NULL);
    void closeStream(void);
    RtAudioErrorType startStream(void);
    RtAudioErrorType stopStream(void);
    bool isStreamOpen(void) const;
    bool isStreamRunning(void) const;
    void setErrorCallback(RtAudioErrorCallback errorCallback);

    // Internal: invoked by the client callback dispatcher.
    void _shlibs_error(int type, const std::string& text);

private:
    uint64_t handle_ = 0;
    uint32_t errCbId_ = 0;
    RtAudioErrorCallback errorCb_;
};
