// Internal client-side runtime API used by the generated library stubs.
#pragma once

#include "../shlibs_proto.h"

namespace shlibs {

bool lib_ok(int lib);

// Blocking RPC. Aborts the process when the channel breaks.
void call(uint32_t fn, const Buf& args, Buf& reply);

// Allocate/free a client-side callback registration. The id travels to the
// server in place of the function pointer.
uint32_t cb_alloc(int kind, void* fn, void* ctx);
void cb_free(uint32_t id);

// Send the result of a callback invocation back to the waiting server thread.
void send_cbreply(uint32_t call_id, const Buf& payload);

// Implemented in callbacks.cpp: decode callback payload, invoke the client
// function, fill the reply payload.
void cb_handle(uint32_t cb_id, int kind, void* fn, void* ctx, BufRd& in, Buf& reply);

// libusb transfer completion hook (stubs_libusb.cpp).
void libusb_complete(uint32_t cb_id, void* transfer_ptr, int status, int actual_length, const uint8_t* data, size_t len);

// Execute GLFW callbacks queued by the reader thread on the calling (main) thread.
void drain_main_callbacks();

// rtAudio error callback hook (rtaudio_client.cpp).
void rtaudio_error(uint64_t handle, int type, const char* text);

} // namespace shlibs
