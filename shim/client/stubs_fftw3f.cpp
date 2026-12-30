// fftw3f client stubs. Real FFTW plans live on the shim server; the client
// keeps the caller-side buffers and ships them for every execute.
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <fftw3.h>
#include <map>
#include <mutex>
#include <stdlib.h>
#include <string.h>

namespace {

struct FftEntry {
    uint64_t sid = 0;
    int n = 0;
    bool r2c = false;
    fftwf_complex* in_c = nullptr;
    fftwf_complex* out_c = nullptr;
    float* in_r = nullptr;
};

std::mutex g_mu;
std::map<uint64_t, FftEntry> g_plans;
uint64_t g_next = 1;

FftEntry* lookup(fftwf_plan p, uint64_t* id) {
    uint64_t k = (uint64_t)(uintptr_t)p;
    auto it = g_plans.find(k);
    if (it == g_plans.end()) { fprintf(stderr, "[shlibs] fftw: unknown plan %p\n", (void*)p); abort(); }
    *id = k;
    return &it->second;
}

} // namespace

void* fftwf_malloc(size_t n) { return malloc(n); }
void fftwf_free(void* p) { free(p); }

fftwf_plan fftwf_plan_dft_1d(int n, fftwf_complex* in, fftwf_complex* out, int sign, unsigned flags) {
    Buf a; Buf r;
    a.put<int32_t>(n);
    a.put<int32_t>(sign);
    a.put<uint32_t>(flags);
    shlibs::call(FN_FFTW_PLAN_DFT_1D, a, r);
    BufRd rd(r.data(), r.size());
    uint64_t sid = rd.get<uint64_t>();
    if (!sid) return nullptr;
    std::lock_guard<std::mutex> lk(g_mu);
    uint64_t id = g_next++;
    FftEntry e;
    e.sid = sid; e.n = n; e.r2c = false; e.in_c = in; e.out_c = out;
    g_plans[id] = e;
    return (fftwf_plan)(uintptr_t)id;
}

fftwf_plan fftwf_plan_dft_r2c_1d(int n, float* in, fftwf_complex* out, unsigned flags) {
    Buf a; Buf r;
    a.put<int32_t>(n);
    a.put<uint32_t>(flags);
    shlibs::call(FN_FFTW_PLAN_DFT_R2C_1D, a, r);
    BufRd rd(r.data(), r.size());
    uint64_t sid = rd.get<uint64_t>();
    if (!sid) return nullptr;
    std::lock_guard<std::mutex> lk(g_mu);
    uint64_t id = g_next++;
    FftEntry e;
    e.sid = sid; e.n = n; e.r2c = true; e.in_r = in; e.out_c = out;
    g_plans[id] = e;
    return (fftwf_plan)(uintptr_t)id;
}

void fftwf_execute(const fftwf_plan p) {
    uint64_t id = 0;
    FftEntry e;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        FftEntry* pe = lookup(p, &id);
        e = *pe;
    }
    Buf a; Buf r;
    a.put<uint64_t>(e.sid);
    if (e.r2c) {
        a.put_bytes(e.in_r, (size_t)e.n * sizeof(float));
        shlibs::call(FN_FFTW_EXECUTE, a, r);
        BufRd rd(r.data(), r.size());
        rd.get_bytes(e.out_c, (size_t)(e.n / 2 + 1) * sizeof(fftwf_complex));
    }
    else {
        a.put_bytes(e.in_c, (size_t)e.n * sizeof(fftwf_complex));
        shlibs::call(FN_FFTW_EXECUTE, a, r);
        BufRd rd(r.data(), r.size());
        rd.get_bytes(e.out_c, (size_t)e.n * sizeof(fftwf_complex));
    }
}

void fftwf_execute_dft(const fftwf_plan p, fftwf_complex* in, fftwf_complex* out) {
    uint64_t id = 0;
    FftEntry e;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        FftEntry* pe = lookup(p, &id);
        e = *pe;
    }
    Buf a; Buf r;
    a.put<uint64_t>(e.sid);
    a.put_bytes(in, (size_t)e.n * sizeof(fftwf_complex));
    shlibs::call(FN_FFTW_EXECUTE_DFT, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(out, (size_t)e.n * sizeof(fftwf_complex));
}

void fftwf_execute_dft_r2c(const fftwf_plan p, float* in, fftwf_complex* out) {
    uint64_t id = 0;
    FftEntry e;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        FftEntry* pe = lookup(p, &id);
        e = *pe;
    }
    Buf a; Buf r;
    a.put<uint64_t>(e.sid);
    a.put_bytes(in, (size_t)e.n * sizeof(float));
    shlibs::call(FN_FFTW_EXECUTE_DFT_R2C, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(out, (size_t)(e.n / 2 + 1) * sizeof(fftwf_complex));
}

void fftwf_destroy_plan(fftwf_plan p) {
    uint64_t id = 0;
    FftEntry e;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        FftEntry* pe = lookup(p, &id);
        e = *pe;
        g_plans.erase(id);
    }
    Buf a; Buf r;
    a.put<uint64_t>(e.sid);
    shlibs::call(FN_FFTW_DESTROY_PLAN, a, r);
}
