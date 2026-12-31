// Server-side hackrf.
#include "../shim_ids.h"
#include "server.h"
#include <hackrf.h>
#include <stdio.h>

static int (*p_init)();
static int (*p_exit)();
static hackrf_device_list_t* (*p_device_list)();
static void (*p_device_list_free)(hackrf_device_list_t*);
static int (*p_open_by_serial)(const char*, hackrf_device**);
static int (*p_close)(hackrf_device*);
static int (*p_start_rx)(hackrf_device*, hackrf_sample_block_cb_fn, void*);
static int (*p_set_bbfw)(hackrf_device*, uint32_t);
static int (*p_set_freq)(hackrf_device*, uint64_t);
static int (*p_set_sample_rate)(hackrf_device*, double);
static int (*p_set_amp_enable)(hackrf_device*, uint8_t);
static int (*p_set_lna_gain)(hackrf_device*, uint32_t);
static int (*p_set_vga_gain)(hackrf_device*, uint32_t);
static int (*p_set_antenna_enable)(hackrf_device*, uint8_t);
static uint32_t (*p_compute_bb_filter_bw)(uint32_t);
static const char* (*p_error_name)(enum hackrf_error);

#define SYM(name, var)                                                     \
    do {                                                                   \
        void* _p = nullptr;                                                \
        if (!srv::sym(handle, #name, &_p)) return false;                   \
        memcpy(&var, &_p, sizeof(void*));                                  \
    } while (0)

static bool load(void* handle) {
    SYM(hackrf_init, p_init);
    SYM(hackrf_exit, p_exit);
    SYM(hackrf_device_list, p_device_list);
    SYM(hackrf_device_list_free, p_device_list_free);
    SYM(hackrf_open_by_serial, p_open_by_serial);
    SYM(hackrf_close, p_close);
    SYM(hackrf_start_rx, p_start_rx);
    SYM(hackrf_set_baseband_filter_bandwidth, p_set_bbfw);
    SYM(hackrf_set_freq, p_set_freq);
    SYM(hackrf_set_sample_rate, p_set_sample_rate);
    SYM(hackrf_set_amp_enable, p_set_amp_enable);
    SYM(hackrf_set_lna_gain, p_set_lna_gain);
    SYM(hackrf_set_vga_gain, p_set_vga_gain);
    SYM(hackrf_set_antenna_enable, p_set_antenna_enable);
    SYM(hackrf_compute_baseband_filter_bw, p_compute_bb_filter_bw);
    SYM(hackrf_error_name, p_error_name);
    return true;
}

static int rx_cb(hackrf_transfer* t) {
    uint32_t cb_id = (uint32_t)(uintptr_t)t->rx_ctx;
    Buf a, r;
    uint32_t n = (uint32_t)(t->valid_length > 0 ? t->valid_length : 0);
    a.put<uint32_t>(n);
    a.put_bytes(t->buffer, n);
    srv::send_cb(cb_id, a, r);
    if (r.size() >= 4) {
        BufRd rd(r.data(), r.size());
        return rd.get<int32_t>();
    }
    return 0;
}

static void handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn) {
    case FN_HACKRF_INIT: {
        out.put<int32_t>(p_init());
        break;
    }
    case FN_HACKRF_EXIT: {
        out.put<int32_t>(p_exit());
        break;
    }
    case FN_HACKRF_DEVICE_LIST: {
        hackrf_device_list_t* list = p_device_list();
        if (!list) {
            out.put<uint8_t>(0);
            out.put_str("hackrf_device_list returned null");
            break;
        }
        out.put<uint8_t>(1);
        int n = list->devicecount > 0 ? list->devicecount : 0;
        out.put<uint32_t>((uint32_t)n);
        for (int i = 0; i < n; i++) {
            const char* sn = list->serial_numbers ? list->serial_numbers[i] : nullptr;
            out.put_str(sn ? sn : "");
            uint32_t bid = list->usb_board_ids ? (uint32_t)list->usb_board_ids[i] : 0;
            int32_t idx = list->usb_device_index ? list->usb_device_index[i] : 0;
            out.put<uint32_t>(bid);
            out.put<int32_t>(idx);
        }
        p_device_list_free(list);
        break;
    }
    case FN_HACKRF_OPEN_BY_SERIAL: {
        std::string sn = in.get_str();
        hackrf_device* dev = nullptr;
        int ret = p_open_by_serial(sn.empty() ? nullptr : sn.c_str(), &dev);
        out.put<int32_t>(ret);
        out.put<uint64_t>((uint64_t)(uintptr_t)dev);
        break;
    }
    case FN_HACKRF_CLOSE: {
        out.put<int32_t>(p_close((hackrf_device*)(uintptr_t)in.get<uint64_t>()));
        break;
    }
    case FN_HACKRF_START_RX: {
        hackrf_device* dev = (hackrf_device*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb_id = in.get<uint32_t>();
        out.put<int32_t>(p_start_rx(dev, rx_cb, (void*)(uintptr_t)cb_id));
        break;
    }
    case FN_HACKRF_SET_BASEBAND_FILTER_BANDWIDTH: {
        hackrf_device* dev = (hackrf_device*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_bbfw(dev, in.get<uint32_t>()));
        break;
    }
    case FN_HACKRF_SET_FREQ: {
        hackrf_device* dev = (hackrf_device*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_freq(dev, in.get<uint64_t>()));
        break;
    }
    case FN_HACKRF_SET_SAMPLE_RATE: {
        hackrf_device* dev = (hackrf_device*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_sample_rate(dev, in.get<double>()));
        break;
    }
    case FN_HACKRF_SET_AMP_ENABLE: {
        hackrf_device* dev = (hackrf_device*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_amp_enable(dev, in.get<uint8_t>()));
        break;
    }
    case FN_HACKRF_SET_LNA_GAIN: {
        hackrf_device* dev = (hackrf_device*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_lna_gain(dev, in.get<uint32_t>()));
        break;
    }
    case FN_HACKRF_SET_VGA_GAIN: {
        hackrf_device* dev = (hackrf_device*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_vga_gain(dev, in.get<uint32_t>()));
        break;
    }
    case FN_HACKRF_SET_ANTENNA_ENABLE: {
        hackrf_device* dev = (hackrf_device*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_set_antenna_enable(dev, in.get<uint8_t>()));
        break;
    }
    case FN_HACKRF_COMPUTE_BASEBAND_FILTER_BW: {
        out.put<uint32_t>(p_compute_bb_filter_bw(in.get<uint32_t>()));
        break;
    }
    case FN_HACKRF_ERROR_NAME: {
        int err = in.get<int32_t>();
        out.put_str(p_error_name((enum hackrf_error)err));
        break;
    }
    default:
        srv::die("hackrf: unknown fn 0x%x", fn);
    }
}

const SvrLib srv_lib_hackrf = {SHIM_LIB_HACKRF, load, handle};
