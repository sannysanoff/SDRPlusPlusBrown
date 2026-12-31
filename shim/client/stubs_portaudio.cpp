// Client-side PortAudio stub.
#include "../shim_proto.h"
#include "../shim_ids.h"
#include "shim_client_internal.h"
#include <portaudio.h>
#include <map>
#include <mutex>
#include <string>

static uint64_t H(const void* p) { return (uint64_t)(uintptr_t)p; }
static void* P(uint64_t v) { return (void*)(uintptr_t)v; }

namespace {

void put_params(Buf& b, const PaStreamParameters* p) {
    if (!p) {
        b.put<uint8_t>(0);
        return;
    }
    b.put<uint8_t>(1);
    b.put<int32_t>(p->device);
    b.put<int32_t>(p->channelCount);
    b.put<uint64_t>((uint64_t)p->sampleFormat);
    b.put<double>((double)p->suggestedLatency);
    b.put<uint64_t>(H(p->hostApiSpecificStreamInfo));
}

/* Stable client-side storage: SDR++ keeps returned DeviceInfo/HostApiInfo
 * pointers for the lifetime of its device tables. */
struct CachedDev {
    PaDeviceInfo info;
    std::string name;
};
struct CachedApi {
    PaHostApiInfo info;
    std::string name;
};
std::mutex g_cache_mu;
std::map<int, CachedDev> g_devs;
std::map<int, CachedApi> g_apis;

std::mutex g_stream_mu;
std::map<uint64_t, uint32_t> g_stream_cb;

} // namespace

