// Client-side airspyhf stub.
#include "../shim_proto.h"
#include "../shim_ids.h"
#include "shim_client_internal.h"
#include <airspyhf.h>

static uint64_t H(const void* p) { return (uint64_t)(uintptr_t)p; }
static void* P(uint64_t v) { return (void*)(uintptr_t)v; }

extern "C" int airspyhf_list_devices(uint64_t* serials, int count) {
    if (!shim::lib_ok(SHIM_LIB_AIRSPYHF)) return -1;
    Buf a, r;
    a.put<int32_t>(count);
    shim::call(FN_AIRSPYHF_LIST_DEVICES, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint32_t n = rd.get<uint32_t>();
    for (uint32_t i = 0; i < n; i++) {
        uint64_t s = rd.get<uint64_t>();
        if (serials && (int)i < count) serials[i] = s;
    }
    return ret;
}

extern "C" int airspyhf_open_sn(airspyhf_device_t** device, uint64_t serial_number) {
    if (!shim::lib_ok(SHIM_LIB_AIRSPYHF)) return -1;
    Buf a, r;
    a.put<uint64_t>(serial_number);
    shim::call(FN_AIRSPYHF_OPEN_SN, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint64_t dev = rd.get<uint64_t>();
    if (device) *device = (airspyhf_device_t*)P(dev);
    return ret;
}

extern "C" int airspyhf_close(airspyhf_device_t* device) {
    if (!shim::lib_ok(SHIM_LIB_AIRSPYHF)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    shim::call(FN_AIRSPYHF_CLOSE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int airspyhf_get_samplerates(airspyhf_device_t* device, uint32_t* buffer, const uint32_t len) {
    if (!shim::lib_ok(SHIM_LIB_AIRSPYHF)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(len);
    shim::call(FN_AIRSPYHF_GET_SAMPLERATES, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint32_t n = rd.get<uint32_t>();
    for (uint32_t i = 0; i < n; i++) {
        uint32_t v = rd.get<uint32_t>();
        if (buffer && (len == 0 ? i == 0 : i < len)) buffer[i] = v;
    }
    return ret;
}

extern "C" int airspyhf_set_samplerate(airspyhf_device_t* device, uint32_t samplerate) {
    if (!shim::lib_ok(SHIM_LIB_AIRSPYHF)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(samplerate);
    shim::call(FN_AIRSPYHF_SET_SAMPLERATE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int airspyhf_set_freq(airspyhf_device_t* device, const uint32_t freq_hz) {
    if (!shim::lib_ok(SHIM_LIB_AIRSPYHF)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(freq_hz);
    shim::call(FN_AIRSPYHF_SET_FREQ, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

#define AIRSPYHF_SET(fn, id)                                                             \
    extern "C" int fn(airspyhf_device_t* device, uint8_t value) {                        \
        if (!shim::lib_ok(SHIM_LIB_AIRSPYHF)) return -1;                                    \
        Buf a, r;                                                                        \
        a.put<uint64_t>(H(device));                                                      \
        a.put<uint8_t>(value);                                                           \
        shim::call(id, a, r);                                                          \
        BufRd rd(r.data(), r.size());                                                    \
        return rd.get<int32_t>();                                                        \
    }

AIRSPYHF_SET(airspyhf_set_hf_agc, FN_AIRSPYHF_SET_HF_AGC)
AIRSPYHF_SET(airspyhf_set_hf_agc_threshold, FN_AIRSPYHF_SET_HF_AGC_THRESHOLD)
AIRSPYHF_SET(airspyhf_set_hf_att, FN_AIRSPYHF_SET_HF_ATT)
AIRSPYHF_SET(airspyhf_set_hf_lna, FN_AIRSPYHF_SET_HF_LNA)

extern "C" int airspyhf_start(airspyhf_device_t* device, airspyhf_sample_block_cb_fn callback, void* ctx) {
    if (!shim::lib_ok(SHIM_LIB_AIRSPYHF)) return -1;
    uint32_t cb = shim::cb_alloc(CB_AIRSPYHF, (void*)callback, ctx);
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(cb);
    shim::call(FN_AIRSPYHF_START, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}
