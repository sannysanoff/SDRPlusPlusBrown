// Wire protocol shared by the shlibs client (compiled into SDR++) and the
// shlibs server (the separate process that dlopens the real libraries).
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

#define SHLIBS_MAGIC 0x53484C42u   /* "BHL S" */
#define SHLIBS_VERSION 1u
#define SHLIBS_ENDIAN_PROBE 0x01020304u

/* frame kinds */
#define SH_FRAME_CALL 0u
#define SH_FRAME_REPLY 1u
#define SH_FRAME_CB 2u
#define SH_FRAME_CBREPLY 3u

/* libraries, in the order of the server's hard-coded dependency table */
enum ShlibLib {
    LIB_AIRSPY = 0,
    LIB_AIRSPYHF = 1,
    LIB_HACKRF = 2,
    LIB_RTLSDR = 3,
    LIB_LIBUSB = 4,
    LIB_PORTAUDIO = 5,
    LIB_RTAUDIO = 6,
    LIB_VOLK = 7,
    LIB_FFTW3F = 8,
    LIB_ZSTD = 9,
    LIB_GLFW = 10,
    LIB_OPENGL = 11,
    LIB_VDSP = 12,
    LIB_PLATFORM = 13,
    LIB_COREAUDIO = 14,
    LIB_COUNT = 15
};

static inline const char* shlibs_lib_name(int lib) {
    switch (lib) {
    case LIB_AIRSPY: return "airspy";
    case LIB_AIRSPYHF: return "airspyhf";
    case LIB_HACKRF: return "hackrf";
    case LIB_RTLSDR: return "rtlsdr";
    case LIB_LIBUSB: return "libusb-1.0";
    case LIB_PORTAUDIO: return "portaudio";
    case LIB_RTAUDIO: return "rtaudio";
    case LIB_VOLK: return "volk";
    case LIB_FFTW3F: return "fftw3f";
    case LIB_ZSTD: return "zstd";
    case LIB_GLFW: return "glfw";
    case LIB_OPENGL: return "opengl";
    case LIB_VDSP: return "vdsp";
    case LIB_PLATFORM: return "platform";
    case LIB_COREAUDIO: return "coreaudio";
    default: return "?";
    }
}

/* callback kinds */
enum ShlibCbKind {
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

#define SHLIB_FN(lib, idx) (((uint32_t)(lib) << 16) | (uint32_t)(idx))

struct FrameHdr {
    uint32_t len;     /* payload bytes after this header */
    uint32_t kind;
    uint32_t target;  /* CALL: fn id; CB: cb id; REPLY/CBREPLY: unused */
    uint32_t id;      /* CALL/CBREPLY: request id; CB: callback call id */
};

// Request ids carry the client thread id in the high bits and the pending
// slot index (1..SHLIBS_SLOT_MASK) in the low bits.
#define SHLIBS_SLOT_BITS 9
#define SHLIBS_SLOT_MASK ((1u << SHLIBS_SLOT_BITS) - 1u)
#define SHLIBS_TID_SHIFT SHLIBS_SLOT_BITS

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
            fprintf(stderr, "[shlibs] protocol: short payload (need %zu at %zu of %zu)\n", n, off, len);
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
