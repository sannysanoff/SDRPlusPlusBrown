// Server-side runtime API (single binary, libraries dlopen'd at startup).
#pragma once

#include "../shlibs_proto.h"

namespace srv {

[[noreturn]] void die(const char* fmt, ...);

// Send a callback invocation to the client and wait for its completion
// (retval + any output buffer the callback produced).
void send_cb(uint32_t cb_id, const Buf& args, Buf& reply);

// Record the reason a library could not be loaded (dlsym failure etc).
void set_err(const char* fmt, ...);

// Resolve one symbol from a handle; records an error and returns false if missing.
bool sym(void* handle, const char* name, void** out);

} // namespace srv

// One per hosted library. `paths` are the hard-coded dylib locations (tried in
// order, NULL terminated). `load` resolves the entry points, `handle` decodes
// the request and calls the real function.
struct SvrLib {
    int index;
    bool (*load)(void* handle);
    void (*handle)(uint32_t fn, BufRd& in, Buf& out);
};

extern const SvrLib srv_lib_airspy;
extern const SvrLib srv_lib_airspyhf;
extern const SvrLib srv_lib_hackrf;
extern const SvrLib srv_lib_rtlsdr;
extern const SvrLib srv_lib_libusb;
extern const SvrLib srv_lib_portaudio;
extern const SvrLib srv_lib_rtaudio;
extern const SvrLib srv_lib_volk;
extern const SvrLib srv_lib_fftw;
extern const SvrLib srv_lib_zstd;
extern const SvrLib srv_lib_vdsp;
extern const SvrLib srv_lib_glfw;
extern const SvrLib srv_lib_opengl;
extern const SvrLib srv_lib_platform;
extern const SvrLib srv_lib_coreaudio;
