// Server-side rtlsdr.
#include "../shim_ids.h"
#include "server.h"
#include <rtl-sdr.h>

static uint32_t (*p_get_device_count)(void);
static const char* (*p_get_device_name)(uint32_t);
static int (*p_get_device_usb_strings)(uint32_t, char*, char*, char*);
static int (*p_open)(rtlsdr_dev_t**, uint32_t);
static int (*p_close)(rtlsdr_dev_t*);
static int (*p_set_center_freq)(rtlsdr_dev_t*, uint32_t);
static uint32_t (*p_get_center_freq)(rtlsdr_dev_t*);
static int (*p_set_sample_rate)(rtlsdr_dev_t*, uint32_t);
static int (*p_set_tuner_gain_mode)(rtlsdr_dev_t*, int);
static int (*p_get_tuner_gains)(rtlsdr_dev_t*, int*);
static int (*p_set_tuner_gain)(rtlsdr_dev_t*, int);
static int (*p_set_freq_correction)(rtlsdr_dev_t*, int);
static int (*p_set_agc_mode)(rtlsdr_dev_t*, int);
static int (*p_set_direct_sampling)(rtlsdr_dev_t*, int);
static int (*p_set_offset_tuning)(rtlsdr_dev_t*, int);
static int (*p_set_bias_tee)(rtlsdr_dev_t*, int);
static int (*p_set_tuner_bandwidth)(rtlsdr_dev_t*, uint32_t);
static int (*p_reset_buffer)(rtlsdr_dev_t*);
static int (*p_read_async)(rtlsdr_dev_t*, rtlsdr_read_async_cb_t, void*, uint32_t, uint32_t);
static int (*p_cancel_async)(rtlsdr_dev_t*);

