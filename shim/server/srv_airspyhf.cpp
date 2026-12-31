// Server-side airspyhf.
#include "../shim_ids.h"
#include "server.h"
#include <airspyhf.h>

static int (*p_list_devices)(uint64_t*, int);
static int (*p_open_sn)(airspyhf_device_t**, uint64_t);
static int (*p_close)(airspyhf_device_t*);
static int (*p_get_samplerates)(airspyhf_device_t*, uint32_t*, uint32_t);
static int (*p_set_samplerate)(airspyhf_device_t*, uint32_t);
static int (*p_set_freq)(airspyhf_device_t*, uint32_t);
static int (*p_set_hf_agc)(airspyhf_device_t*, uint8_t);
static int (*p_set_hf_agc_threshold)(airspyhf_device_t*, uint8_t);
static int (*p_set_hf_att)(airspyhf_device_t*, uint8_t);
static int (*p_set_hf_lna)(airspyhf_device_t*, uint8_t);
static int (*p_start)(airspyhf_device_t*, airspyhf_sample_block_cb_fn, void*);

#define SYM(name, var)                                                     \
    do {                                                                   \
        void* _p = nullptr;                                                \
        if (!srv::sym(handle, #name, &_p)) return false;                   \
        memcpy(&var, &_p, sizeof(void*));                                  \
    } while (0)

static bool load(void* handle) {
    SYM(airspyhf_list_devices, p_list_devices);
    SYM(airspyhf_open_sn, p_open_sn);
    SYM(airspyhf_close, p_close);
    SYM(airspyhf_get_samplerates, p_get_samplerates);
    SYM(airspyhf_set_samplerate, p_set_samplerate);
    SYM(airspyhf_set_freq, p_set_freq);
    SYM(airspyhf_set_hf_agc, p_set_hf_agc);
    SYM(airspyhf_set_hf_agc_threshold, p_set_hf_agc_threshold);
    SYM(airspyhf_set_hf_att, p_set_hf_att);
    SYM(airspyhf_set_hf_lna, p_set_hf_lna);
    SYM(airspyhf_start, p_start);
    return true;
}

static int rx_cb(airspyhf_transfer_t* t) {
    uint32_t cb_id = (uint32_t)(uintptr_t)t->ctx;
    Buf a, r;
    uint32_t n = (uint32_t)t->sample_count;
    a.put<uint32_t>(n);
    a.put<uint64_t>((uint64_t)t->dropped_samples);
    a.put_bytes(t->samples, (size_t)n * 8);
    srv::send_cb(cb_id, a, r);
    if (r.size() >= 4) {
        BufRd rd(r.data(), r.size());
        return rd.get<int32_t>();
    }
    return 0;
}

static void handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn) {
    case FN_AIRSPYHF_LIST_DEVICES: {
        int count = in.get<int32_t>();
        uint64_t* buf = (uint64_t*)calloc((size_t)(count > 0 ? count : 1), sizeof(uint64_t));
        int ret = p_list_devices(count > 0 ? buf : nullptr, count);
        out.put<int32_t>(ret);
        uint32_t n = 0;
        if (ret > 0 && count > 0) n = (uint32_t)(ret < count ? ret : count);
        out.put<uint32_t>(n);
        for (uint32_t i = 0; i < n; i++) out.put<uint64_t>(buf[i]);
        free(buf);
        break;
    }
    case FN_AIRSPYHF_OPEN_SN: {
        uint64_t serial = in.get<uint64_t>();
        airspyhf_device_t* dev = nullptr;
        int ret = p_open_sn(&dev, serial);
        out.put<int32_t>(ret);
        out.put<uint64_t>((uint64_t)(uintptr_t)dev);
        break;
    }
    case FN_AIRSPYHF_CLOSE: {
        out.put<int32_t>(p_close((airspyhf_device_t*)(uintptr_t)in.get<uint64_t>()));
        break;
    }
    case FN_AIRSPYHF_GET_SAMPLERATES: {
        airspyhf_device_t* dev = (airspyhf_device_t*)(uintptr_t)in.get<uint64_t>();
        uint32_t len = in.get<uint32_t>();
        uint32_t* buf = (uint32_t*)calloc((size_t)(len ? len : 1), sizeof(uint32_t));
        int ret = p_get_samplerates(dev, buf, len);
        out.put<int32_t>(ret);
        uint32_t n = len ? len : 1;
        out.put<uint32_t>(n);
        for (uint32_t i = 0; i < n; i++) out.put<uint32_t>(buf[i]);
        free(buf);
        break;
    }
    case FN_AIRSPYHF_SET_SAMPLERATE: {
        airspyhf_device_t* dev = (airspyhf_device_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_samplerate(dev, in.get<uint32_t>()));
        break;
    }
    case FN_AIRSPYHF_SET_FREQ: {
        airspyhf_device_t* dev = (airspyhf_device_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_freq(dev, in.get<uint32_t>()));
        break;
    }
    case FN_AIRSPYHF_SET_HF_AGC:
    case FN_AIRSPYHF_SET_HF_AGC_THRESHOLD:
    case FN_AIRSPYHF_SET_HF_ATT:
    case FN_AIRSPYHF_SET_HF_LNA: {
        airspyhf_device_t* dev = (airspyhf_device_t*)(uintptr_t)in.get<uint64_t>();
        uint8_t v = in.get<uint8_t>();
        int ret = -1;
        switch (fn) {
        case FN_AIRSPYHF_SET_HF_AGC: ret = p_set_hf_agc(dev, v); break;
        case FN_AIRSPYHF_SET_HF_AGC_THRESHOLD: ret = p_set_hf_agc_threshold(dev, v); break;
        case FN_AIRSPYHF_SET_HF_ATT: ret = p_set_hf_att(dev, v); break;
        case FN_AIRSPYHF_SET_HF_LNA: ret = p_set_hf_lna(dev, v); break;
        }
        out.put<int32_t>(ret);
        break;
    }
    case FN_AIRSPYHF_START: {
        airspyhf_device_t* dev = (airspyhf_device_t*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb_id = in.get<uint32_t>();
        out.put<int32_t>(p_start(dev, rx_cb, (void*)(uintptr_t)cb_id));
        break;
    }
    default:
        srv::die("airspyhf: unknown fn 0x%x", fn);
    }
}

const SvrLib srv_lib_airspyhf = {SHIM_LIB_AIRSPYHF, load, handle};
