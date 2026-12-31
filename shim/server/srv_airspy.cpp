// Server-side airspy: calls the real libairspy loaded with dlopen.
#include "../shim_ids.h"
#include "server.h"
#include <airspy.h>

static int (*p_init)(void);
static int (*p_exit)(void);
static int (*p_list_devices)(uint64_t*, int);
static int (*p_open_sn)(airspy_device**, uint64_t);
static int (*p_close)(airspy_device*);
static int (*p_get_samplerates)(airspy_device*, uint32_t*, uint32_t);
static int (*p_set_samplerate)(airspy_device*, uint32_t);
static int (*p_set_freq)(airspy_device*, uint32_t);
static int (*p_set_lna_gain)(airspy_device*, uint8_t);
static int (*p_set_mixer_gain)(airspy_device*, uint8_t);
static int (*p_set_vga_gain)(airspy_device*, uint8_t);
static int (*p_set_linearity_gain)(airspy_device*, uint8_t);
static int (*p_set_sensitivity_gain)(airspy_device*, uint8_t);
static int (*p_set_lna_agc)(airspy_device*, uint8_t);
static int (*p_set_mixer_agc)(airspy_device*, uint8_t);
static int (*p_set_rf_bias)(airspy_device*, uint8_t);
static int (*p_start_rx)(airspy_device*, airspy_sample_block_cb_fn, void*);

#define SYM(name, var)                                                     \
    do {                                                                   \
        void* _p = nullptr;                                                \
        if (!srv::sym(handle, #name, &_p)) return false;                   \
        memcpy(&var, &_p, sizeof(void*));                                  \
    } while (0)

static bool load(void* handle) {
    SYM(airspy_init, p_init);
    SYM(airspy_exit, p_exit);
    SYM(airspy_list_devices, p_list_devices);
    SYM(airspy_open_sn, p_open_sn);
    SYM(airspy_close, p_close);
    SYM(airspy_get_samplerates, p_get_samplerates);
    SYM(airspy_set_samplerate, p_set_samplerate);
    SYM(airspy_set_freq, p_set_freq);
    SYM(airspy_set_lna_gain, p_set_lna_gain);
    SYM(airspy_set_mixer_gain, p_set_mixer_gain);
    SYM(airspy_set_vga_gain, p_set_vga_gain);
    SYM(airspy_set_linearity_gain, p_set_linearity_gain);
    SYM(airspy_set_sensitivity_gain, p_set_sensitivity_gain);
    SYM(airspy_set_lna_agc, p_set_lna_agc);
    SYM(airspy_set_mixer_agc, p_set_mixer_agc);
    SYM(airspy_set_rf_bias, p_set_rf_bias);
    SYM(airspy_start_rx, p_start_rx);
    return true;
}

static int rx_cb(airspy_transfer* t) {
    uint32_t cb_id = (uint32_t)(uintptr_t)t->ctx;
    Buf a, r;
    uint32_t n = (uint32_t)t->sample_count;
    a.put<uint32_t>(n);
    a.put<uint32_t>((uint32_t)t->sample_type);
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
    case FN_AIRSPY_INIT: {
        out.put<int32_t>(p_init());
        break;
    }
    case FN_AIRSPY_EXIT: {
        out.put<int32_t>(p_exit());
        break;
    }
    case FN_AIRSPY_LIST_DEVICES: {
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
    case FN_AIRSPY_OPEN_SN: {
        uint64_t serial = in.get<uint64_t>();
        airspy_device* dev = nullptr;
        int ret = p_open_sn(&dev, serial);
        out.put<int32_t>(ret);
        out.put<uint64_t>((uint64_t)(uintptr_t)dev);
        break;
    }
    case FN_AIRSPY_CLOSE: {
        airspy_device* dev = (airspy_device*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_close(dev));
        break;
    }
    case FN_AIRSPY_GET_SAMPLERATES: {
        airspy_device* dev = (airspy_device*)(uintptr_t)in.get<uint64_t>();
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
    case FN_AIRSPY_SET_SAMPLERATE: {
        airspy_device* dev = (airspy_device*)(uintptr_t)in.get<uint64_t>();
        uint32_t sr = in.get<uint32_t>();
        out.put<int32_t>(p_set_samplerate(dev, sr));
        break;
    }
    case FN_AIRSPY_SET_FREQ: {
        airspy_device* dev = (airspy_device*)(uintptr_t)in.get<uint64_t>();
        uint32_t f = in.get<uint32_t>();
        out.put<int32_t>(p_set_freq(dev, f));
        break;
    }
    case FN_AIRSPY_SET_LNA_GAIN:
    case FN_AIRSPY_SET_MIXER_GAIN:
    case FN_AIRSPY_SET_VGA_GAIN:
    case FN_AIRSPY_SET_LINEARITY_GAIN:
    case FN_AIRSPY_SET_SENSITIVITY_GAIN:
    case FN_AIRSPY_SET_LNA_AGC:
    case FN_AIRSPY_SET_MIXER_AGC:
    case FN_AIRSPY_SET_RF_BIAS: {
        airspy_device* dev = (airspy_device*)(uintptr_t)in.get<uint64_t>();
        uint8_t v = in.get<uint8_t>();
        int ret = -1;
        switch (fn) {
        case FN_AIRSPY_SET_LNA_GAIN: ret = p_set_lna_gain(dev, v); break;
        case FN_AIRSPY_SET_MIXER_GAIN: ret = p_set_mixer_gain(dev, v); break;
        case FN_AIRSPY_SET_VGA_GAIN: ret = p_set_vga_gain(dev, v); break;
        case FN_AIRSPY_SET_LINEARITY_GAIN: ret = p_set_linearity_gain(dev, v); break;
        case FN_AIRSPY_SET_SENSITIVITY_GAIN: ret = p_set_sensitivity_gain(dev, v); break;
        case FN_AIRSPY_SET_LNA_AGC: ret = p_set_lna_agc(dev, v); break;
        case FN_AIRSPY_SET_MIXER_AGC: ret = p_set_mixer_agc(dev, v); break;
        case FN_AIRSPY_SET_RF_BIAS: ret = p_set_rf_bias(dev, v); break;
        }
        out.put<int32_t>(ret);
        break;
    }
    case FN_AIRSPY_START_RX: {
        airspy_device* dev = (airspy_device*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb_id = in.get<uint32_t>();
        out.put<int32_t>(p_start_rx(dev, rx_cb, (void*)(uintptr_t)cb_id));
        break;
    }
    default:
        srv::die("airspy: unknown fn 0x%x", fn);
    }
}

const SvrLib srv_lib_airspy = {SHIM_LIB_AIRSPY, load, handle};
