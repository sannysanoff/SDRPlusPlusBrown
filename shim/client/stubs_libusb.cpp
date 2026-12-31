// Client-side libusb stub.
#include "../shim_proto.h"
#include "../shim_ids.h"
#include "shim_client_internal.h"
#include <chrono>
#include <condition_variable>
#include <libusb.h>
#include <map>
#include <mutex>
#include <string>
#include <vector>

static uint64_t H(const void* p) { return (uint64_t)(uintptr_t)p; }
static void* P(uint64_t v) { return (void*)(uintptr_t)v; }

namespace {
std::mutex g_xfer_mu;
std::map<void*, uint32_t> g_xfer_id;
uint32_t g_xfer_next = 0;

std::mutex g_ev_mu;
std::condition_variable g_ev_cv;
uint64_t g_ev_seq = 0;

uint32_t xfer_id_for(void* t, bool create) {
    std::lock_guard<std::mutex> lk(g_xfer_mu);
    auto it = g_xfer_id.find(t);
    if (it != g_xfer_id.end()) return it->second;
    if (!create) return 0;
    uint32_t id = ++g_xfer_next;
    g_xfer_id[t] = id;
    return id;
}
} // namespace

namespace shim {
void libusb_complete(uint32_t cb_id, void* transfer_ptr, int status, int actual_length, const uint8_t* data, size_t len) {
    libusb_transfer* t = (libusb_transfer*)transfer_ptr;
    t->status = (enum libusb_transfer_status)status;
    t->actual_length = actual_length;
    if (data && len && t->buffer) {
        size_t n = len < (size_t)(t->length > 0 ? t->length : 0) ? len : (size_t)(t->length > 0 ? t->length : 0);
        memcpy(t->buffer, data, n);
    }
    if (t->callback) t->callback(t);
    cb_free(cb_id);
    {
        std::lock_guard<std::mutex> lk(g_ev_mu);
        g_ev_seq++;
    }
    g_ev_cv.notify_all();
}
} // namespace shim

extern "C" int libusb_init(libusb_context** ctx) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    Buf a, r;
    shim::call(FN_LIBUSB_INIT, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint64_t h = rd.get<uint64_t>();
    if (ctx) *ctx = (libusb_context*)P(h);
    return ret;
}

extern "C" void libusb_exit(libusb_context* ctx) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return;
    Buf a, r;
    a.put<uint64_t>(H(ctx));
    shim::call(FN_LIBUSB_EXIT, a, r);
}

extern "C" ssize_t libusb_get_device_list(libusb_context* ctx, libusb_device*** list) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    Buf a, r;
    a.put<uint64_t>(H(ctx));
    shim::call(FN_LIBUSB_GET_DEVICE_LIST, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint32_t n = rd.get<uint32_t>();
    libusb_device** arr = nullptr;
    if (ret >= 0) {
        arr = (libusb_device**)calloc(n + 1, sizeof(libusb_device*));
        for (uint32_t i = 0; i < n; i++) arr[i] = (libusb_device*)P(rd.get<uint64_t>());
        arr[n] = nullptr;
    }
    if (list) *list = arr;
    return ret;
}

extern "C" void libusb_free_device_list(libusb_device** list, int unref_devices) {
    (void)unref_devices;
    free(list);
}

extern "C" int libusb_get_device_descriptor(libusb_device* dev, struct libusb_device_descriptor* desc) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_LIBUSB_GET_DEVICE_DESCRIPTOR, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    if (ret == 0 && desc) rd.get_bytes(desc, sizeof(*desc));
    return ret;
}

extern "C" int libusb_open(libusb_device* dev, libusb_device_handle** handle) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_LIBUSB_OPEN, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint64_t h = rd.get<uint64_t>();
    if (handle) *handle = (libusb_device_handle*)P(h);
    return ret;
}

extern "C" void libusb_close(libusb_device_handle* handle) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return;
    Buf a, r;
    a.put<uint64_t>(H(handle));
    shim::call(FN_LIBUSB_CLOSE, a, r);
}

#define LIVUSB_IFACE(fn, id)                                                             \
    extern "C" int fn(libusb_device_handle* dev, int iface) {                            \
        if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;                      \
        Buf a, r;                                                                        \
        a.put<uint64_t>(H(dev));                                                         \
        a.put<int32_t>(iface);                                                           \
        shim::call(id, a, r);                                                          \
        BufRd rd(r.data(), r.size());                                                    \
        return rd.get<int32_t>();                                                        \
    }

LIVUSB_IFACE(libusb_claim_interface, FN_LIBUSB_CLAIM_INTERFACE)
LIVUSB_IFACE(libusb_release_interface, FN_LIBUSB_RELEASE_INTERFACE)
LIVUSB_IFACE(libusb_kernel_driver_active, FN_LIBUSB_KERNEL_DRIVER_ACTIVE)
LIVUSB_IFACE(libusb_detach_kernel_driver, FN_LIBUSB_DETACH_KERNEL_DRIVER)