extern "C" PaError Pa_Initialize(void) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNotInitialized;
    Buf a, r;
    shim::call(FN_PA_INITIALIZE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" PaError Pa_Terminate(void) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNotInitialized;
    Buf a, r;
    shim::call(FN_PA_TERMINATE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int Pa_GetDeviceCount(void) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return 0;
    Buf a, r;
    shim::call(FN_PA_GET_DEVICE_COUNT, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" const PaDeviceInfo* Pa_GetDeviceInfo(PaDeviceIndex device) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return nullptr;
    Buf a, r;
    a.put<int32_t>((int32_t)device);
    shim::call(FN_PA_GET_DEVICE_INFO, a, r);
    BufRd rd(r.data(), r.size());
    uint8_t present = rd.get<uint8_t>();
    if (!present) return nullptr;
    std::lock_guard<std::mutex> lk(g_cache_mu);
    CachedDev& c = g_devs[(int)device];
    c.info.structVersion = rd.get<int32_t>();
    c.name = rd.get_str();
    c.info.name = c.name.c_str();
    c.info.hostApi = rd.get<int32_t>();
    c.info.maxInputChannels = rd.get<int32_t>();
    c.info.maxOutputChannels = rd.get<int32_t>();
    c.info.defaultLowInputLatency = rd.get<double>();
    c.info.defaultLowOutputLatency = rd.get<double>();
    c.info.defaultHighInputLatency = rd.get<double>();
    c.info.defaultHighOutputLatency = rd.get<double>();
    c.info.defaultSampleRate = rd.get<double>();
    return &c.info;
}

extern "C" const PaHostApiInfo* Pa_GetHostApiInfo(int hostApi) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return nullptr;
    Buf a, r;
    a.put<int32_t>(hostApi);
    shim::call(FN_PA_GET_HOST_API_INFO, a, r);
    BufRd rd(r.data(), r.size());
    uint8_t present = rd.get<uint8_t>();
    if (!present) return nullptr;
    std::lock_guard<std::mutex> lk(g_cache_mu);
    CachedApi& c = g_apis[hostApi];
    c.info.structVersion = rd.get<int32_t>();
    c.info.type = (PaHostApiTypeId)rd.get<int32_t>();
    c.name = rd.get_str();
    c.info.name = c.name.c_str();
    c.info.deviceCount = rd.get<int32_t>();
    c.info.defaultInputDevice = rd.get<int32_t>();
    c.info.defaultOutputDevice = rd.get<int32_t>();
    return &c.info;
}

extern "C" PaDeviceIndex Pa_GetDefaultInputDevice(void) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNoDevice;
    Buf a, r;
    shim::call(FN_PA_GET_DEFAULT_INPUT_DEVICE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" PaDeviceIndex Pa_GetDefaultOutputDevice(void) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNoDevice;
    Buf a, r;
    shim::call(FN_PA_GET_DEFAULT_OUTPUT_DEVICE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" const char* Pa_GetErrorText(PaError errorCode) {
    switch (errorCode) {
    case paNoError: return "Success";
    case paNotInitialized: return "PortAudio not initialized";
    case paUnanticipatedHostError: return "Unanticipated host error";
    case paInvalidChannelCount: return "Invalid number of channels";
    case paInvalidSampleRate: return "Invalid sample rate";
    case paInvalidDevice: return "Invalid device";
    case paInvalidFlag: return "Invalid flag";
    case paSampleFormatNotSupported: return "Sample format not supported";
    case paBadIODeviceCombination: return "Illegal combination of I/O devices";
    case paInsufficientMemory: return "Insufficient memory";
    case paBufferTooBig: return "Buffer too big";
    case paBufferTooSmall: return "Buffer too small";
    case paNullCallback: return "No callback routine specified";
    case paBadStreamPtr: return "Invalid stream pointer";
    case paTimedOut: return "Wait timed out";
    case paInternalError: return "Internal PortAudio error";
    case paDeviceUnavailable: return "Device unavailable";
    case paIncompatibleHostApiSpecificStreamInfo: return "Incompatible host API specific stream info";
    case paStreamIsStopped: return "Stream is stopped";
    case paStreamIsNotStopped: return "Stream is not stopped";
    case paInputOverflowed: return "Input overflowed";
    case paOutputUnderflowed: return "Output underflowed";
    case paHostApiNotFound: return "Host API not found";
    case paInvalidHostApi: return "Invalid host API";
    case paCanNotReadFromACallbackStream: return "Can not read from a callback stream";
    case paCanNotWriteToACallbackStream: return "Can not write to a callback stream";
    case paCanNotReadFromAnOutputOnlyStream: return "Can not read from an output only stream";
    case paCanNotWriteToAnInputOnlyStream: return "Can not write to an input only stream";
    case paIncompatibleStreamHostApi: return "Incompatible stream host API";
    case paBadBufferPtr: return "Bad buffer pointer";
    default: return "Invalid error code";
    }
}

extern "C" PaError Pa_IsFormatSupported(const PaStreamParameters* inputParameters, const PaStreamParameters* outputParameters,
                                        double sampleRate) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNotInitialized;
    Buf a, r;
    put_params(a, inputParameters);
    put_params(a, outputParameters);
    a.put<double>(sampleRate);
    shim::call(FN_PA_IS_FORMAT_SUPPORTED, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" PaError Pa_OpenStream(PaStream** stream, const PaStreamParameters* inputParameters, const PaStreamParameters* outputParameters,
                                 double sampleRate, unsigned long framesPerBuffer, PaStreamFlags streamFlags, PaStreamCallback* streamCallback,
                                 void* userData) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNotInitialized;
    uint32_t cb = shim::cb_alloc(CB_PA, (void*)streamCallback, userData);
    Buf a, r;
    put_params(a, inputParameters);
    put_params(a, outputParameters);
    a.put<double>(sampleRate);
    a.put<uint64_t>((uint64_t)framesPerBuffer);
    a.put<uint64_t>((uint64_t)streamFlags);
    a.put<uint32_t>(cb);
    shim::call(FN_PA_OPEN_STREAM, a, r);
    BufRd rd(r.data(), r.size());
    PaError ret = rd.get<int32_t>();
    uint64_t h = rd.get<uint64_t>();
    if (stream) *stream = (PaStream*)P(h);
    if (ret == paNoError && stream) {
        std::lock_guard<std::mutex> lk(g_stream_mu);
        g_stream_cb[h] = cb;
    }
    return ret;
}

extern "C" PaError Pa_OpenDefaultStream(PaStream** stream, int numInputChannels, int numOutputChannels, PaSampleFormat sampleFormat,
                                        double sampleRate, unsigned long framesPerBuffer, PaStreamCallback* streamCallback, void* userData) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNotInitialized;
    uint32_t cb = shim::cb_alloc(CB_PA, (void*)streamCallback, userData);
    Buf a, r;
    a.put<int32_t>(numInputChannels);
    a.put<int32_t>(numOutputChannels);
    a.put<uint64_t>((uint64_t)sampleFormat);
    a.put<double>(sampleRate);
    a.put<uint64_t>((uint64_t)framesPerBuffer);
    a.put<uint32_t>(cb);
    shim::call(FN_PA_OPEN_DEFAULT_STREAM, a, r);
    BufRd rd(r.data(), r.size());
    PaError ret = rd.get<int32_t>();
    uint64_t h = rd.get<uint64_t>();
    if (stream) *stream = (PaStream*)P(h);
    if (ret == paNoError && stream) {
        std::lock_guard<std::mutex> lk(g_stream_mu);
        g_stream_cb[h] = cb;
    }
    return ret;
}

extern "C" PaError Pa_StartStream(PaStream* stream) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNotInitialized;
    Buf a, r;
    a.put<uint64_t>(H(stream));
    shim::call(FN_PA_START_STREAM, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" PaError Pa_AbortStream(PaStream* stream) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNotInitialized;
    Buf a, r;
    a.put<uint64_t>(H(stream));
    shim::call(FN_PA_ABORT_STREAM, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" PaError Pa_CloseStream(PaStream* stream) {
    if (!shim::lib_ok(SHIM_LIB_PORTAUDIO)) return paNotInitialized;
    Buf a, r;
    a.put<uint64_t>(H(stream));
    shim::call(FN_PA_CLOSE_STREAM, a, r);
    {
        std::lock_guard<std::mutex> lk(g_stream_mu);
        auto it = g_stream_cb.find(H(stream));
        if (it != g_stream_cb.end()) {
            shim::cb_free(it->second);
            g_stream_cb.erase(it);
        }
    }
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}
