// Client-side hackrf stub.
#include "../shim_proto.h"
#include "../shim_ids.h"
#include "shim_client_internal.h"
#include <hackrf.h>
#include <string.h>

static uint64_t H(const void* p) { return (uint64_t)(uintptr_t)p; }
static void* P(uint64_t v) { return (void*)(uintptr_t)v; }

extern "C" int hackrf_init() {
    if (!shim::lib_ok(SHIM_LIB_HACKRF)) return -1;
    Buf a, r;
    shim::call(FN_HACKRF_INIT, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int hackrf_exit() {
    if (!shim::lib_ok(SHIM_LIB_HACKRF)) return -1;
    Buf a, r;
    shim::call(FN_HACKRF_EXIT, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" hackrf_device_list_t* hackrf_device_list() {
    if (!shim::lib_ok(SHIM_LIB_HACKRF)) return nullptr;
    Buf a, r;
    shim::call(FN_HACKRF_DEVICE_LIST, a, r);
    BufRd rd(r.data(), r.size());
    uint8_t present = rd.get<uint8_t>();
    if (!present) {
        rd.get<uint32_t>();  // error string length; ignored
        return nullptr;
    }
    uint32_t count = rd.get<uint32_t>();
    hackrf_device_list_t* list = (hackrf_device_list_t*)calloc(1, sizeof(hackrf_device_list_t));
    list->devicecount = (int)count;
    if (count) {
        list->serial_numbers = (char**)calloc(count, sizeof(char*));
        list->usb_board_ids = (enum hackrf_usb_board_id*)calloc(count, sizeof(enum hackrf_usb_board_id));
        list->usb_device_index = (int*)calloc(count, sizeof(int));
    }
    for (uint32_t i = 0; i < count; i++) {
        std::string sn = rd.get_str();
        uint32_t bid = rd.get<uint32_t>();
        int32_t idx = rd.get<int32_t>();
        list->serial_numbers[i] = sn.empty() ? nullptr : strdup(sn.c_str());
        list->usb_board_ids[i] = (enum hackrf_usb_board_id)bid;
        list->usb_device_index[i] = idx;
    }
    return list;
}

extern "C" void hackrf_device_list_free(hackrf_device_list_t* list) {
    if (!list) return;
    if (list->serial_numbers) {
        for (int i = 0; i < list->devicecount; i++) free(list->serial_numbers[i]);
        free(list->serial_numbers);
    }
    free(list->usb_board_ids);
    free(list->usb_device_index);
    free(list);
}

extern "C" int hackrf_open_by_serial(const char* const desired_serial_number, hackrf_device** device) {
    if (!shim::lib_ok(SHIM_LIB_HACKRF)) return -1;
    Buf a, r;
    a.put_str(desired_serial_number);
    shim::call(FN_HACKRF_OPEN_BY_SERIAL, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint64_t dev = rd.get<uint64_t>();
    if (device) *device = (hackrf_device*)P(dev);
    return ret;
}

extern "C" int hackrf_close(hackrf_device* device) {
    if (!shim::lib_ok(SHIM_LIB_HACKRF)) return -1;
    Buf a, r;
    a.put<uint64_t>(H(device));
    shim::call(FN_HACKRF_CLOSE, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

#define HACKRF_CALL1(fn, id, type)                                                       \
    extern "C" int fn(hackrf_device* device, type value) {                               \
        if (!shim::lib_ok(SHIM_LIB_HACKRF)) return -1;                                      \
        Buf a, r;                                                                        \
        a.put<uint64_t>(H(device));                                                      \
        a.put<type>(value);                                                              \
        shim::call(id, a, r);                                                          \
        BufRd rd(r.data(), r.size());                                                    \
        return rd.get<int32_t>();                                                        \
    }

HACKRF_CALL1(hackrf_set_baseband_filter_bandwidth, FN_HACKRF_SET_BASEBAND_FILTER_BANDWIDTH, uint32_t)
HACKRF_CALL1(hackrf_set_freq, FN_HACKRF_SET_FREQ, uint64_t)
HACKRF_CALL1(hackrf_set_sample_rate, FN_HACKRF_SET_SAMPLE_RATE, double)
HACKRF_CALL1(hackrf_set_amp_enable, FN_HACKRF_SET_AMP_ENABLE, uint8_t)
HACKRF_CALL1(hackrf_set_lna_gain, FN_HACKRF_SET_LNA_GAIN, uint32_t)
HACKRF_CALL1(hackrf_set_vga_gain, FN_HACKRF_SET_VGA_GAIN, uint32_t)
HACKRF_CALL1(hackrf_set_antenna_enable, FN_HACKRF_SET_ANTENNA_ENABLE, uint8_t)

extern "C" uint32_t hackrf_compute_baseband_filter_bw(const uint32_t bandwidth_hz) {
    if (!shim::lib_ok(SHIM_LIB_HACKRF)) return 0;
    Buf a, r;
    a.put<uint32_t>(bandwidth_hz);
    shim::call(FN_HACKRF_COMPUTE_BASEBAND_FILTER_BW, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint32_t>();
}

static thread_local char g_errname_buf[128];

extern "C" const char* hackrf_error_name(enum hackrf_error errcode) {
    if (!shim::lib_ok(SHIM_LIB_HACKRF)) return "";
    Buf a, r;
    a.put<int32_t>((int32_t)errcode);
    shim::call(FN_HACKRF_ERROR_NAME, a, r);
    BufRd rd(r.data(), r.size());
    std::string s = rd.get_str();
    snprintf(g_errname_buf, sizeof(g_errname_buf), "%s", s.c_str());
    return g_errname_buf;
}

extern "C" int hackrf_start_rx(hackrf_device* device, hackrf_sample_block_cb_fn callback, void* rx_ctx) {
    if (!shim::lib_ok(SHIM_LIB_HACKRF)) return -1;
    uint32_t cb = shim::cb_alloc(CB_HACKRF, (void*)callback, rx_ctx);
    Buf a, r;
    a.put<uint64_t>(H(device));
    a.put<uint32_t>(cb);
    shim::call(FN_HACKRF_START_RX, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}
