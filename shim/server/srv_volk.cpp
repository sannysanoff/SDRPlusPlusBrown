// volk server handler: replays vector kernels on the real libvolk.
#include "server.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace {

struct Cplx { float re, im; };

void** g_slots[28];
static inline void* vfn(int i) { return *g_slots[i]; }
void* abuf(size_t n) { void* p = nullptr; if (posix_memalign(&p, 64, n ? n : 64) != 0) abort(); return p; }

const char* const kNames[28] = { "volk_16i_s32f_convert_32f", "volk_32f_accumulator_s32f", "volk_32f_expfast_32f", "volk_32f_index_max_32u", "volk_32f_s32f_add_32f", "volk_32f_s32f_convert_16i", "volk_32f_s32f_convert_32i", "volk_32f_s32f_convert_8i", "volk_32f_s32f_multiply_32f", "volk_32f_x2_add_32f", "volk_32f_x2_divide_32f", "volk_32f_x2_dot_prod_32f", "volk_32f_x2_interleave_32fc", "volk_32f_x2_multiply_32f", "volk_32f_x2_subtract_32f", "volk_32fc_32f_dot_prod_32fc", "volk_32fc_32f_multiply_32fc", "volk_32fc_conjugate_32fc", "volk_32fc_deinterleave_real_32f", "volk_32fc_magnitude_32f", "volk_32fc_s32f_power_spectrum_32f", "volk_32fc_s32fc_multiply_32fc", "volk_32fc_s32fc_x2_rotator2_32fc", "volk_32fc_x2_add_32fc", "volk_32fc_x2_dot_prod_32fc", "volk_32fc_x2_multiply_32fc", "volk_32i_s32f_convert_32f", "volk_8i_s32f_convert_32f" };
} // namespace

bool srv_volk_load(void* handle) {
    for (int i = 0; i < 28; i++) {
        void* p = nullptr;
        if (!srv::sym(handle, kNames[i], &p)) return false;
        // dlsym yields the address of libvolk's function-pointer variable;
        // keep the slot and re-read it per call so the first dispatcher call
        // can install the selected arch implementation in that slot.
        g_slots[i] = (void**)p;
    }
    return true;
}