extern "C" uint8_t libusb_get_bus_number(libusb_device* dev) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return 0;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_LIBUSB_GET_BUS_NUMBER, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint8_t>();
}

extern "C" uint8_t libusb_get_device_address(libusb_device* dev) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return 0;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_LIBUSB_GET_DEVICE_ADDRESS, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint8_t>();
}

extern "C" int libusb_get_device_speed(libusb_device* dev) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_SPEED_UNKNOWN;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_LIBUSB_GET_DEVICE_SPEED, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int libusb_get_string_descriptor_ascii(libusb_device_handle* dev, uint8_t desc_index, unsigned char* data, int length) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    a.put<uint8_t>(desc_index);
    a.put<int32_t>(length);
    shim::call(FN_LIBUSB_GET_STRING_DESCRIPTOR_ASCII, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint32_t n = rd.get<uint32_t>();
    if (data && length > 0 && n) {
        size_t cpy = n < (uint32_t)(length - 1) ? n : (uint32_t)(length - 1);
        rd.get_bytes(data, cpy);
        data[cpy] = 0;
        // drain remainder
        if (n > cpy) rd.off += (n - cpy);
    }
    else if (n) {
        rd.off += n;
    }
    return ret;
}

extern "C" int libusb_control_transfer(libusb_device_handle* dev, uint8_t request_type, uint8_t bRequest, uint16_t wValue, uint16_t wIndex,
                                        unsigned char* data, uint16_t wLength, unsigned int timeout) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    bool in = (request_type & LIBUSB_ENDPOINT_IN) != 0;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    a.put<uint8_t>(request_type);
    a.put<uint8_t>(bRequest);
    a.put<uint16_t>(wValue);
    a.put<uint16_t>(wIndex);
    a.put<uint16_t>(wLength);
    a.put<uint32_t>(timeout);
    if (!in && data && wLength) a.put_bytes(data, wLength);
    shim::call(FN_LIBUSB_CONTROL_TRANSFER, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    uint32_t n = rd.get<uint32_t>();
    if (n) {
        if (in && data) {
            size_t cpy = n < (uint32_t)wLength ? n : (uint32_t)wLength;
            rd.get_bytes(data, cpy);
            if (n > cpy) rd.off += (n - cpy);
        }
        else {
            rd.off += n;
        }
    }
    return ret;
}

/* config descriptor tree */
static void free_config(libusb_config_descriptor* cfg) {
    if (!cfg) return;
    if (cfg->interface) {
        for (int i = 0; i < cfg->bNumInterfaces; i++) {
            const libusb_interface* itf = &cfg->interface[i];
            if (itf->altsetting) {
                for (int a = 0; a < itf->num_altsetting; a++) {
                    free((void*)itf->altsetting[a].endpoint);
                }
                free((void*)itf->altsetting);
            }
        }
        free((void*)cfg->interface);
    }
    free(cfg);
}

extern "C" int libusb_get_active_config_descriptor(libusb_device* dev, struct libusb_config_descriptor** config) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    Buf a, r;
    a.put<uint64_t>(H(dev));
    shim::call(FN_LIBUSB_GET_ACTIVE_CONFIG_DESCRIPTOR, a, r);
    BufRd rd(r.data(), r.size());
    int32_t ret = rd.get<int32_t>();
    if (ret != 0) {
        if (config) *config = nullptr;
        return ret;
    }
    libusb_config_descriptor* cfg = (libusb_config_descriptor*)calloc(1, sizeof(libusb_config_descriptor));
    cfg->bLength = rd.get<uint8_t>();
    cfg->bDescriptorType = rd.get<uint8_t>();
    cfg->wTotalLength = rd.get<uint16_t>();
    cfg->bNumInterfaces = rd.get<uint8_t>();
    cfg->bConfigurationValue = rd.get<uint8_t>();
    cfg->iConfiguration = rd.get<uint8_t>();
    cfg->bmAttributes = rd.get<uint8_t>();
    cfg->MaxPower = rd.get<uint8_t>();
    libusb_interface* itfs = (libusb_interface*)calloc(cfg->bNumInterfaces ? cfg->bNumInterfaces : 1, sizeof(libusb_interface));
    for (int i = 0; i < cfg->bNumInterfaces; i++) {
        int na = rd.get<uint8_t>();
        libusb_interface_descriptor* alts = (libusb_interface_descriptor*)calloc(na ? na : 1, sizeof(libusb_interface_descriptor));
        for (int a = 0; a < na; a++) {
            libusb_interface_descriptor& d = alts[a];
            d.bLength = rd.get<uint8_t>();
            d.bDescriptorType = rd.get<uint8_t>();
            d.bInterfaceNumber = rd.get<uint8_t>();
            d.bAlternateSetting = rd.get<uint8_t>();
            d.bNumEndpoints = rd.get<uint8_t>();
            d.bInterfaceClass = rd.get<uint8_t>();
            d.bInterfaceSubClass = rd.get<uint8_t>();
            d.bInterfaceProtocol = rd.get<uint8_t>();
            d.iInterface = rd.get<uint8_t>();
            libusb_endpoint_descriptor* eps = (libusb_endpoint_descriptor*)calloc(d.bNumEndpoints ? d.bNumEndpoints : 1, sizeof(libusb_endpoint_descriptor));
            for (int e = 0; e < d.bNumEndpoints; e++) {
                libusb_endpoint_descriptor& x = eps[e];
                x.bLength = rd.get<uint8_t>();
                x.bDescriptorType = rd.get<uint8_t>();
                x.bEndpointAddress = rd.get<uint8_t>();
                x.bmAttributes = rd.get<uint8_t>();
                x.wMaxPacketSize = rd.get<uint16_t>();
                x.bInterval = rd.get<uint8_t>();
                x.bRefresh = rd.get<uint8_t>();
                x.bSynchAddress = rd.get<uint8_t>();
            }
            d.endpoint = eps;
        }
        itfs[i].altsetting = alts;
        itfs[i].num_altsetting = na;
    }
    cfg->interface = itfs;
    if (config) *config = cfg;
    else free_config(cfg);
    return 0;
}

