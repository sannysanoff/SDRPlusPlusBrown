// Server-side PortAudio.
#include "../shim_ids.h"
#include "server.h"
#include <map>
#include <mutex>
#include <portaudio.h>

static PaError (*p_initialize)(void);
static PaError (*p_terminate)(void);
static int (*p_get_device_count)(void);
static const PaDeviceInfo* (*p_get_device_info)(PaDeviceIndex);
static const PaHostApiInfo* (*p_get_host_api_info)(int);
static PaDeviceIndex (*p_get_default_input_device)(void);
static PaDeviceIndex (*p_get_default_output_device)(void);
static const char* (*p_get_error_text)(PaError);
static PaError (*p_is_format_supported)(const PaStreamParameters*, const PaStreamParameters*, double);
static PaError (*p_open_stream)(PaStream**, const PaStreamParameters*, const PaStreamParameters*, double, unsigned long, PaStreamFlags,
                                PaStreamCallback*, void*);
static PaError (*p_open_default_stream)(PaStream**, int, int, PaSampleFormat, double, unsigned long, PaStreamCallback*, void*);
static PaError (*p_start_stream)(PaStream*);
static PaError (*p_abort_stream)(PaStream*);
static PaError (*p_close_stream)(PaStream*);

#define SYM(name, var)                                                     \
    do {                                                                   \
        void* _p = nullptr;                                                \
        if (!srv::sym(handle, #name, &_p)) return false;                   \
        memcpy(&var, &_p, sizeof(void*));                                  \
    } while (0)

static bool load(void* handle) {
    SYM(Pa_Initialize, p_initialize);
    SYM(Pa_Terminate, p_terminate);
    SYM(Pa_GetDeviceCount, p_get_device_count);
    SYM(Pa_GetDeviceInfo, p_get_device_info);
    SYM(Pa_GetHostApiInfo, p_get_host_api_info);
    SYM(Pa_GetDefaultInputDevice, p_get_default_input_device);
    SYM(Pa_GetDefaultOutputDevice, p_get_default_output_device);
    SYM(Pa_GetErrorText, p_get_error_text);
    SYM(Pa_IsFormatSupported, p_is_format_supported);
    SYM(Pa_OpenStream, p_open_stream);
    SYM(Pa_OpenDefaultStream, p_open_default_stream);
    SYM(Pa_StartStream, p_start_stream);
    SYM(Pa_AbortStream, p_abort_stream);
    SYM(Pa_CloseStream, p_close_stream);
    return true;
}

struct StreamCtx {
    uint32_t cb_id;
    int inCh;
    int outCh;
    int sbytes;
};

static std::mutex g_stream_mu;
static std::map<PaStream*, StreamCtx*> g_streams;

static int sample_bytes(PaSampleFormat fmt) {
    if (fmt & paFloat32) return 4;
    if (fmt & paInt32) return 4;
    if (fmt & paInt24) return 3;
    if (fmt & paInt16) return 2;
    if (fmt & paInt8) return 1;
    if (fmt & paUInt8) return 1;
    return 4;
}

static int pa_cb(const void* input, void* output, unsigned long frames, const PaStreamCallbackTimeInfo* ti, PaStreamCallbackFlags flags,
                 void* userData) {
    StreamCtx* s = (StreamCtx*)userData;
    Buf a, r;
    a.put<uint32_t>((uint32_t)frames);
    a.put<uint32_t>((uint32_t)flags);
    a.put<double>(ti ? ti->currentTime : 0.0);
    uint32_t inBytes = (uint32_t)frames * (uint32_t)s->inCh * (uint32_t)s->sbytes;
    a.put<uint32_t>(inBytes);
    if (inBytes && input) a.put_bytes(input, inBytes);
    uint32_t outBytes = (uint32_t)frames * (uint32_t)s->outCh * (uint32_t)s->sbytes;
    a.put<uint32_t>(outBytes);
    srv::send_cb(s->cb_id, a, r);
    int32_t ret = 0;
    if (r.size() >= 4) {
        BufRd rd(r.data(), r.size());
        ret = rd.get<int32_t>();
        if (outBytes && output && r.size() >= 4 + outBytes) {
            rd.get_bytes(output, outBytes);
        }
        else if (outBytes && output) {
            memset(output, 0, outBytes);
        }
    }
    return ret;
}

static void handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn) {
    case FN_PA_INITIALIZE: {
        out.put<int32_t>(p_initialize());
        break;
    }
    case FN_PA_TERMINATE: {
        out.put<int32_t>(p_terminate());
        break;
    }
    case FN_PA_GET_DEVICE_COUNT: {
        out.put<int32_t>(p_get_device_count());
        break;
    }
    case FN_PA_GET_DEVICE_INFO: {
        PaDeviceIndex idx = in.get<int32_t>();
        const PaDeviceInfo* d = p_get_device_info(idx);
        if (!d) {
            out.put<uint8_t>(0);
            break;
        }
        out.put<uint8_t>(1);
        out.put<int32_t>(d->structVersion);
        out.put_str(d->name ? d->name : "");
        out.put<int32_t>((int32_t)d->hostApi);
        out.put<int32_t>(d->maxInputChannels);
        out.put<int32_t>(d->maxOutputChannels);
        out.put<double>((double)d->defaultLowInputLatency);
        out.put<double>((double)d->defaultLowOutputLatency);
        out.put<double>((double)d->defaultHighInputLatency);
        out.put<double>((double)d->defaultHighOutputLatency);
        out.put<double>(d->defaultSampleRate);
        break;
    }
    case FN_PA_GET_HOST_API_INFO: {
        int idx = in.get<int32_t>();
        const PaHostApiInfo* h = p_get_host_api_info(idx);
        if (!h) {
            out.put<uint8_t>(0);
            break;
        }
        out.put<uint8_t>(1);
        out.put<int32_t>(h->structVersion);
        out.put<int32_t>((int32_t)h->type);
        out.put_str(h->name ? h->name : "");
        out.put<int32_t>(h->deviceCount);
        out.put<int32_t>((int32_t)h->defaultInputDevice);
        out.put<int32_t>((int32_t)h->defaultOutputDevice);
        break;
    }
    case FN_PA_GET_DEFAULT_INPUT_DEVICE: {
        out.put<int32_t>((int32_t)p_get_default_input_device());
        break;
    }
    case FN_PA_GET_DEFAULT_OUTPUT_DEVICE: {
        out.put<int32_t>((int32_t)p_get_default_output_device());
        break;
    }
    case FN_PA_GET_ERROR_TEXT: {
        int32_t e = in.get<int32_t>();
        const char* s = p_get_error_text(e);
        out.put_str(s ? s : "");
        break;
    }
    case FN_PA_IS_FORMAT_SUPPORTED: {
        PaStreamParameters pin, pout;
        memset(&pin, 0, sizeof(pin));
        memset(&pout, 0, sizeof(pout));
        uint8_t hasIn = 0, hasOut = 0;
        {
            // peek presence flags by reading through helper
            hasIn = in.get<uint8_t>();
            if (hasIn) {
                pin.device = in.get<int32_t>();
                pin.channelCount = in.get<int32_t>();
                pin.sampleFormat = (PaSampleFormat)in.get<uint64_t>();
                pin.suggestedLatency = in.get<double>();
                pin.hostApiSpecificStreamInfo = (void*)(uintptr_t)in.get<uint64_t>();
            }
            hasOut = in.get<uint8_t>();
            if (hasOut) {
                pout.device = in.get<int32_t>();
                pout.channelCount = in.get<int32_t>();
                pout.sampleFormat = (PaSampleFormat)in.get<uint64_t>();
                pout.suggestedLatency = in.get<double>();
                pout.hostApiSpecificStreamInfo = (void*)(uintptr_t)in.get<uint64_t>();
            }
        }
        double sr = in.get<double>();
        out.put<int32_t>(p_is_format_supported(hasIn ? &pin : nullptr, hasOut ? &pout : nullptr, sr));
        break;
    }
    case FN_PA_OPEN_STREAM: {
        PaStreamParameters pin, pout;
        memset(&pin, 0, sizeof(pin));
        memset(&pout, 0, sizeof(pout));
        uint8_t hasIn = in.get<uint8_t>();
        if (hasIn) {
            pin.device = in.get<int32_t>();
            pin.channelCount = in.get<int32_t>();
            pin.sampleFormat = (PaSampleFormat)in.get<uint64_t>();
            pin.suggestedLatency = in.get<double>();
            pin.hostApiSpecificStreamInfo = (void*)(uintptr_t)in.get<uint64_t>();
        }
        uint8_t hasOut = in.get<uint8_t>();
        if (hasOut) {
            pout.device = in.get<int32_t>();
            pout.channelCount = in.get<int32_t>();
            pout.sampleFormat = (PaSampleFormat)in.get<uint64_t>();
            pout.suggestedLatency = in.get<double>();
            pout.hostApiSpecificStreamInfo = (void*)(uintptr_t)in.get<uint64_t>();
        }
        double sr = in.get<double>();
        unsigned long frames = (unsigned long)in.get<uint64_t>();
        PaStreamFlags flags = (PaStreamFlags)in.get<uint64_t>();
        uint32_t cb_id = in.get<uint32_t>();
        StreamCtx* s = new StreamCtx();
        s->cb_id = cb_id;
        s->inCh = hasIn ? pin.channelCount : 0;
        s->outCh = hasOut ? pout.channelCount : 0;
        PaSampleFormat fmt = hasOut ? pout.sampleFormat : (hasIn ? pin.sampleFormat : paFloat32);
        s->sbytes = sample_bytes(fmt);
        PaStream* stream = nullptr;
        PaError ret = p_open_stream(&stream, hasIn ? &pin : nullptr, hasOut ? &pout : nullptr, sr, frames, flags, pa_cb, s);
        out.put<int32_t>(ret);
        out.put<uint64_t>((uint64_t)(uintptr_t)stream);
        if (ret == paNoError && stream) {
            std::lock_guard<std::mutex> lk(g_stream_mu);
            g_streams[stream] = s;
        }
        else {
            delete s;
        }
        break;
    }
    case FN_PA_OPEN_DEFAULT_STREAM: {
        int inCh = in.get<int32_t>();
        int outCh = in.get<int32_t>();
        PaSampleFormat fmt = (PaSampleFormat)in.get<uint64_t>();
        double sr = in.get<double>();
        unsigned long frames = (unsigned long)in.get<uint64_t>();
        uint32_t cb_id = in.get<uint32_t>();
        StreamCtx* s = new StreamCtx();
        s->cb_id = cb_id;
        s->inCh = inCh;
        s->outCh = outCh;
        s->sbytes = sample_bytes(fmt);
        PaStream* stream = nullptr;
        PaError ret = p_open_default_stream(&stream, inCh, outCh, fmt, sr, frames, pa_cb, s);
        out.put<int32_t>(ret);
        out.put<uint64_t>((uint64_t)(uintptr_t)stream);
        if (ret == paNoError && stream) {
            std::lock_guard<std::mutex> lk(g_stream_mu);
            g_streams[stream] = s;
        }
        else {
            delete s;
        }
        break;
    }
    case FN_PA_START_STREAM: {
        PaStream* st = (PaStream*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_start_stream(st));
        break;
    }
    case FN_PA_ABORT_STREAM: {
        PaStream* st = (PaStream*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_abort_stream(st));
        break;
    }
    case FN_PA_CLOSE_STREAM: {
        PaStream* st = (PaStream*)(uintptr_t)in.get<uint64_t>();
        PaError ret = p_close_stream(st);
        {
            std::lock_guard<std::mutex> lk(g_stream_mu);
            auto it = g_streams.find(st);
            if (it != g_streams.end()) {
                delete it->second;
                g_streams.erase(it);
            }
        }
        out.put<int32_t>(ret);
        break;
    }
    default:
        srv::die("portaudio: unknown fn 0x%x", fn);
    }
}

const SvrLib srv_lib_portaudio = {SHIM_LIB_PORTAUDIO, load, handle};
