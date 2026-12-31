// Wire protocol shared by the shim client (compiled into SDR++) and the
// shim server (the separate process that dlopens the real libraries).
//
// All integers travel in native byte order. The hello packet carries the
// server's endian probe; the handshake refuses a client whose byte order does
// not match, so payloads are raw structs/scalars and there is no swap path.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#define SHIM_MAGIC 0x53484C42u   /* "BHL S" */
#define SHIM_VERSION 1u
#define SHIM_ENDIAN_PROBE 0x01020304u

/* frame kinds */
#define SH_FRAME_CALL 0u
#define SH_FRAME_REPLY 1u
#define SH_FRAME_CB 2u
#define SH_FRAME_CBREPLY 3u

/* libraries, in the order of the server's hard-coded dependency table */
enum ShimLib {
    SHIM_LIB_AIRSPY = 0,
    SHIM_LIB_AIRSPYHF = 1,
    SHIM_LIB_HACKRF = 2,
    SHIM_LIB_RTLSDR = 3,
    SHIM_LIB_LIBUSB = 4,
    SHIM_LIB_PORTAUDIO = 5,
    SHIM_LIB_RTAUDIO = 6,
    SHIM_LIB_VOLK = 7,
    SHIM_LIB_FFTW3F = 8,
    SHIM_LIB_ZSTD = 9,
    SHIM_LIB_GLFW = 10,
    SHIM_LIB_OPENGL = 11,
    SHIM_LIB_VDSP = 12,
    SHIM_LIB_PLATFORM = 13,
    SHIM_LIB_COREAUDIO = 14,
    SHIM_LIB_COUNT = 15
};

static inline const char* shim_lib_name(int lib) {
    switch (lib) {
    case SHIM_LIB_AIRSPY: return "airspy";
    case SHIM_LIB_AIRSPYHF: return "airspyhf";
    case SHIM_LIB_HACKRF: return "hackrf";
    case SHIM_LIB_RTLSDR: return "rtlsdr";
    case SHIM_LIB_LIBUSB: return "libusb-1.0";
    case SHIM_LIB_PORTAUDIO: return "portaudio";
    case SHIM_LIB_RTAUDIO: return "rtaudio";
    case SHIM_LIB_VOLK: return "volk";
    case SHIM_LIB_FFTW3F: return "fftw3f";
    case SHIM_LIB_ZSTD: return "zstd";
    case SHIM_LIB_GLFW: return "glfw";
    case SHIM_LIB_OPENGL: return "opengl";
    case SHIM_LIB_VDSP: return "vdsp";
    case SHIM_LIB_PLATFORM: return "platform";
    case SHIM_LIB_COREAUDIO: return "coreaudio";
    default: return "?";
    }
}

/* callback kinds */
enum ShimCbKind {
    CB_AIRSPY = 1,
    CB_AIRSPYHF = 2,
    CB_HACKRF = 3,
    CB_RTLSDR = 4,
    CB_PA = 5,
    CB_RTAUDIO = 6,
    CB_RTAUDIO_ERR = 7,
    CB_LIBUSB_XFER = 8,
    CB_GLFW_ERROR = 9,
    CB_GLFW_KEY = 10,
    CB_GLFW_CHAR = 11,
    CB_GLFW_MOUSE_BUTTON = 12,
    CB_GLFW_CURSOR_POS = 13,
    CB_GLFW_CURSOR_ENTER = 14,
    CB_GLFW_SCROLL = 15,
    CB_GLFW_WINDOW_FOCUS = 16,
    CB_GLFW_WINDOW_MAXIMIZE = 17,
    CB_GLFW_MONITOR = 18,
    CB_COREAUDIO = 19,
};

#define SHIM_FN(lib, idx) (((uint32_t)(lib) << 16) | (uint32_t)(idx))

struct FrameHdr {
    uint32_t len;     /* payload bytes after this header */
    uint32_t kind;
    uint32_t target;  /* CALL: fn id; CB: cb id; REPLY/CBREPLY: unused */
    uint32_t id;      /* CALL/CBREPLY: request id; CB: callback call id */
};

// Request ids carry the client thread id in the high bits and the pending
// slot index (1..SHIM_SLOT_MASK) in the low bits.
#define SHIM_SLOT_BITS 9
#define SHIM_SLOT_MASK ((1u << SHIM_SLOT_BITS) - 1u)
#define SHIM_TID_SHIFT SHIM_SLOT_BITS

struct Buf {
    std::vector<uint8_t> b;

    void clear() { b.clear(); }
    size_t size() const { return b.size(); }
    const uint8_t* data() const { return b.data(); }

    template <typename T>
    void put(const T& v) {
        const uint8_t* p = (const uint8_t*)&v;
        b.insert(b.end(), p, p + sizeof(T));
    }
    void put_bytes(const void* p, size_t n) {
        if (!n) return;
        const uint8_t* q = (const uint8_t*)p;
        b.insert(b.end(), q, q + n);
    }
    void put_str(const char* s) {
        uint32_t n = s ? (uint32_t)strlen(s) : 0xFFFFFFFFu;
        put(n);
        if (s) put_bytes(s, n);
    }
};

/* Bounds-checked reader over a payload. A short payload is a protocol
 * violation: the transport is broken, which is a fatal condition. */
struct BufRd {
    const uint8_t* p;
    size_t off;
    size_t len;

    BufRd(const uint8_t* d, size_t n) : p(d), off(0), len(n) {}

    void need(size_t n) {
        if (off + n > len) {
            fprintf(stderr, "[shim] protocol: short payload (need %zu at %zu of %zu)\n", n, off, len);
            abort();
        }
    }
    template <typename T>
    T get() {
        need(sizeof(T));
        T v;
        memcpy(&v, p + off, sizeof(T));
        off += sizeof(T);
        return v;
    }
    void get_bytes(void* dst, size_t n) {
        need(n);
        if (n) memcpy(dst, p + off, n);
        off += n;
    }
    std::string get_str() {
        uint32_t n = get<uint32_t>();
        if (n == 0xFFFFFFFFu) return std::string();
        need(n);
        std::string s((const char*)p + off, n);
        off += n;
        return s;
    }
};