void srv_volk_handle(uint32_t fn, BufRd& in, Buf& out) {
    uint32_t idx = fn & 0xFFFF;
    uint32_t n = in.get<uint32_t>();
    switch (idx) {
    case 1: {
        float* v0 = (float*)abuf((size_t)n * 4);
        int16_t* v1 = (int16_t*)abuf((size_t)n * 2); in.get_bytes(v1, (size_t)n * 2);
        float v2 = in.get<float>();
        ((void(*)(float*, int16_t*, float, uint32_t))vfn(0))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 2: {
        float v0{};
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        ((void(*)(float*, float*, uint32_t))vfn(1))(&v0, v1, n);
        out.put_bytes(&v0, sizeof(v0));
        free(v1);
        break; }
    case 3: {
        float* v0 = (float*)abuf((size_t)n * 4);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        ((void(*)(float*, float*, uint32_t))vfn(2))(v0, v1, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 4: {
        uint32_t v0{};
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        ((void(*)(uint32_t*, float*, uint32_t))vfn(3))(&v0, v1, n);
        out.put_bytes(&v0, sizeof(v0));
        free(v1);
        break; }
    case 5: {
        float* v0 = (float*)abuf((size_t)n * 4);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float v2 = in.get<float>();
        ((void(*)(float*, float*, float, uint32_t))vfn(4))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 6: {
        int16_t* v0 = (int16_t*)abuf((size_t)n * 2);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float v2 = in.get<float>();
        ((void(*)(int16_t*, float*, float, uint32_t))vfn(5))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 2);
        free(v0);
        free(v1);
        break; }
    case 7: {
        int32_t* v0 = (int32_t*)abuf((size_t)n * 4);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float v2 = in.get<float>();
        ((void(*)(int32_t*, float*, float, uint32_t))vfn(6))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 8: {
        int8_t* v0 = (int8_t*)abuf((size_t)n * 1);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float v2 = in.get<float>();
        ((void(*)(int8_t*, float*, float, uint32_t))vfn(7))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 1);
        free(v0);
        free(v1);
        break; }
    case 9: {
        float* v0 = (float*)abuf((size_t)n * 4);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float v2 = in.get<float>();
        ((void(*)(float*, float*, float, uint32_t))vfn(8))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 10: {
        float* v0 = (float*)abuf((size_t)n * 4);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float* v2 = (float*)abuf((size_t)n * 4); in.get_bytes(v2, (size_t)n * 4);
        ((void(*)(float*, float*, float*, uint32_t))vfn(9))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        free(v2);
        break; }
    case 11: {
        float* v0 = (float*)abuf((size_t)n * 4);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float* v2 = (float*)abuf((size_t)n * 4); in.get_bytes(v2, (size_t)n * 4);
        ((void(*)(float*, float*, float*, uint32_t))vfn(10))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        free(v2);
        break; }
    case 12: {
        float v0{};
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float* v2 = (float*)abuf((size_t)n * 4); in.get_bytes(v2, (size_t)n * 4);
        ((void(*)(float*, float*, float*, uint32_t))vfn(11))(&v0, v1, v2, n);
        out.put_bytes(&v0, sizeof(v0));
        free(v1);
        free(v2);
        break; }
    case 13: {
        Cplx* v0 = (Cplx*)abuf((size_t)n * 8);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float* v2 = (float*)abuf((size_t)n * 4); in.get_bytes(v2, (size_t)n * 4);
        ((void(*)(Cplx*, float*, float*, uint32_t))vfn(12))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 8);
        free(v0);
        free(v1);
        free(v2);
        break; }
    case 14: {
        float* v0 = (float*)abuf((size_t)n * 4);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float* v2 = (float*)abuf((size_t)n * 4); in.get_bytes(v2, (size_t)n * 4);
        ((void(*)(float*, float*, float*, uint32_t))vfn(13))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        free(v2);
        break; }
    case 15: {
        float* v0 = (float*)abuf((size_t)n * 4);
        float* v1 = (float*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float* v2 = (float*)abuf((size_t)n * 4); in.get_bytes(v2, (size_t)n * 4);
        ((void(*)(float*, float*, float*, uint32_t))vfn(14))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        free(v2);
        break; }
    case 16: {
        Cplx v0{};
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        float* v2 = (float*)abuf((size_t)n * 4); in.get_bytes(v2, (size_t)n * 4);
        ((void(*)(Cplx*, Cplx*, float*, uint32_t))vfn(15))(&v0, v1, v2, n);
        out.put_bytes(&v0, sizeof(v0));
        free(v1);
        free(v2);
        break; }
    case 17: {
        Cplx* v0 = (Cplx*)abuf((size_t)n * 8);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        float* v2 = (float*)abuf((size_t)n * 4); in.get_bytes(v2, (size_t)n * 4);
        ((void(*)(Cplx*, Cplx*, float*, uint32_t))vfn(16))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 8);
        free(v0);
        free(v1);
        free(v2);
        break; }
    case 18: {
        Cplx* v0 = (Cplx*)abuf((size_t)n * 8);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        ((void(*)(Cplx*, Cplx*, uint32_t))vfn(17))(v0, v1, n);
        out.put_bytes(v0, (size_t)n * 8);
        free(v0);
        free(v1);
        break; }
    case 19: {
        float* v0 = (float*)abuf((size_t)n * 4);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        ((void(*)(float*, Cplx*, uint32_t))vfn(18))(v0, v1, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 20: {
        float* v0 = (float*)abuf((size_t)n * 4);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        ((void(*)(float*, Cplx*, uint32_t))vfn(19))(v0, v1, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 21: {
        float* v0 = (float*)abuf((size_t)n * 4);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        float v2 = in.get<float>();
        ((void(*)(float*, Cplx*, float, uint32_t))vfn(20))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 22: {
        Cplx* v0 = (Cplx*)abuf((size_t)n * 8);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        Cplx v2; in.get_bytes(&v2, sizeof(v2));
        ((void(*)(Cplx*, Cplx*, Cplx, uint32_t))vfn(21))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 8);
        free(v0);
        free(v1);
        break; }
    case 23: {
        Cplx* v0 = (Cplx*)abuf((size_t)n * 8);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        Cplx v2{}; in.get_bytes(&v2, sizeof(v2));
        Cplx v3{}; in.get_bytes(&v3, sizeof(v3));
        ((void(*)(Cplx*, Cplx*, Cplx*, Cplx*, uint32_t))vfn(22))(v0, v1, &v2, &v3, n);
        out.put_bytes(v0, (size_t)n * 8);
        out.put_bytes(&v3, sizeof(v3));
        free(v0);
        free(v1);
        break; }
    case 24: {
        Cplx* v0 = (Cplx*)abuf((size_t)n * 8);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        Cplx* v2 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v2, (size_t)n * 8);
        ((void(*)(Cplx*, Cplx*, Cplx*, uint32_t))vfn(23))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 8);
        free(v0);
        free(v1);
        free(v2);
        break; }
    case 25: {
        Cplx v0{};
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        Cplx* v2 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v2, (size_t)n * 8);
        ((void(*)(Cplx*, Cplx*, Cplx*, uint32_t))vfn(24))(&v0, v1, v2, n);
        out.put_bytes(&v0, sizeof(v0));
        free(v1);
        free(v2);
        break; }
    case 26: {
        Cplx* v0 = (Cplx*)abuf((size_t)n * 8);
        Cplx* v1 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v1, (size_t)n * 8);
        Cplx* v2 = (Cplx*)abuf((size_t)n * 8); in.get_bytes(v2, (size_t)n * 8);
        ((void(*)(Cplx*, Cplx*, Cplx*, uint32_t))vfn(25))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 8);
        free(v0);
        free(v1);
        free(v2);
        break; }
    case 27: {
        float* v0 = (float*)abuf((size_t)n * 4);
        int32_t* v1 = (int32_t*)abuf((size_t)n * 4); in.get_bytes(v1, (size_t)n * 4);
        float v2 = in.get<float>();
        ((void(*)(float*, int32_t*, float, uint32_t))vfn(26))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 28: {
        float* v0 = (float*)abuf((size_t)n * 4);
        int8_t* v1 = (int8_t*)abuf((size_t)n * 1); in.get_bytes(v1, (size_t)n * 1);
        float v2 = in.get<float>();
        ((void(*)(float*, int8_t*, float, uint32_t))vfn(27))(v0, v1, v2, n);
        out.put_bytes(v0, (size_t)n * 4);
        free(v0);
        free(v1);
        break; }
    case 29: {
        uint32_t tapsN = n;
        uint32_t cnt = in.get<uint32_t>();
        uint32_t outStride = in.get<uint32_t>();
        uint32_t inStride = in.get<uint32_t>();
        float* taps = (float*)abuf((size_t)tapsN * 4);
        if (tapsN) in.get_bytes(taps, (size_t)tapsN * 4);
        size_t span = cnt ? ((size_t)(cnt - 1) * inStride + (size_t)tapsN * 8) : 0;
        uint8_t* inbuf = (uint8_t*)abuf(span ? span : 1);
        if (span) in.get_bytes(inbuf, span);
        uint8_t* res = (uint8_t*)abuf((size_t)cnt * 8);
        for (uint32_t j = 0; j < cnt; j++) {
            ((void(*)(Cplx*, Cplx*, float*, uint32_t))vfn(15))((Cplx*)(res + (size_t)j * 8), (Cplx*)(inbuf + (size_t)j * inStride), taps, tapsN);
        }
        out.put_bytes(res, (size_t)cnt * 8);
        (void)outStride;
        free(inbuf); free(taps); free(res);
        break; }
    case 30: {
        uint32_t tapsN = n;
        uint32_t cnt = in.get<uint32_t>();
        uint32_t outStride = in.get<uint32_t>();
        uint32_t inStride = in.get<uint32_t>();
        float* taps = (float*)abuf((size_t)tapsN * 4);
        if (tapsN) in.get_bytes(taps, (size_t)tapsN * 4);
        size_t span = cnt ? ((size_t)(cnt - 1) * inStride + (size_t)tapsN * 4) : 0;
        uint8_t* inbuf = (uint8_t*)abuf(span ? span : 1);
        if (span) in.get_bytes(inbuf, span);
        float* res = (float*)abuf((size_t)cnt * 4);
        for (uint32_t j = 0; j < cnt; j++) {
            ((void(*)(float*, float*, float*, uint32_t))vfn(11))(&res[j], (float*)(inbuf + (size_t)j * inStride), taps, tapsN);
        }
        out.put_bytes(res, (size_t)cnt * 4);
        (void)outStride;
        free(inbuf); free(taps); free(res);
        break; }
    case 31: {
        uint32_t tapsN = n;
        uint32_t cnt = in.get<uint32_t>();
        uint32_t outStride = in.get<uint32_t>();
        uint32_t inStride = in.get<uint32_t>();
        Cplx* taps = (Cplx*)abuf((size_t)tapsN * 8);
        if (tapsN) in.get_bytes(taps, (size_t)tapsN * 8);
        size_t span = cnt ? ((size_t)(cnt - 1) * inStride + (size_t)tapsN * 8) : 0;
        uint8_t* inbuf = (uint8_t*)abuf(span ? span : 1);
        if (span) in.get_bytes(inbuf, span);
        uint8_t* res = (uint8_t*)abuf((size_t)cnt * 8);
        for (uint32_t j = 0; j < cnt; j++) {
            ((void(*)(Cplx*, Cplx*, Cplx*, uint32_t))vfn(24))((Cplx*)(res + (size_t)j * 8), (Cplx*)(inbuf + (size_t)j * inStride), taps, tapsN);
        }
        out.put_bytes(res, (size_t)cnt * 8);
        (void)outStride;
        free(inbuf); free(taps); free(res);
        break; }
    case 32: {
        uint32_t tapsPerPhase = n;
        uint32_t interp = in.get<uint32_t>();
        uint32_t decim = in.get<uint32_t>();
        uint32_t startPhase = in.get<uint32_t>();
        uint32_t startOffset = in.get<uint32_t>();
        uint32_t cnt = in.get<uint32_t>();
        uint32_t inputCount = in.get<uint32_t>();
        size_t bufElems = (size_t)tapsPerPhase + (size_t)inputCount;
        uint8_t* inbuf = (uint8_t*)abuf(bufElems * 8);
        in.get_bytes(inbuf, bufElems * 8);
        size_t bankBytes = (size_t)interp * tapsPerPhase * 4;
        float* bank = (float*)abuf(bankBytes);
        in.get_bytes(bank, bankBytes);
        uint8_t* res = (uint8_t*)abuf((size_t)cnt * 8);
        uint32_t phase = startPhase;
        uint32_t offset = startOffset;
        for (uint32_t j = 0; j < cnt; j++) {
            ((void(*)(Cplx*, Cplx*, float*, uint32_t))vfn(15))((Cplx*)(res + (size_t)j * 8),
                (Cplx*)(inbuf + (size_t)offset * 8), bank + (size_t)phase * tapsPerPhase, tapsPerPhase);
            phase += decim;
            offset += phase / interp;
            phase %= interp;
        }
        out.put_bytes(res, (size_t)cnt * 8);
        free(inbuf); free(bank); free(res);
        break; }
    case 33: {
        uint32_t tapsPerPhase = n;
        uint32_t interp = in.get<uint32_t>();
        uint32_t decim = in.get<uint32_t>();
        uint32_t startPhase = in.get<uint32_t>();
        uint32_t startOffset = in.get<uint32_t>();
        uint32_t cnt = in.get<uint32_t>();
        uint32_t inputCount = in.get<uint32_t>();
        size_t bufElems = (size_t)tapsPerPhase + (size_t)inputCount;
        float* inbuf = (float*)abuf(bufElems * 4);
        in.get_bytes(inbuf, bufElems * 4);
        size_t bankBytes = (size_t)interp * tapsPerPhase * 4;
        float* bank = (float*)abuf(bankBytes);
        in.get_bytes(bank, bankBytes);
        float* res = (float*)abuf((size_t)cnt * 4);
        uint32_t phase = startPhase;
        uint32_t offset = startOffset;
        for (uint32_t j = 0; j < cnt; j++) {
            ((void(*)(float*, float*, float*, uint32_t))vfn(11))(&res[j],
                inbuf + (size_t)offset, bank + (size_t)phase * tapsPerPhase, tapsPerPhase);
            phase += decim;
            offset += phase / interp;
            phase %= interp;
        }
        out.put_bytes(res, (size_t)cnt * 4);
        free(inbuf); free(bank); free(res);
        break; }
    default: srv::die("volk bad fn %u", idx);
    }

}
static bool _load_wrap(void* h) { return srv_volk_load(h); }
static void _handle_wrap(uint32_t fn, BufRd& in, Buf& out) { srv_volk_handle(fn, in, out); }
const SvrLib srv_lib_volk = { SHIM_LIB_VOLK, _load_wrap, _handle_wrap };
