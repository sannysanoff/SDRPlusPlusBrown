// Server-side RtAudio. This translation unit is compiled against the real
// RtAudio 6.0 header and calls it directly; the linker resolves the symbols
// lazily from the dlopen'd librtaudio (RTLD_GLOBAL), which is loaded before
// any RtAudio entry point is reached.
#include "../shim_ids.h"
#include "server.h"
#include <map>
#include <mutex>
#include <RtAudio.h>

namespace {

struct SRt {
    RtAudio* audio = nullptr;
    uint64_t handle = 0;
    uint32_t errCbId = 0;
    uint32_t streamCbId = 0;
    int inCh = 0;
    int outCh = 0;
    int sbytes = 4;
};

std::mutex g_mu;
std::map<uint64_t, SRt*> g_rts;
uint64_t g_next = 0;

int fmt_bytes(RtAudioFormat f) {
    if (f & RTAUDIO_FLOAT32) return 4;
    if (f & RTAUDIO_FLOAT64) return 8;
    if (f & RTAUDIO_SINT32) return 4;
    if (f & RTAUDIO_SINT24) return 3;
    if (f & RTAUDIO_SINT16) return 2;
    if (f & RTAUDIO_SINT8) return 1;
    return 4;
}

int rt_cb(void* outputBuffer, void* inputBuffer, unsigned int nFrames, double streamTime, RtAudioStreamStatus status, void* userData) {
    SRt* s = (SRt*)userData;
    Buf a, r;
    a.put<uint32_t>(nFrames);
    a.put<uint32_t>((uint32_t)status);
    a.put<double>(streamTime);
    uint32_t inBytes = nFrames * (uint32_t)s->inCh * (uint32_t)s->sbytes;
    a.put<uint32_t>(inBytes);
    if (inBytes && inputBuffer) a.put_bytes(inputBuffer, inBytes);
    uint32_t outBytes = nFrames * (uint32_t)s->outCh * (uint32_t)s->sbytes;
    a.put<uint32_t>(outBytes);
    srv::send_cb(s->streamCbId, a, r);
    int32_t ret = 0;
    if (r.size() >= 4) {
        BufRd rd(r.data(), r.size());
        ret = rd.get<int32_t>();
        if (outBytes && outputBuffer && r.size() >= 4 + outBytes) {
            rd.get_bytes(outputBuffer, outBytes);
        }
    }
    return ret;
}

bool load(void* handle) {
    void* p = nullptr;
    // Validate that the dlopen'd image is the one this TU binds against.
    if (!srv::sym(handle, "_ZN7RtAudioC1ENS_3ApiEONSt3__18functionIFv16RtAudioErrorTypeRKNS1_12basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEEEE", &p))
        return false;
    return true;
}

void handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn) {
    case FN_RTAUDIO_CREATE: {
        int api = in.get<int32_t>();
        SRt* s = new SRt();
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s->handle = ++g_next;
            g_rts[s->handle] = s;
        }
        s->audio = new RtAudio((RtAudio::Api)api);
        s->audio->setErrorCallback([s](RtAudioErrorType type, const std::string& text) {
            Buf a, r;
            a.put<uint64_t>(s->handle);
            a.put<int32_t>((int32_t)type);
            a.put_str(text.c_str());
            srv::send_cb(s->errCbId, a, r);
        });
        out.put<uint64_t>(s->handle);
        break;
    }
    case FN_RTAUDIO_DESTROY: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            auto it = g_rts.find(h);
            if (it != g_rts.end()) {
                s = it->second;
                g_rts.erase(it);
            }
        }
        if (s) {
            delete s->audio;
            delete s;
        }
        break;
    }
    case FN_RTAUDIO_SET_ERROR_CALLBACK: {
        uint64_t h = in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_rts.find(h);
        if (it != g_rts.end()) it->second->errCbId = cb;
        break;
    }
    case FN_RTAUDIO_GET_DEVICE_COUNT: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        out.put<uint32_t>(s ? s->audio->getDeviceCount() : 0);
        break;
    }
    case FN_RTAUDIO_GET_DEVICE_IDS: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        std::vector<unsigned int> ids;
        if (s) ids = s->audio->getDeviceIds();
        out.put<uint32_t>((uint32_t)ids.size());
        for (unsigned int id : ids) out.put<uint32_t>(id);
        break;
    }
    case FN_RTAUDIO_GET_DEVICE_INFO: {
        uint64_t h = in.get<uint64_t>();
        unsigned int devId = in.get<uint32_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        RtAudio::DeviceInfo info;
        if (s) info = s->audio->getDeviceInfo(devId);
        out.put<uint32_t>(info.ID);
        out.put<uint32_t>(info.outputChannels);
        out.put<uint32_t>(info.inputChannels);
        out.put<uint32_t>(info.duplexChannels);
        out.put<uint8_t>(info.isDefaultOutput ? 1 : 0);
        out.put<uint8_t>(info.isDefaultInput ? 1 : 0);
        out.put<uint32_t>(info.currentSampleRate);
        out.put<uint32_t>(info.preferredSampleRate);
        out.put<uint64_t>((uint64_t)info.nativeFormats);
        out.put<uint32_t>((uint32_t)info.sampleRates.size());
        for (unsigned int sr : info.sampleRates) out.put<uint32_t>(sr);
        out.put_str(info.name.c_str());
        break;
    }
    case FN_RTAUDIO_GET_DEFAULT_INPUT_DEVICE: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        out.put<uint32_t>(s ? s->audio->getDefaultInputDevice() : 0);
        break;
    }
    case FN_RTAUDIO_GET_DEFAULT_OUTPUT_DEVICE: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        out.put<uint32_t>(s ? s->audio->getDefaultOutputDevice() : 0);
        break;
    }
    case FN_RTAUDIO_OPEN_STREAM: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        RtAudio::StreamParameters outp, inp;
        bool hasOut = false, hasIn = false;
        if (in.get<uint8_t>()) {
            hasOut = true;
            outp.deviceId = in.get<uint32_t>();
            outp.nChannels = in.get<uint32_t>();
            outp.firstChannel = in.get<uint32_t>();
        }
        if (in.get<uint8_t>()) {
            hasIn = true;
            inp.deviceId = in.get<uint32_t>();
            inp.nChannels = in.get<uint32_t>();
            inp.firstChannel = in.get<uint32_t>();
        }
        RtAudioFormat format = (RtAudioFormat)in.get<uint64_t>();
        unsigned int sampleRate = in.get<uint32_t>();
        unsigned int bufferFrames = in.get<uint32_t>();
        uint32_t cbId = in.get<uint32_t>();
        RtAudio::StreamOptions opts;
        bool hasOpts = in.get<uint8_t>() != 0;
        if (hasOpts) {
            opts.flags = in.get<uint32_t>();
            opts.numberOfBuffers = in.get<uint32_t>();
            opts.streamName = in.get_str();
            opts.priority = in.get<int32_t>();
        }
        if (!s) {
            out.put<int32_t>((int32_t)RTAUDIO_INVALID_USE);
            out.put<uint32_t>(bufferFrames);
            break;
        }
        s->streamCbId = cbId;
        s->inCh = hasIn ? (int)inp.nChannels : 0;
        s->outCh = hasOut ? (int)outp.nChannels : 0;
        s->sbytes = fmt_bytes(format);
        RtAudioErrorType err = s->audio->openStream(hasOut ? &outp : nullptr, hasIn ? &inp : nullptr, format, sampleRate, &bufferFrames,
                                                    rt_cb, s, hasOpts ? &opts : nullptr);
        out.put<int32_t>((int32_t)err);
        out.put<uint32_t>(bufferFrames);
        break;
    }
    case FN_RTAUDIO_CLOSE_STREAM: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        if (s) s->audio->closeStream();
        break;
    }
    case FN_RTAUDIO_START_STREAM: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        out.put<int32_t>(s ? (int32_t)s->audio->startStream() : (int32_t)RTAUDIO_INVALID_USE);
        break;
    }
    case FN_RTAUDIO_STOP_STREAM: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        out.put<int32_t>(s ? (int32_t)s->audio->stopStream() : (int32_t)RTAUDIO_INVALID_USE);
        break;
    }
    case FN_RTAUDIO_IS_STREAM_OPEN: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        out.put<uint8_t>(s && s->audio->isStreamOpen() ? 1 : 0);
        break;
    }
    case FN_RTAUDIO_IS_STREAM_RUNNING: {
        uint64_t h = in.get<uint64_t>();
        SRt* s = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            s = g_rts[h];
        }
        out.put<uint8_t>(s && s->audio->isStreamRunning() ? 1 : 0);
        break;
    }
    default:
        srv::die("rtaudio: unknown fn 0x%x", fn);
    }
}

} // namespace

const SvrLib srv_lib_rtaudio = {SHIM_LIB_RTAUDIO, load, handle};
