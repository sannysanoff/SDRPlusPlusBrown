// Client-side RtAudio implementation (proxy to the shlibs server).
#include "RtAudio.h"
#include "../shlibs_proto.h"
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <map>
#include <mutex>

namespace {
std::mutex g_rt_mu;
std::map<uint64_t, RtAudio*> g_rt_objects;
}

namespace shlibs {
void rtaudio_error(uint64_t handle, int type, const char* text) {
    RtAudio* obj = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_rt_mu);
        auto it = g_rt_objects.find(handle);
        if (it != g_rt_objects.end()) obj = it->second;
    }
    if (obj) obj->_shlibs_error(type, std::string(text ? text : ""));
}
} // namespace shlibs

static void put_params(Buf& b, const RtAudio::StreamParameters* p) {
    if (!p) {
        b.put<uint8_t>(0);
        return;
    }
    b.put<uint8_t>(1);
    b.put<uint32_t>(p->deviceId);
    b.put<uint32_t>(p->nChannels);
    b.put<uint32_t>(p->firstChannel);
}

RtAudio::RtAudio(RtAudio::Api api) {
    if (!shlibs::lib_ok(LIB_RTAUDIO)) return;
    Buf a, r;
    a.put<int32_t>((int32_t)api);
    shlibs::call(FN_RTAUDIO_CREATE, a, r);
    BufRd rd(r.data(), r.size());
    handle_ = rd.get<uint64_t>();
    if (handle_) {
        std::lock_guard<std::mutex> lk(g_rt_mu);
        g_rt_objects[handle_] = this;
    }
}

RtAudio::~RtAudio() {
    if (errCbId_) shlibs::cb_free(errCbId_);
    if (!handle_) return;
    {
        std::lock_guard<std::mutex> lk(g_rt_mu);
        g_rt_objects.erase(handle_);
    }
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_DESTROY, a, r);
    handle_ = 0;
}

void RtAudio::_shlibs_error(int type, const std::string& text) {
    if (errorCb_) errorCb_((RtAudioErrorType)type, text);
}

void RtAudio::setErrorCallback(RtAudioErrorCallback errorCallback) {
    errorCb_ = errorCallback;
    if (!handle_) return;
    if (errCbId_) shlibs::cb_free(errCbId_);
    errCbId_ = errorCb_ ? shlibs::cb_alloc(CB_RTAUDIO_ERR, nullptr, (void*)(uintptr_t)handle_) : 0;
    Buf a, r;
    a.put<uint64_t>(handle_);
    a.put<uint32_t>(errCbId_);
    shlibs::call(FN_RTAUDIO_SET_ERROR_CALLBACK, a, r);
}

unsigned int RtAudio::getDeviceCount(void) {
    if (!handle_) return 0;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_GET_DEVICE_COUNT, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint32_t>();
}

std::vector<unsigned int> RtAudio::getDeviceIds(void) {
    std::vector<unsigned int> out;
    if (!handle_) return out;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_GET_DEVICE_IDS, a, r);
    BufRd rd(r.data(), r.size());
    uint32_t n = rd.get<uint32_t>();
    out.reserve(n);
    for (uint32_t i = 0; i < n; i++) out.push_back(rd.get<uint32_t>());
    return out;
}

RtAudio::DeviceInfo RtAudio::getDeviceInfo(unsigned int deviceId) {
    DeviceInfo info;
    if (!handle_) return info;
    Buf a, r;
    a.put<uint64_t>(handle_);
    a.put<uint32_t>(deviceId);
    shlibs::call(FN_RTAUDIO_GET_DEVICE_INFO, a, r);
    BufRd rd(r.data(), r.size());
    info.ID = rd.get<uint32_t>();
    info.outputChannels = rd.get<uint32_t>();
    info.inputChannels = rd.get<uint32_t>();
    info.duplexChannels = rd.get<uint32_t>();
    info.isDefaultOutput = rd.get<uint8_t>() != 0;
    info.isDefaultInput = rd.get<uint8_t>() != 0;
    info.currentSampleRate = rd.get<uint32_t>();
    info.preferredSampleRate = rd.get<uint32_t>();
    info.nativeFormats = (RtAudioFormat)rd.get<uint64_t>();
    uint32_t n = rd.get<uint32_t>();
    info.sampleRates.reserve(n);
    for (uint32_t i = 0; i < n; i++) info.sampleRates.push_back(rd.get<uint32_t>());
    info.name = rd.get_str();
    return info;
}

unsigned int RtAudio::getDefaultInputDevice(void) {
    if (!handle_) return 0;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_GET_DEFAULT_INPUT_DEVICE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint32_t>();
}

unsigned int RtAudio::getDefaultOutputDevice(void) {
    if (!handle_) return 0;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_GET_DEFAULT_OUTPUT_DEVICE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint32_t>();
}

RtAudioErrorType RtAudio::openStream(StreamParameters* outputParameters, StreamParameters* inputParameters, RtAudioFormat format,
                                     unsigned int sampleRate, unsigned int* bufferFrames, RtAudioCallback callback, void* userData,
                                     StreamOptions* options) {
    if (!handle_) return RTAUDIO_INVALID_USE;
    uint32_t cb = shlibs::cb_alloc(CB_RTAUDIO, (void*)callback, userData);
    Buf a, r;
    a.put<uint64_t>(handle_);
    put_params(a, outputParameters);
    put_params(a, inputParameters);
    a.put<uint64_t>((uint64_t)format);
    a.put<uint32_t>(sampleRate);
    a.put<uint32_t>(bufferFrames ? *bufferFrames : 0);
    a.put<uint32_t>(cb);
    if (!options) {
        a.put<uint8_t>(0);
    }
    else {
        a.put<uint8_t>(1);
        a.put<uint32_t>(options->flags);
        a.put<uint32_t>(options->numberOfBuffers);
        a.put_str(options->streamName.c_str());
        a.put<int32_t>(options->priority);
    }
    shlibs::call(FN_RTAUDIO_OPEN_STREAM, a, r);
    BufRd rd(r.data(), r.size());
    RtAudioErrorType err = (RtAudioErrorType)rd.get<int32_t>();
    uint32_t bf = rd.get<uint32_t>();
    if (bufferFrames) *bufferFrames = bf;
    if (err != RTAUDIO_NO_ERROR) shlibs::cb_free(cb);
    return err;
}

void RtAudio::closeStream(void) {
    if (!handle_) return;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_CLOSE_STREAM, a, r);
}

RtAudioErrorType RtAudio::startStream(void) {
    if (!handle_) return RTAUDIO_INVALID_USE;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_START_STREAM, a, r);
    BufRd rd(r.data(), r.size());
    return (RtAudioErrorType)rd.get<int32_t>();
}

RtAudioErrorType RtAudio::stopStream(void) {
    if (!handle_) return RTAUDIO_INVALID_USE;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_STOP_STREAM, a, r);
    BufRd rd(r.data(), r.size());
    return (RtAudioErrorType)rd.get<int32_t>();
}

bool RtAudio::isStreamOpen(void) const {
    if (!handle_) return false;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_IS_STREAM_OPEN, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint8_t>() != 0;
}

bool RtAudio::isStreamRunning(void) const {
    if (!handle_) return false;
    Buf a, r;
    a.put<uint64_t>(handle_);
    shlibs::call(FN_RTAUDIO_IS_STREAM_RUNNING, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint8_t>() != 0;
}
