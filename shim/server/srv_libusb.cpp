// Server-side libusb: transfers are mirrored on the server; completions are
// sent to the client's transfer callback via the callback channel.
#include "../shim_ids.h"
#include "server.h"
#include <atomic>
#include <condition_variable>
#include <libusb.h>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

static int (*p_init)(libusb_context**);
static void (*p_exit)(libusb_context*);
static ssize_t (*p_get_device_list)(libusb_context*, libusb_device***);
static void (*p_free_device_list)(libusb_device**, int);
static int (*p_get_device_descriptor)(libusb_device*, struct libusb_device_descriptor*);
static int (*p_open)(libusb_device*, libusb_device_handle**);
static void (*p_close)(libusb_device_handle*);
static int (*p_claim_interface)(libusb_device_handle*, int);
static int (*p_release_interface)(libusb_device_handle*, int);
static int (*p_kernel_driver_active)(libusb_device_handle*, int);
static int (*p_detach_kernel_driver)(libusb_device_handle*, int);
static uint8_t (*p_get_bus_number)(libusb_device*);
static uint8_t (*p_get_device_address)(libusb_device*);
static int (*p_get_device_speed)(libusb_device*);
static int (*p_get_string_descriptor_ascii)(libusb_device_handle*, uint8_t, unsigned char*, int);
static int (*p_control_transfer)(libusb_device_handle*, uint8_t, uint8_t, uint16_t, uint16_t, unsigned char*, uint16_t, unsigned int);
static int (*p_get_active_config_descriptor)(libusb_device*, struct libusb_config_descriptor**);
static void (*p_free_config_descriptor)(struct libusb_config_descriptor*);
static struct libusb_transfer* (*p_alloc_transfer)(int);
static void (*p_free_transfer)(struct libusb_transfer*);
static int (*p_submit_transfer)(struct libusb_transfer*);
static int (*p_cancel_transfer)(struct libusb_transfer*);
static int (*p_handle_events_timeout_completed)(libusb_context*, struct timeval*, int*);
static void (*p_interrupt_event_handler)(libusb_context*);
static const char* (*p_error_name)(int);

