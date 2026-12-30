// Client-side airspy stub (calls forwarded to the shlibs server).
#include "../shlibs_proto.h"
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <airspy.h>

static uint64_t H(const void* p) { return (uint64_t)(uintptr_t)p; }
static void* P(uint64_t v) { return (void*)(uintptr_t)v; }

extern "C" int airspy_init(void) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    Buf a, r;
    shlibs::call(FN_AIRSPY_INIT, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int airspy_exit(void) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    Buf a, r;
    shlibs::call(FN_AIRSPY_EXIT, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int airspy_list_devices(uint64_t* serials, int count) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    Buf a, r;
    a.put<int32_t>(count);
    shlibs::call(FN_AIRSPY_LIST_DEVICES, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint32_t n = rd.get<uint32_t>();
    for (uint32_t i = 0; i < n; i++) {
        uint64_t s = rd.get<uint64_t>();
        if (serials && (int)i < count) serials[i] = s;
    }
    return ret;
}

extern "C" int airspy_open_sn(struct airspy_device** device, uint64_t serial_number) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    Buf a, r;
    a.put<uint64_t>(serial_number);
    shlibs::call(FN_AIRSPY_OPEN_SN, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint64_t dev = rd.get<uint64_t>();
    if (device) *device = (airspy_device*)P(dev);
    return ret;
}

extern "C" int airspy_close(struct airspy_device* device) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    shlibs::call(FN_AIRSPY_CLOSE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int airspy_get_samplerates(struct airspy_device* device, uint32_t* buffer, const uint32_t len) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(len);
    shlibs::call(FN_AIRSPY_GET_SAMPLERATES, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint32_t n = rd.get<uint32_t>();
    for (uint32_t i = 0; i < n; i++) {
        uint32_t v = rd.get<uint32_t>();
        if (buffer && (len == 0 ? i == 0 : i < len)) buffer[i] = v;
    }
    return ret;
}

extern "C" int airspy_set_samplerate(struct airspy_device* device, uint32_t samplerate) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(samplerate);
    shlibs::call(FN_AIRSPY_SET_SAMPLERATE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int airspy_set_freq(struct airspy_device* device, const uint32_t freq_hz) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(freq_hz);
    shlibs::call(FN_AIRSPY_SET_FREQ, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

#define AIRSPY_GAIN(fn, id)                                                              \
    extern "C" int fn(struct airspy_device* device, uint8_t value) {                     \
        if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;                                      \
        Buf a, r;                                                                        \
        a.put<uint64_t>(H(device));                                                      \
        a.put<uint8_t>(value);                                                           \
        shlibs::call(id, a, r);                                                          \
        BufRd rd(r.data(), r.size());                                                    \
        return rd.get<int32_t>();                                                        \
    }

AIRSPY_GAIN(airspy_set_lna_gain, FN_AIRSPY_SET_LNA_GAIN)
AIRSPY_GAIN(airspy_set_mixer_gain, FN_AIRSPY_SET_MIXER_GAIN)
AIRSPY_GAIN(airspy_set_vga_gain, FN_AIRSPY_SET_VGA_GAIN)
AIRSPY_GAIN(airspy_set_linearity_gain, FN_AIRSPY_SET_LINEARITY_GAIN)
AIRSPY_GAIN(airspy_set_sensitivity_gain, FN_AIRSPY_SET_SENSITIVITY_GAIN)
AIRSPY_GAIN(airspy_set_lna_agc, FN_AIRSPY_SET_LNA_AGC)
AIRSPY_GAIN(airspy_set_mixer_agc, FN_AIRSPY_SET_MIXER_AGC)
AIRSPY_GAIN(airspy_set_rf_bias, FN_AIRSPY_SET_RF_BIAS)

extern "C" int airspy_start_rx(struct airspy_device* device, airspy_sample_block_cb_fn callback, void* rx_ctx) {
    if (!shlibs::lib_ok(LIB_AIRSPY)) return -1;
    uint32_t cb = shlibs::cb_alloc(CB_AIRSPY, (void*)callback, rx_ctx);
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(cb);
    shlibs::call(FN_AIRSPY_START_RX, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}