extern "C" void libusb_free_config_descriptor(struct libusb_config_descriptor* config) {
    free_config(config);
}

extern "C" struct libusb_transfer* libusb_alloc_transfer(int iso_packets) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return nullptr;
    if (iso_packets < 0) return nullptr;
    size_t sz = sizeof(struct libusb_transfer) + (size_t)iso_packets * sizeof(struct libusb_iso_packet_descriptor);
    struct libusb_transfer* t = (struct libusb_transfer*)calloc(1, sz);
    if (t) t->num_iso_packets = iso_packets;
    return t;
}

extern "C" void libusb_free_transfer(struct libusb_transfer* transfer) {
    if (!transfer) return;
    {
        std::lock_guard<std::mutex> lk(g_xfer_mu);
        g_xfer_id.erase(transfer);
    }
    free(transfer);
}

extern "C" int libusb_submit_transfer(struct libusb_transfer* t) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    uint32_t xid = xfer_id_for(t, true);
    uint32_t cb = shim::cb_alloc(CB_LIBUSB_XFER, (void*)t, nullptr);
    bool in = (t->endpoint & LIBUSB_ENDPOINT_IN) != 0;
    Buf a, r;
    a.put<uint32_t>(xid);
    a.put<uint32_t>(cb);
    a.put<uint64_t>(H(t->dev_handle));
    a.put<uint8_t>(t->endpoint);
    a.put<uint8_t>(t->type);
    a.put<uint32_t>(t->flags);
    a.put<uint32_t>(t->timeout);
    a.put<int32_t>(t->length);
    if (!in && t->buffer && t->length > 0) a.put_bytes(t->buffer, (size_t)t->length);
    shim::call(FN_LIBUSB_SUBMIT_TRANSFER, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int libusb_cancel_transfer(struct libusb_transfer* t) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    Buf a, r;
    a.put<uint32_t>(xfer_id_for(t, false));
    shim::call(FN_LIBUSB_CANCEL_TRANSFER, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<int32_t>();
}

extern "C" int libusb_handle_events_timeout_completed(libusb_context* ctx, struct timeval* tv, int* completed) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return LIBUSB_ERROR_OTHER;
    (void)ctx;
    (void)completed;
    std::unique_lock<std::mutex> lk(g_ev_mu);
    uint64_t seq = g_ev_seq;
    if (tv) {
        auto dur = std::chrono::seconds(tv->tv_sec) + std::chrono::microseconds(tv->tv_usec);
        g_ev_cv.wait_for(lk, dur, [&] { return g_ev_seq != seq; });
    }
    else {
        g_ev_cv.wait(lk, [&] { return g_ev_seq != seq; });
    }
    return 0;
}

extern "C" void libusb_interrupt_event_handler(libusb_context* ctx) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return;
    Buf a, r;
    a.put<uint64_t>(H(ctx));
    shim::call(FN_LIBUSB_INTERRUPT_EVENT_HANDLER, a, r);
}

static thread_local char g_errname[128];

extern "C" const char* libusb_error_name(int errcode) {
    if (!shim::lib_ok(SHIM_LIB_LIBUSB)) return "";
    Buf a, r;
    a.put<int32_t>(errcode);
    shim::call(FN_LIBUSB_ERROR_NAME, a, r);
    BufRd rd(r.data(), r.size());
    std::string s = rd.get_str();
    snprintf(g_errname, sizeof(g_errname), "%s", s.c_str());
    return g_errname;
}