#define SYM(name, var)                                                     \
    do {                                                                   \
        void* _p = nullptr;                                                \
        if (!srv::sym(handle, #name, &_p)) return false;                   \
        memcpy(&var, &_p, sizeof(void*));                                  \
    } while (0)

static bool load(void* handle) {
    SYM(rtlsdr_get_device_count, p_get_device_count);
    SYM(rtlsdr_get_device_name, p_get_device_name);
    SYM(rtlsdr_get_device_usb_strings, p_get_device_usb_strings);
    SYM(rtlsdr_open, p_open);
    SYM(rtlsdr_close, p_close);
    SYM(rtlsdr_set_center_freq, p_set_center_freq);
    SYM(rtlsdr_get_center_freq, p_get_center_freq);
    SYM(rtlsdr_set_sample_rate, p_set_sample_rate);
    SYM(rtlsdr_set_tuner_gain_mode, p_set_tuner_gain_mode);
    SYM(rtlsdr_get_tuner_gains, p_get_tuner_gains);
    SYM(rtlsdr_set_tuner_gain, p_set_tuner_gain);
    SYM(rtlsdr_set_freq_correction, p_set_freq_correction);
    SYM(rtlsdr_set_agc_mode, p_set_agc_mode);
    SYM(rtlsdr_set_direct_sampling, p_set_direct_sampling);
    SYM(rtlsdr_set_offset_tuning, p_set_offset_tuning);
    SYM(rtlsdr_set_bias_tee, p_set_bias_tee);
    SYM(rtlsdr_set_tuner_bandwidth, p_set_tuner_bandwidth);
    SYM(rtlsdr_reset_buffer, p_reset_buffer);
    SYM(rtlsdr_read_async, p_read_async);
    SYM(rtlsdr_cancel_async, p_cancel_async);
    return true;
}

static void rx_cb(unsigned char* buf, uint32_t len, void* ctx) {
    uint32_t cb_id = (uint32_t)(uintptr_t)ctx;
    Buf a, r;
    a.put<uint32_t>(len);
    a.put_bytes(buf, len);
    srv::send_cb(cb_id, a, r);
}

static void handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn) {
    case FN_RTLSDR_GET_DEVICE_COUNT: {
        out.put<uint32_t>(p_get_device_count());
        break;
    }
    case FN_RTLSDR_GET_DEVICE_NAME: {
        uint32_t idx = in.get<uint32_t>();
        out.put_str(p_get_device_name(idx));
        break;
    }
    case FN_RTLSDR_GET_DEVICE_USB_STRINGS: {
        uint32_t idx = in.get<uint32_t>();
        char m[256] = {0}, p[256] = {0}, s[256] = {0};
        int ret = p_get_device_usb_strings(idx, m, p, s);
        out.put<int32_t>(ret);
        out.put_str(m);
        out.put_str(p);
        out.put_str(s);
        break;
    }
    case FN_RTLSDR_OPEN: {
        uint32_t idx = in.get<uint32_t>();
        rtlsdr_dev_t* dev = nullptr;
        int ret = p_open(&dev, idx);
        out.put<int32_t>(ret);
        out.put<uint64_t>((uint64_t)(uintptr_t)dev);
        break;
    }
    case FN_RTLSDR_CLOSE: {
        out.put<int32_t>(p_close((rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>()));
        break;
    }
    case FN_RTLSDR_SET_CENTER_FREQ: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_center_freq(dev, in.get<uint32_t>()));
        break;
    }
    case FN_RTLSDR_GET_CENTER_FREQ: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<uint32_t>(p_get_center_freq(dev));
        break;
    }
    case FN_RTLSDR_SET_SAMPLE_RATE: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_sample_rate(dev, in.get<uint32_t>()));
        break;
    }
    case FN_RTLSDR_SET_TUNER_GAIN_MODE: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_tuner_gain_mode(dev, in.get<int32_t>()));
        break;
    }
    case FN_RTLSDR_GET_TUNER_GAINS: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        uint8_t has = in.get<uint8_t>();
        if (!has) {
            int ret = p_get_tuner_gains(dev, nullptr);
            out.put<int32_t>(ret);
            out.put<uint32_t>(0);
        }
        else {
            int tmp[512];
            int ret = p_get_tuner_gains(dev, tmp);
            out.put<int32_t>(ret);
            uint32_t n = ret > 0 ? (uint32_t)(ret < 512 ? ret : 512) : 0;
            out.put<uint32_t>(n);
            for (uint32_t i = 0; i < n; i++) out.put<int32_t>(tmp[i]);
        }
        break;
    }
    case FN_RTLSDR_SET_TUNER_GAIN: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_tuner_gain(dev, in.get<int32_t>()));
        break;
    }
    case FN_RTLSDR_SET_FREQ_CORRECTION: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_freq_correction(dev, in.get<int32_t>()));
        break;
    }
    case FN_RTLSDR_SET_AGC_MODE: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_agc_mode(dev, in.get<int32_t>()));
        break;
    }
    case FN_RTLSDR_SET_DIRECT_SAMPLING: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_direct_sampling(dev, in.get<int32_t>()));
        break;
    }
    case FN_RTLSDR_SET_OFFSET_TUNING: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_offset_tuning(dev, in.get<int32_t>()));
        break;
    }
    case FN_RTLSDR_SET_BIAS_TEE: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_bias_tee(dev, in.get<int32_t>()));
        break;
    }
    case FN_RTLSDR_SET_TUNER_BANDWIDTH: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_tuner_bandwidth(dev, in.get<uint32_t>()));
        break;
    }
    case FN_RTLSDR_RESET_BUFFER: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_reset_buffer(dev));
        break;
    }
    case FN_RTLSDR_READ_ASYNC: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb_id = in.get<uint32_t>();
        uint32_t buf_num = in.get<uint32_t>();
        uint32_t buf_len = in.get<uint32_t>();
        out.put<int32_t>(p_read_async(dev, rx_cb, (void*)(uintptr_t)cb_id, buf_num, buf_len));
        break;
    }
    case FN_RTLSDR_CANCEL_ASYNC: {
        rtlsdr_dev_t* dev = (rtlsdr_dev_t*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_cancel_async(dev));
        break;
    }
    default:
        srv::die("rtlsdr: unknown fn 0x%x", fn);
    }
}

const SvrLib srv_lib_rtlsdr = {SHIM_LIB_RTLSDR, load, handle};
