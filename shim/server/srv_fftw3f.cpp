// fftw3f server handler.
#include "server.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

namespace {

void* g_plan_dft_1d = nullptr;
void* g_plan_dft_r2c_1d = nullptr;
void* g_execute = nullptr;
void* g_execute_dft = nullptr;
void* g_execute_dft_r2c = nullptr;
void* g_destroy_plan = nullptr;
void* g_malloc = nullptr;
void* g_free = nullptr;

struct Plan {
    void* plan = nullptr;
    void* in = nullptr;
    void* out = nullptr;
    int n = 0;
    bool r2c = false;
};
std::vector<Plan> g_plans;

void* xmalloc(size_t n) {
    if (g_malloc) return ((void*(*)(size_t))g_malloc)(n);
    void* p = nullptr;
    if (posix_memalign(&p, 64, n ? n : 64) != 0) abort();
    return p;
}
void xfree(void* p) {
    if (!p) return;
    if (g_free) { ((void(*)(void*))g_free)(p); return; }
    free(p);
}

} // namespace

bool srv_fftw_load(void* handle) {
    if (!srv::sym(handle, "fftwf_plan_dft_1d", &g_plan_dft_1d)) return false;
    if (!srv::sym(handle, "fftwf_plan_dft_r2c_1d", &g_plan_dft_r2c_1d)) return false;
    if (!srv::sym(handle, "fftwf_execute", &g_execute)) return false;
    if (!srv::sym(handle, "fftwf_execute_dft", &g_execute_dft)) return false;
    if (!srv::sym(handle, "fftwf_execute_dft_r2c", &g_execute_dft_r2c)) return false;
    if (!srv::sym(handle, "fftwf_destroy_plan", &g_destroy_plan)) return false;
    srv::sym(handle, "fftwf_malloc", &g_malloc);
    srv::sym(handle, "fftwf_free", &g_free);
    return true;
}

void srv_fftw_handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn & 0xFFFF) {
    case 1: { // plan_dft_1d
        int32_t n = in.get<int32_t>();
        int32_t sign = in.get<int32_t>();
        uint32_t flags = in.get<uint32_t>();
        void* pin = xmalloc((size_t)n * 8);
        void* pout = xmalloc((size_t)n * 8);
        memset(pin, 0, (size_t)n * 8);
        memset(pout, 0, (size_t)n * 8);
        void* plan = ((void*(*)(int, void*, void*, int, unsigned))g_plan_dft_1d)(n, pin, pout, sign, flags);
        uint64_t id = 0;
        if (plan) {
            Plan p; p.plan = plan; p.in = pin; p.out = pout; p.n = n; p.r2c = false;
            g_plans.push_back(p);
            id = g_plans.size();
        }
        out.put<uint64_t>(id);
        break;
    }
    case 2: { // plan_dft_r2c_1d
        int32_t n = in.get<int32_t>();
        uint32_t flags = in.get<uint32_t>();
        void* pin = xmalloc((size_t)n * 4);
        void* pout = xmalloc((size_t)(n / 2 + 1) * 8);
        memset(pin, 0, (size_t)n * 4);
        memset(pout, 0, (size_t)(n / 2 + 1) * 8);
        void* plan = ((void*(*)(int, void*, void*, unsigned))g_plan_dft_r2c_1d)(n, pin, pout, flags);
        uint64_t id = 0;
        if (plan) {
            Plan p; p.plan = plan; p.in = pin; p.out = pout; p.n = n; p.r2c = true;
            g_plans.push_back(p);
            id = g_plans.size();
        }
        out.put<uint64_t>(id);
        break;
    }
    case 3: { // execute(plan)
        uint64_t id = in.get<uint64_t>();
        Plan& p = g_plans.at((size_t)(id - 1));
        size_t inBytes = p.r2c ? (size_t)p.n * 4 : (size_t)p.n * 8;
        in.get_bytes(p.in, inBytes);
        ((void(*)(void*))g_execute)(p.plan);
        out.put_bytes(p.out, p.r2c ? (size_t)(p.n / 2 + 1) * 8 : (size_t)p.n * 8);
        break;
    }
    case 4: { // execute_dft(plan, in, out)
        uint64_t id = in.get<uint64_t>();
        Plan& p = g_plans.at((size_t)(id - 1));
        in.get_bytes(p.in, (size_t)p.n * 8);
        ((void(*)(void*, void*, void*))g_execute_dft)(p.plan, p.in, p.out);
        out.put_bytes(p.out, (size_t)p.n * 8);
        break;
    }
    case 5: { // execute_dft_r2c(plan, in, out)
        uint64_t id = in.get<uint64_t>();
        Plan& p = g_plans.at((size_t)(id - 1));
        in.get_bytes(p.in, (size_t)p.n * 4);
        ((void(*)(void*, void*, void*))g_execute_dft_r2c)(p.plan, p.in, p.out);
        out.put_bytes(p.out, (size_t)(p.n / 2 + 1) * 8);
        break;
    }
    case 6: { // destroy_plan
        uint64_t id = in.get<uint64_t>();
        Plan& p = g_plans.at((size_t)(id - 1));
        if (p.plan) ((void(*)(void*))g_destroy_plan)(p.plan);
        xfree(p.in);
        xfree(p.out);
        p.plan = nullptr;
        break;
    }
    default:
        srv::die("fftw bad fn %u", fn & 0xFFFF);
    }
}

static bool _load_wrap(void* h) { return srv_fftw_load(h); }
static void _handle_wrap(uint32_t fn, BufRd& in, Buf& out) { srv_fftw_handle(fn, in, out); }
const SvrLib srv_lib_fftw = { SHIM_LIB_FFTW3F, _load_wrap, _handle_wrap };
