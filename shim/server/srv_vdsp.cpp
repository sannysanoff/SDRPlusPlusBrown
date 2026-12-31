// vDSP server handler (Accelerate framework).
#include "server.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

namespace {

void* g_create = nullptr;
void* g_destroy = nullptr;
void* g_fft_zip = nullptr;
std::vector<void*> g_setups;

} // namespace

bool srv_vdsp_load(void* handle) {
    if (!srv::sym(handle, "vDSP_create_fftsetup", &g_create)) return false;
    if (!srv::sym(handle, "vDSP_destroy_fftsetup", &g_destroy)) return false;
    if (!srv::sym(handle, "vDSP_fft_zip", &g_fft_zip)) return false;
    return true;
}

void srv_vdsp_handle(uint32_t fn, BufRd& in, Buf& out) {
    struct Split { float* realp; float* imagp; };
    switch (fn & 0xFFFF) {
    case 1: {
        int32_t log2n = in.get<int32_t>();
        int32_t radix = in.get<int32_t>();
        void* s = ((void*(*)(int, int))g_create)(log2n, radix);
        g_setups.push_back(s);
        out.put<uint64_t>((uint64_t)g_setups.size());
        break;
    }
    case 2: {
        uint64_t id = in.get<uint64_t>();
        if (id >= 1 && id <= g_setups.size()) {
            ((void(*)(void*))g_destroy)(g_setups[(size_t)(id - 1)]);
            g_setups[(size_t)(id - 1)] = nullptr;
        }
        break;
    }
    case 3: {
        uint64_t id = in.get<uint64_t>();
        uint32_t log2n = in.get<uint32_t>();
        int32_t dir = in.get<int32_t>();
        void* setup = (id >= 1 && id <= g_setups.size()) ? g_setups[(size_t)(id - 1)] : nullptr;
        size_t n = (size_t)1 << log2n;
        float* re = (float*)malloc(n * sizeof(float));
        float* im = (float*)malloc(n * sizeof(float));
        in.get_bytes(re, n * sizeof(float));
        in.get_bytes(im, n * sizeof(float));
        Split sp{re, im};
        ((void(*)(void*, const Split*, long, unsigned long, int))g_fft_zip)(setup, &sp, 1, log2n, dir);
        out.put_bytes(re, n * sizeof(float));
        out.put_bytes(im, n * sizeof(float));
        free(re);
        free(im);
        break;
    }
    default:
        srv::die("vdsp bad fn %u", fn & 0xFFFF);
    }
}

static bool _load_wrap(void* h) { return srv_vdsp_load(h); }
static void _handle_wrap(uint32_t fn, BufRd& in, Buf& out) { srv_vdsp_handle(fn, in, out); }
const SvrLib srv_lib_vdsp = { SHIM_LIB_VDSP, _load_wrap, _handle_wrap };