#define SYM(name, var)                                                     \
    do {                                                                   \
        void* _p = nullptr;                                                \
        if (!srv::sym(handle, #name, &_p)) return false;                   \
        memcpy(&var, &_p, sizeof(void*));                                  \
    } while (0)

static bool load(void* handle) {
    SYM(libusb_init, p_init);
    SYM(libusb_exit, p_exit);
    SYM(libusb_get_device_list, p_get_device_list);
    SYM(libusb_free_device_list, p_free_device_list);
    SYM(libusb_get_device_descriptor, p_get_device_descriptor);
    SYM(libusb_open, p_open);
    SYM(libusb_close, p_close);
    SYM(libusb_claim_interface, p_claim_interface);
    SYM(libusb_release_interface, p_release_interface);
    SYM(libusb_kernel_driver_active, p_kernel_driver_active);
    SYM(libusb_detach_kernel_driver, p_detach_kernel_driver);
    SYM(libusb_get_bus_number, p_get_bus_number);
    SYM(libusb_get_device_address, p_get_device_address);
    SYM(libusb_get_device_speed, p_get_device_speed);
    SYM(libusb_get_string_descriptor_ascii, p_get_string_descriptor_ascii);
    SYM(libusb_control_transfer, p_control_transfer);
    SYM(libusb_get_active_config_descriptor, p_get_active_config_descriptor);
    SYM(libusb_free_config_descriptor, p_free_config_descriptor);
    SYM(libusb_alloc_transfer, p_alloc_transfer);
    SYM(libusb_free_transfer, p_free_transfer);
    SYM(libusb_submit_transfer, p_submit_transfer);
    SYM(libusb_cancel_transfer, p_cancel_transfer);
    SYM(libusb_handle_events_timeout_completed, p_handle_events_timeout_completed);
    SYM(libusb_interrupt_event_handler, p_interrupt_event_handler);
    SYM(libusb_error_name, p_error_name);
    return true;
}

namespace {

struct CtxPump {
    libusb_context* ctx;
    std::atomic<bool> stop{false};
    std::thread th;
};

std::mutex g_mu;
std::map<libusb_context*, CtxPump*> g_pumps;
std::vector<libusb_device**> g_keptLists;

struct SXfer {
    libusb_transfer* t;
    std::vector<uint8_t> buf;
    uint32_t xfer_id;
    uint32_t cb_id;
};

std::map<uint32_t, SXfer*> g_xfers;

void xfer_cb(libusb_transfer* t) {
    SXfer* s = (SXfer*)t->user_data;
    bool in = (t->endpoint & LIBUSB_ENDPOINT_IN) != 0;
    uint32_t len = 0;
    if (in && t->status == LIBUSB_TRANSFER_COMPLETED && t->actual_length > 0) len = (uint32_t)t->actual_length;
    Buf a, r;
    a.put<int32_t>((int32_t)t->status);
    a.put<int32_t>((int32_t)t->actual_length);
    a.put<uint32_t>(len);
    if (len) a.put_bytes(t->buffer, len);
    srv::send_cb(s->cb_id, a, r);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_xfers.find(s->xfer_id);
        if (it != g_xfers.end() && it->second == s) g_xfers.erase(it);
    }
    p_free_transfer(t);
    delete s;
}

} // namespace

static void handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn) {
    case FN_LIBUSB_INIT: {
        libusb_context* ctx = nullptr;
        int ret = p_init(&ctx);
        if (ret == 0 && ctx) {
            CtxPump* p = new CtxPump();
            p->ctx = ctx;
            std::lock_guard<std::mutex> lk(g_mu);
            g_pumps[ctx] = p;
            p->th = std::thread([p]() {
                while (!p->stop.load()) {
                    timeval tv;
                    tv.tv_sec = 0;
                    tv.tv_usec = 20000;
                    p_handle_events_timeout_completed(p->ctx, &tv, nullptr);
                }
            });
        }
        out.put<int32_t>(ret);
        out.put<uint64_t>((uint64_t)(uintptr_t)ctx);
        break;
    }
    case FN_LIBUSB_EXIT: {
        libusb_context* ctx = (libusb_context*)(uintptr_t)in.get<uint64_t>();
        CtxPump* p = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            auto it = g_pumps.find(ctx);
            if (it != g_pumps.end()) {
                p = it->second;
                g_pumps.erase(it);
            }
        }
        if (p) {
            p->stop.store(true);
            if (p->th.joinable()) p->th.join();
            delete p;
        }
        p_exit(ctx);
        break;
    }
    case FN_LIBUSB_GET_DEVICE_LIST: {
        libusb_context* ctx = (libusb_context*)(uintptr_t)in.get<uint64_t>();
        libusb_device** list = nullptr;
        ssize_t n = p_get_device_list(ctx, &list);
        out.put<int32_t>((int32_t)n);
        if (n > 0) {
            out.put<uint32_t>((uint32_t)n);
            for (ssize_t i = 0; i < n; i++) out.put<uint64_t>((uint64_t)(uintptr_t)list[i]);
            std::lock_guard<std::mutex> lk(g_mu);
            g_keptLists.push_back(list);
        }
        else {
            out.put<uint32_t>(0);
        }
        break;
    }
    case FN_LIBUSB_FREE_DEVICE_LIST: {
        // Client-side array is freed locally; server keeps its list alive for
        // the lifetime of the context (see g_keptLists).
        break;
    }
    case FN_LIBUSB_GET_DEVICE_DESCRIPTOR: {
        libusb_device* dev = (libusb_device*)(uintptr_t)in.get<uint64_t>();
        struct libusb_device_descriptor d;
        memset(&d, 0, sizeof(d));
        int ret = p_get_device_descriptor(dev, &d);
        out.put<int32_t>(ret);
        if (ret == 0) out.put_bytes(&d, sizeof(d));
        break;
    }
    case FN_LIBUSB_OPEN: {
        libusb_device* dev = (libusb_device*)(uintptr_t)in.get<uint64_t>();
        libusb_device_handle* h = nullptr;
        int ret = p_open(dev, &h);
        out.put<int32_t>(ret);
        out.put<uint64_t>((uint64_t)(uintptr_t)h);
        break;
    }
    case FN_LIBUSB_CLOSE: {
        p_close((libusb_device_handle*)(uintptr_t)in.get<uint64_t>());
        break;
    }
    case FN_LIBUSB_CLAIM_INTERFACE: {
        libusb_device_handle* h = (libusb_device_handle*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_claim_interface(h, in.get<int32_t>()));
        break;
    }
    case FN_LIBUSB_RELEASE_INTERFACE: {
        libusb_device_handle* h = (libusb_device_handle*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_release_interface(h, in.get<int32_t>()));
        break;
    }
    case FN_LIBUSB_KERNEL_DRIVER_ACTIVE: {
        libusb_device_handle* h = (libusb_device_handle*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_kernel_driver_active(h, in.get<int32_t>()));
        break;
    }
    case FN_LIBUSB_DETACH_KERNEL_DRIVER: {
        libusb_device_handle* h = (libusb_device_handle*)(uintptr_t)in.get<uint64_t>();
        out.put<int32_t>(p_detach_kernel_driver(h, in.get<int32_t>()));
        break;
    }
    case FN_LIBUSB_GET_BUS_NUMBER: {
        out.put<uint8_t>(p_get_bus_number((libusb_device*)(uintptr_t)in.get<uint64_t>()));
        break;
    }
    case FN_LIBUSB_GET_DEVICE_ADDRESS: {
        out.put<uint8_t>(p_get_device_address((libusb_device*)(uintptr_t)in.get<uint64_t>()));
        break;
    }
    case FN_LIBUSB_GET_DEVICE_SPEED: {
        out.put<int32_t>(p_get_device_speed((libusb_device*)(uintptr_t)in.get<uint64_t>()));
        break;
    }
    case FN_LIBUSB_GET_STRING_DESCRIPTOR_ASCII: {
        libusb_device_handle* h = (libusb_device_handle*)(uintptr_t)in.get<uint64_t>();
        uint8_t idx = in.get<uint8_t>();
        int32_t length = in.get<int32_t>();
        if (length < 0) length = 0;
        std::vector<unsigned char> buf((size_t)length + 1, 0);
        int ret = p_get_string_descriptor_ascii(h, idx, buf.data(), length);
        out.put<int32_t>(ret);
        uint32_t n = ret > 0 ? (uint32_t)ret : 0;
        if (n > (uint32_t)length) n = (uint32_t)length;
        out.put<uint32_t>(n);
        if (n) out.put_bytes(buf.data(), n);
        break;
    }
    case FN_LIBUSB_CONTROL_TRANSFER: {
        libusb_device_handle* h = (libusb_device_handle*)(uintptr_t)in.get<uint64_t>();
        uint8_t rt = in.get<uint8_t>();
        uint8_t req = in.get<uint8_t>();
        uint16_t val = in.get<uint16_t>();
        uint16_t idx = in.get<uint16_t>();
        uint16_t len = in.get<uint16_t>();
        uint32_t timeout = in.get<uint32_t>();
        bool isIn = (rt & LIBUSB_ENDPOINT_IN) != 0;
        std::vector<unsigned char> buf((size_t)len + 1, 0);
        if (!isIn && len) in.get_bytes(buf.data(), len);
        int ret = p_control_transfer(h, rt, req, val, idx, buf.data(), len, timeout);
        out.put<int32_t>(ret);
        uint32_t n = 0;
        if (isIn && ret > 0) {
            n = (uint32_t)ret;
            if (n > len) n = len;
        }
        out.put<uint32_t>(n);
        if (n) out.put_bytes(buf.data(), n);
        break;
    }
    case FN_LIBUSB_GET_ACTIVE_CONFIG_DESCRIPTOR: {
        libusb_device* dev = (libusb_device*)(uintptr_t)in.get<uint64_t>();
        libusb_config_descriptor* cfg = nullptr;
        int ret = p_get_active_config_descriptor(dev, &cfg);
        out.put<int32_t>(ret);
        if (ret != 0) break;
        out.put<uint8_t>(cfg->bLength);
        out.put<uint8_t>(cfg->bDescriptorType);
        out.put<uint16_t>(cfg->wTotalLength);
        out.put<uint8_t>(cfg->bNumInterfaces);
        out.put<uint8_t>(cfg->bConfigurationValue);
        out.put<uint8_t>(cfg->iConfiguration);
        out.put<uint8_t>(cfg->bmAttributes);
        out.put<uint8_t>(cfg->MaxPower);
        for (int i = 0; i < cfg->bNumInterfaces; i++) {
            const libusb_interface& itf = cfg->interface[i];
            out.put<uint8_t>((uint8_t)itf.num_altsetting);
            for (int a = 0; a < itf.num_altsetting; a++) {
                const libusb_interface_descriptor& d = itf.altsetting[a];
                out.put<uint8_t>(d.bLength);
                out.put<uint8_t>(d.bDescriptorType);
                out.put<uint8_t>(d.bInterfaceNumber);
                out.put<uint8_t>(d.bAlternateSetting);
                out.put<uint8_t>(d.bNumEndpoints);
                out.put<uint8_t>(d.bInterfaceClass);
                out.put<uint8_t>(d.bInterfaceSubClass);
                out.put<uint8_t>(d.bInterfaceProtocol);
                out.put<uint8_t>(d.iInterface);
                for (int e = 0; e < d.bNumEndpoints; e++) {
                    const libusb_endpoint_descriptor& x = d.endpoint[e];
                    out.put<uint8_t>(x.bLength);
                    out.put<uint8_t>(x.bDescriptorType);
                    out.put<uint8_t>(x.bEndpointAddress);
                    out.put<uint8_t>(x.bmAttributes);
                    out.put<uint16_t>(x.wMaxPacketSize);
                    out.put<uint8_t>(x.bInterval);
                    out.put<uint8_t>(x.bRefresh);
                    out.put<uint8_t>(x.bSynchAddress);
                }
            }
        }
        p_free_config_descriptor(cfg);
        break;
    }
    case FN_LIBUSB_FREE_CONFIG_DESCRIPTOR: {
        break;
    }
    case FN_LIBUSB_ALLOC_TRANSFER: {
        break;
    }
    case FN_LIBUSB_FREE_TRANSFER: {
        break;
    }
    case FN_LIBUSB_SUBMIT_TRANSFER: {
        uint32_t xid = in.get<uint32_t>();
        uint32_t cb_id = in.get<uint32_t>();
        libusb_device_handle* h = (libusb_device_handle*)(uintptr_t)in.get<uint64_t>();
        uint8_t endpoint = in.get<uint8_t>();
        uint8_t type = in.get<uint8_t>();
        uint32_t flags = in.get<uint32_t>();
        uint32_t timeout = in.get<uint32_t>();
        int32_t length = in.get<int32_t>();
        bool isIn = (endpoint & LIBUSB_ENDPOINT_IN) != 0;
        SXfer* s = new SXfer();
        s->xfer_id = xid;
        s->cb_id = cb_id;
        s->buf.assign((size_t)(length > 0 ? length : 0), 0);
        if (!isIn && length > 0) in.get_bytes(s->buf.data(), (size_t)length);
        libusb_transfer* t = p_alloc_transfer(0);
        s->t = t;
        t->dev_handle = h;
        t->flags = (uint8_t)flags;
        t->endpoint = endpoint;
        t->type = type;
        t->timeout = timeout;
        t->length = length;
        t->buffer = s->buf.data();
        t->callback = xfer_cb;
        t->user_data = s;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_xfers[xid] = s;
        }
        int ret = p_submit_transfer(t);
        if (ret != 0) {
            {
                std::lock_guard<std::mutex> lk(g_mu);
                g_xfers.erase(xid);
            }
            p_free_transfer(t);
            delete s;
        }
        out.put<int32_t>(ret);
        break;
    }
    case FN_LIBUSB_CANCEL_TRANSFER: {
        uint32_t xid = in.get<uint32_t>();
        int ret = LIBUSB_ERROR_NOT_FOUND;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            auto it = g_xfers.find(xid);
            if (it != g_xfers.end()) ret = p_cancel_transfer(it->second->t);
        }
        out.put<int32_t>(ret);
        break;
    }
    case FN_LIBUSB_HANDLE_EVENTS_TIMEOUT_COMPLETED: {
        in.get<uint64_t>();  // ctx
        in.get<int64_t>();   // tv sec
        in.get<int64_t>();   // tv usec
        in.get<uint8_t>();   // has completed ptr
        out.put<int32_t>(0);
        break;
    }
    case FN_LIBUSB_INTERRUPT_EVENT_HANDLER: {
        libusb_context* ctx = (libusb_context*)(uintptr_t)in.get<uint64_t>();
        p_interrupt_event_handler(ctx);
        break;
    }
    case FN_LIBUSB_ERROR_NAME: {
        int err = in.get<int32_t>();
        const char* s = p_error_name(err);
        out.put_str(s ? s : "");
        break;
    }
    default:
        srv::die("libusb: unknown fn 0x%x", fn);
    }
}

const SvrLib srv_lib_libusb = {SHIM_LIB_LIBUSB, load, handle};
