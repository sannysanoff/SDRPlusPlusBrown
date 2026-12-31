// Client-side librtlsdr stub.
#include "../shim_proto.h"
#include "../shim_ids.h"
#include "shim_client_internal.h"
#include <rtl-sdr.h>
#include <stdio.h>

static uint64_t H(const void* p) { return (uint64_t)(uintptr_t)p; }
static void* P(uint64_t v) { return (void*)(uintptr_t)v; }

extern "C" uint32_t rtlsdr_get_device_count(void) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return 0;
    Buf a, r;
    shim::call(FN_RTLSDR_GET_DEVICE_COUNT, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint32_t>();
}

static thread_local char g_devname[512];

extern "C" const char* rtlsdr_get_device_name(uint32_t index) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return "";
    Buf a, r;
    a.put<uint32_t>(index);
    shim::call(FN_RTLSDR_GET_DEVICE_NAME, a, r);
    BufRd rd(r.data(), r.size());
    std::string s = rd.get_str();
    snprintf(g_devname, sizeof(g_devname), "%s", s.c_str());
    return g_devname;
}

extern "C" int rtlsdr_get_device_usb_strings(uint32_t index, char* manufact, char* product, char* serial) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;
    Buf a, r;
    a.put<uint32_t>(index);
    shim::call(FN_RTLSDR_GET_DEVICE_USB_STRINGS, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    std::string m = rd.get_str();
    std::string p = rd.get_str();
    std::string s = rd.get_str();
    if (manufact) snprintf(manufact, 256, "%s", m.c_str());
    if (product) snprintf(product, 256, "%s", p.c_str());
    if (serial) snprintf(serial, 256, "%s", s.c_str());
    return ret;
}

extern "C" int rtlsdr_open(rtlsdr_dev_t** dev, uint32_t index) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;
    Buf a, r;
    a.put<uint32_t>(index);
    shim::call(FN_RTLSDR_OPEN, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint64_t h = rd.get<uint64_t>();
    if (dev) *dev = (rtlsdr_dev_t*)P(h);
    return ret;
}

extern "C" int rtlsdr_close(rtlsdr_dev_t* dev) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_RTLSDR_CLOSE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

#define RTL_SET_U32(fn, id)                                                              \
    extern "C" int fn(rtlsdr_dev_t* dev, uint32_t v) {                                   \
        if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;                                      \
        Buf a, r;                                                                        \
        a.put<uint64_t>(H(dev));                                                         \
        a.put<uint32_t>(v);                                                              \
        shim::call(id, a, r);                                                          \
        BufRd rd(r.data(), r.size());                                                    \
        return rd.get<int32_t>();                                                        \
    }
#define RTL_SET_I32(fn, id)                                                              \
    extern "C" int fn(rtlsdr_dev_t* dev, int v) {                                        \
        if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;                                      \
        Buf a, r;                                                                        \
        a.put<uint64_t>(H(dev));                                                         \
        a.put<int32_t>(v);                                                               \
        shim::call(id, a, r);                                                          \
        BufRd rd(r.data(), r.size());                                                    \
        return rd.get<int32_t>();                                                        \
    }

RTL_SET_U32(rtlsdr_set_center_freq, FN_RTLSDR_SET_CENTER_FREQ)
RTL_SET_U32(rtlsdr_set_sample_rate, FN_RTLSDR_SET_SAMPLE_RATE)
RTL_SET_U32(rtlsdr_set_tuner_bandwidth, FN_RTLSDR_SET_TUNER_BANDWIDTH)
RTL_SET_I32(rtlsdr_set_tuner_gain_mode, FN_RTLSDR_SET_TUNER_GAIN_MODE)
RTL_SET_I32(rtlsdr_set_tuner_gain, FN_RTLSDR_SET_TUNER_GAIN)
RTL_SET_I32(rtlsdr_set_freq_correction, FN_RTLSDR_SET_FREQ_CORRECTION)
RTL_SET_I32(rtlsdr_set_agc_mode, FN_RTLSDR_SET_AGC_MODE)
RTL_SET_I32(rtlsdr_set_direct_sampling, FN_RTLSDR_SET_DIRECT_SAMPLING)
RTL_SET_I32(rtlsdr_set_offset_tuning, FN_RTLSDR_SET_OFFSET_TUNING)
RTL_SET_I32(rtlsdr_set_bias_tee, FN_RTLSDR_SET_BIAS_TEE)

extern "C" uint32_t rtlsdr_get_center_freq(rtlsdr_dev_t* dev) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return 0;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_RTLSDR_GET_CENTER_FREQ, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint32_t>();
}

extern "C" int rtlsdr_get_tuner_gains(rtlsdr_dev_t* dev, int* gains) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    a.put<uint8_t>(gains ? 1 : 0);
    shim::call(FN_RTLSDR_GET_TUNER_GAINS, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint32_t n = rd.get<uint32_t>();
    for (uint32_t i = 0; i < n; i++) {
        int32_t g = rd.get<int32_t>();
        if (gains && (int)i < 512) gains[i] = g;
    }
    return ret;
}

extern "C" int rtlsdr_reset_buffer(rtlsdr_dev_t* dev) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_RTLSDR_RESET_BUFFER, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int rtlsdr_read_async(rtlsdr_dev_t* dev, rtlsdr_read_async_cb_t cb, void* ctx, uint32_t buf_num, uint32_t buf_len) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;
    uint32_t cbid = shim::cb_alloc(CB_RTLSDR, (void*)cb, ctx);
    Buf a, r;
    a.put<uint64_t>(H(dev));
    a.put<uint32_t>(cbid);
    a.put<uint32_t>(buf_num);
    a.put<uint32_t>(buf_len);
    shim::call(FN_RTLSDR_READ_ASYNC, a, r);
    shim::cb_free(cbid);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int rtlsdr_cancel_async(rtlsdr_dev_t* dev) {
    if (!shim::lib_ok(SHIM_LIB_RTLSDR)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_RTLSDR_CANCEL_ASYNC, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}
