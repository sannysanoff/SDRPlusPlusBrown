// Client-side callback decoding: turns a server callback frame back into the
// original library callback invocation.
#include "../shlibs_proto.h"
#include "shlibs_client_internal.h"
#include <airspy.h>
#include <airspyhf.h>
#include <hackrf.h>
#include <libusb.h>
#include <portaudio.h>
#include <rtl-sdr.h>
#include <string.h>
#include <string>
#include <vector>
#include "RtAudio.h"
#ifdef SDRPP_FTLC
#include <AudioToolbox/AudioToolbox.h>
#endif

namespace shlibs {
void rtaudio_error(uint64_t handle, int type, const char* text);
}

namespace shlibs {

void cb_handle(uint32_t cb_id, int kind, void* fn, void* ctx, BufRd& in, Buf& reply) {
    switch (kind) {
    case CB_AIRSPY: {
        uint32_t sample_count = in.get<uint32_t>();
        uint32_t sample_type = in.get<uint32_t>();
        uint64_t dropped = in.get<uint64_t>();
        std::vector<uint8_t> samples((size_t)sample_count * 8);
        in.get_bytes(samples.data(), samples.size());
        airspy_transfer t;
        memset(&t, 0, sizeof(t));
        t.device = nullptr;
        t.ctx = ctx;
        t.samples = samples.data();
        t.sample_count = (int)sample_count;
        t.dropped_samples = dropped;
        t.sample_type = (enum airspy_sample_type)sample_type;
        int ret = ((airspy_sample_block_cb_fn)fn)(&t);
        reply.put<int32_t>(ret);
        break;
    }
    case CB_AIRSPYHF: {
        uint32_t sample_count = in.get<uint32_t>();
        uint64_t dropped = in.get<uint64_t>();
        std::vector<uint8_t> samples((size_t)sample_count * 8);
        in.get_bytes(samples.data(), samples.size());
        airspyhf_transfer_t t;
        memset(&t, 0, sizeof(t));
        t.device = nullptr;
        t.ctx = ctx;
        t.samples = (airspyhf_complex_float_t*)samples.data();
        t.sample_count = (int)sample_count;
        t.dropped_samples = dropped;
        int ret = ((airspyhf_sample_block_cb_fn)fn)(&t);
        reply.put<int32_t>(ret);
        break;
    }
    case CB_HACKRF: {
        uint32_t valid_length = in.get<uint32_t>();
        std::vector<uint8_t> buf(valid_length);
        in.get_bytes(buf.data(), valid_length);
        hackrf_transfer t;
        memset(&t, 0, sizeof(t));
        t.device = nullptr;
        t.buffer = buf.data();
        t.buffer_length = (int)valid_length;
        t.valid_length = (int)valid_length;
        t.rx_ctx = ctx;
        t.tx_ctx = nullptr;
        int ret = ((hackrf_sample_block_cb_fn)fn)(&t);
        reply.put<int32_t>(ret);
        break;
    }
    case CB_RTLSDR: {
        uint32_t len = in.get<uint32_t>();
        std::vector<uint8_t> buf(len);
        in.get_bytes(buf.data(), len);
        ((rtlsdr_read_async_cb_t)fn)(buf.data(), len, ctx);
        reply.put<int32_t>(0);
        break;
    }
    case CB_PA: {
        uint32_t frames = in.get<uint32_t>();
        uint32_t flags = in.get<uint32_t>();
        double time = in.get<double>();
        uint32_t inBytes = in.get<uint32_t>();
        std::vector<uint8_t> inbuf(inBytes);
        if (inBytes) in.get_bytes(inbuf.data(), inBytes);
        uint32_t outBytes = in.get<uint32_t>();
        std::vector<uint8_t> outbuf(outBytes);
        PaStreamCallbackTimeInfo ti;
        ti.inputBufferAdcTime = 0.0;
        ti.currentTime = time;
        ti.outputBufferDacTime = 0.0;
        int ret = ((PaStreamCallback*)fn)(inBytes ? inbuf.data() : nullptr, outBytes ? outbuf.data() : nullptr, (unsigned long)frames, &ti,
                                          (PaStreamCallbackFlags)flags, ctx);
        reply.put<int32_t>(ret);
        if (outBytes) reply.put_bytes(outbuf.data(), outBytes);
        break;
    }
    case CB_RTAUDIO: {
        uint32_t frames = in.get<uint32_t>();
        uint32_t status = in.get<uint32_t>();
        double streamTime = in.get<double>();
        uint32_t inBytes = in.get<uint32_t>();
        std::vector<uint8_t> inbuf(inBytes);
        if (inBytes) in.get_bytes(inbuf.data(), inBytes);
        uint32_t outBytes = in.get<uint32_t>();
        std::vector<uint8_t> outbuf(outBytes);
        int ret = ((RtAudioCallback)fn)(outBytes ? outbuf.data() : nullptr, inBytes ? inbuf.data() : nullptr, (unsigned int)frames, streamTime,
                                        (RtAudioStreamStatus)status, ctx);
        reply.put<int32_t>(ret);
        if (outBytes) reply.put_bytes(outbuf.data(), outBytes);
        break;
    }
    case CB_RTAUDIO_ERR: {
        uint64_t handle = in.get<uint64_t>();
        int32_t type = in.get<int32_t>();
        std::string text = in.get_str();
        rtaudio_error(handle, type, text.c_str());
        reply.put<int32_t>(0);
        break;
    }
    case CB_LIBUSB_XFER: {
        int32_t status = in.get<int32_t>();
        int32_t actual_length = in.get<int32_t>();
        uint32_t len = in.get<uint32_t>();
        std::vector<uint8_t> data(len);
        if (len) in.get_bytes(data.data(), len);
        libusb_complete(cb_id, fn, status, actual_length, data.data(), len);
        reply.put<int32_t>(0);
        break;
    }
    case CB_GLFW_ERROR: {
        int32_t code = in.get<int32_t>();
        std::string desc = in.get_str();
        if (fn) ((void(*)(int, const char*))fn)(code, desc.c_str());
        break;
    }
    case CB_GLFW_KEY: {
        uint64_t w = in.get<uint64_t>();
        int32_t key = in.get<int32_t>();
        int32_t sc = in.get<int32_t>();
        int32_t act = in.get<int32_t>();
        int32_t mods = in.get<int32_t>();
        if (fn) ((void(*)(void*, int, int, int, int))fn)((void*)(uintptr_t)w, key, sc, act, mods);
        break;
    }
    case CB_GLFW_CHAR: {
        uint64_t w = in.get<uint64_t>();
        uint32_t cp = in.get<uint32_t>();
        if (fn) ((void(*)(void*, unsigned int))fn)((void*)(uintptr_t)w, cp);
        break;
    }
    case CB_GLFW_MOUSE_BUTTON: {
        uint64_t w = in.get<uint64_t>();
        int32_t button = in.get<int32_t>();
        int32_t act = in.get<int32_t>();
        int32_t mods = in.get<int32_t>();
        if (fn) ((void(*)(void*, int, int, int))fn)((void*)(uintptr_t)w, button, act, mods);
        break;
    }
    case CB_GLFW_CURSOR_POS: {
        uint64_t w = in.get<uint64_t>();
        double x = in.get<double>();
        double y = in.get<double>();
        if (fn) ((void(*)(void*, double, double))fn)((void*)(uintptr_t)w, x, y);
        break;
    }
    case CB_GLFW_CURSOR_ENTER: {
        uint64_t w = in.get<uint64_t>();
        int32_t entered = in.get<int32_t>();
        if (fn) ((void(*)(void*, int))fn)((void*)(uintptr_t)w, entered);
        break;
    }
    case CB_GLFW_SCROLL: {
        uint64_t w = in.get<uint64_t>();
        double x = in.get<double>();
        double y = in.get<double>();
        if (fn) ((void(*)(void*, double, double))fn)((void*)(uintptr_t)w, x, y);
        break;
    }
    case CB_GLFW_WINDOW_FOCUS: {
        uint64_t w = in.get<uint64_t>();
        int32_t focused = in.get<int32_t>();
        if (fn) ((void(*)(void*, int))fn)((void*)(uintptr_t)w, focused);
        break;
    }
    case CB_GLFW_WINDOW_MAXIMIZE: {
        uint64_t w = in.get<uint64_t>();
        int32_t maximized = in.get<int32_t>();
        if (fn) ((void(*)(void*, int))fn)((void*)(uintptr_t)w, maximized);
        break;
    }
    case CB_GLFW_MONITOR: {
        uint64_t m = in.get<uint64_t>();
        int32_t ev = in.get<int32_t>();
        if (fn) ((void(*)(void*, int))fn)((void*)(uintptr_t)m, ev);
        break;
    }
#ifdef SDRPP_FTLC
    case CB_COREAUDIO: {
        uint32_t actionFlags = in.get<uint32_t>();
        uint32_t tsLen = in.get<uint32_t>();
        AudioTimeStamp ts;
        memset(&ts, 0, sizeof(ts));
        if (tsLen) {
            std::vector<uint8_t> tsBuf(tsLen);
            in.get_bytes(tsBuf.data(), tsLen);
            size_t n = tsLen < sizeof(ts) ? tsLen : sizeof(ts);
            memcpy(&ts, tsBuf.data(), n);
        }
        uint32_t bus = in.get<uint32_t>();
        uint32_t frames = in.get<uint32_t>();
        uint32_t nbufs = in.get<uint32_t>();
        std::vector<std::vector<uint8_t>> bufs(nbufs);
        std::vector<uint32_t> chans(nbufs);
        std::vector<uint32_t> sizes(nbufs);
        for (uint32_t i = 0; i < nbufs; i++) {
            chans[i] = in.get<uint32_t>();
            sizes[i] = in.get<uint32_t>();
            bufs[i].assign(sizes[i], 0);
        }
        std::vector<uint8_t> ablStorage;
        AudioBufferList* abl = nullptr;
        if (nbufs) {
            ablStorage.assign(sizeof(AudioBufferList) + (nbufs - 1) * sizeof(AudioBuffer), 0);
            abl = (AudioBufferList*)ablStorage.data();
            abl->mNumberBuffers = nbufs;
            for (uint32_t i = 0; i < nbufs; i++) {
                abl->mBuffers[i].mNumberChannels = chans[i];
                abl->mBuffers[i].mDataByteSize = sizes[i];
                abl->mBuffers[i].mData = bufs[i].data();
            }
        }
        int32_t ret = 0;
        if (fn) {
            ret = (int32_t)((AURenderCallback)fn)(ctx, (AudioUnitRenderActionFlags*)&actionFlags,
                                                 &ts, bus, frames, abl);
        }
        reply.put<int32_t>(ret);
        reply.put<uint32_t>(actionFlags);
        reply.put<uint32_t>(nbufs);
        for (uint32_t i = 0; i < nbufs; i++) {
            uint32_t ch = abl ? abl->mBuffers[i].mNumberChannels : chans[i];
            uint32_t sz = abl ? abl->mBuffers[i].mDataByteSize : 0;
            if (sz > sizes[i]) sz = sizes[i];
            reply.put<uint32_t>(ch);
            reply.put<uint32_t>(sz);
            if (sz) reply.put_bytes(bufs[i].data(), sz);
        }
        break;
    }
#endif
    default:
        break;
    }
}

} // namespace shlibs
