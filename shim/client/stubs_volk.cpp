// volk client stubs: vector kernels forwarded to the shim server.
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <volk/volk.h>
#include <stdlib.h>
#include <string.h>

namespace {

void shl_volk_16i_s32f_convert_32f(float* v0, const int16_t* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 2);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_16I_S32F_CONVERT_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32f_accumulator_s32f(float* v0, const float* v1, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_ACCUMULATOR_S32F, a, r);
    BufRd rd(r.data(), r.size());
    *v0 = rd.get<float>();
}
void shl_volk_32f_expfast_32f(float* v0, const float* v1, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_EXPFAST_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32f_index_max_32u(uint32_t* v0, const float* v1, uint32_t num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_INDEX_MAX_32U, a, r);
    BufRd rd(r.data(), r.size());
    *v0 = rd.get<uint32_t>();
}
void shl_volk_32f_s32f_add_32f(float* v0, const float* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_32F_S32F_ADD_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32f_s32f_convert_16i(int16_t* v0, const float* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_32F_S32F_CONVERT_16I, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 2);
}
void shl_volk_32f_s32f_convert_32i(int32_t* v0, const float* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_32F_S32F_CONVERT_32I, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32f_s32f_convert_8i(int8_t* v0, const float* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_32F_S32F_CONVERT_8I, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 1);
}
void shl_volk_32f_s32f_multiply_32f(float* v0, const float* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_32F_S32F_MULTIPLY_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32f_x2_add_32f(float* v0, const float* v1, const float* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put_bytes(v2, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_X2_ADD_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32f_x2_divide_32f(float* v0, const float* v1, const float* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put_bytes(v2, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_X2_DIVIDE_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32f_x2_dot_prod_32f(float* v0, const float* v1, const float* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put_bytes(v2, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_X2_DOT_PROD_32F, a, r);
    BufRd rd(r.data(), r.size());
    *v0 = rd.get<float>();
}
void shl_volk_32f_x2_interleave_32fc(lv_32fc_t* v0, const float* v1, const float* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put_bytes(v2, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_X2_INTERLEAVE_32FC, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 8);
}
void shl_volk_32f_x2_multiply_32f(float* v0, const float* v1, const float* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put_bytes(v2, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_X2_MULTIPLY_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32f_x2_subtract_32f(float* v0, const float* v1, const float* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put_bytes(v2, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32F_X2_SUBTRACT_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32fc_32f_dot_prod_32fc(lv_32fc_t* v0, const lv_32fc_t* v1, const float* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    a.put_bytes(v2, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32FC_32F_DOT_PROD_32FC, a, r);
    BufRd rd(r.data(), r.size());
    *v0 = rd.get<lv_32fc_t>();
}
void shl_volk_32fc_32f_multiply_32fc(lv_32fc_t* v0, const lv_32fc_t* v1, const float* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    a.put_bytes(v2, (size_t)num_points * 4);
    shlibs::call(FN_VOLK_32FC_32F_MULTIPLY_32FC, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 8);
}
void shl_volk_32fc_conjugate_32fc(lv_32fc_t* v0, const lv_32fc_t* v1, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    shlibs::call(FN_VOLK_32FC_CONJUGATE_32FC, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 8);
}
void shl_volk_32fc_deinterleave_real_32f(float* v0, const lv_32fc_t* v1, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    shlibs::call(FN_VOLK_32FC_DEINTERLEAVE_REAL_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32fc_magnitude_32f(float* v0, const lv_32fc_t* v1, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    shlibs::call(FN_VOLK_32FC_MAGNITUDE_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32fc_s32f_power_spectrum_32f(float* v0, const lv_32fc_t* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_32FC_S32F_POWER_SPECTRUM_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_32fc_s32fc_multiply_32fc(lv_32fc_t* v0, const lv_32fc_t* v1, lv_32fc_t v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    a.put<lv_32fc_t>(v2);
    shlibs::call(FN_VOLK_32FC_S32FC_MULTIPLY_32FC, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 8);
}
void shl_volk_32fc_s32fc_x2_rotator2_32fc(lv_32fc_t* v0, const lv_32fc_t* v1, const lv_32fc_t* v2, lv_32fc_t* v3, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    a.put_bytes(v2, sizeof(lv_32fc_t));
    a.put_bytes(v3, sizeof(lv_32fc_t));
    shlibs::call(FN_VOLK_32FC_S32FC_X2_ROTATOR2_32FC, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 8);
    rd.get_bytes(v3, sizeof(lv_32fc_t));
}
void shl_volk_32fc_x2_add_32fc(lv_32fc_t* v0, const lv_32fc_t* v1, const lv_32fc_t* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    a.put_bytes(v2, (size_t)num_points * 8);
    shlibs::call(FN_VOLK_32FC_X2_ADD_32FC, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 8);
}
void shl_volk_32fc_x2_dot_prod_32fc(lv_32fc_t* v0, const lv_32fc_t* v1, const lv_32fc_t* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    a.put_bytes(v2, (size_t)num_points * 8);
    shlibs::call(FN_VOLK_32FC_X2_DOT_PROD_32FC, a, r);
    BufRd rd(r.data(), r.size());
    *v0 = rd.get<lv_32fc_t>();
}
void shl_volk_32fc_x2_multiply_32fc(lv_32fc_t* v0, const lv_32fc_t* v1, const lv_32fc_t* v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 8);
    a.put_bytes(v2, (size_t)num_points * 8);
    shlibs::call(FN_VOLK_32FC_X2_MULTIPLY_32FC, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 8);
}
void shl_volk_32i_s32f_convert_32f(float* v0, const int32_t* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 4);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_32I_S32F_CONVERT_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}
void shl_volk_8i_s32f_convert_32f(float* v0, const int8_t* v1, float v2, unsigned int num_points) {
    Buf a; Buf r;
    a.put<uint32_t>(num_points);
    a.put_bytes(v1, (size_t)num_points * 1);
    a.put<float>(v2);
    shlibs::call(FN_VOLK_8I_S32F_CONVERT_32F, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(v0, (size_t)num_points * 4);
}

} // namespace

extern "C" void volk_32fc_32f_dot_prod_batch(void* out, unsigned int outStride, const void* in,
                                             unsigned int inStride, const float* taps,
                                             unsigned int tapsSize, unsigned int count) {
    if (!count) return;
    Buf a; Buf r;
    a.put<uint32_t>(tapsSize);
    a.put<uint32_t>(count);
    a.put<uint32_t>(outStride);
    a.put<uint32_t>(inStride);
    a.put_bytes(taps, (size_t)tapsSize * 4);
    size_t span = (size_t)(count - 1) * inStride + (size_t)tapsSize * 8;
    a.put_bytes(in, span);
    shlibs::call(FN_VOLK_32FC_32F_DOT_PROD_BATCH, a, r);
    const uint8_t* src = r.data();
    if (outStride == 8) memcpy(out, src, (size_t)count * 8);
    else { for (unsigned int j = 0; j < count; j++) memcpy((uint8_t*)out + (size_t)j * outStride, src + (size_t)j * 8, 8); }
}
extern "C" void volk_32f_x2_dot_prod_batch(float* out, unsigned int outStride, const void* in,
                                           unsigned int inStride, const float* taps,
                                           unsigned int tapsSize, unsigned int count) {
    if (!count) return;
    Buf a; Buf r;
    a.put<uint32_t>(tapsSize);
    a.put<uint32_t>(count);
    a.put<uint32_t>(outStride);
    a.put<uint32_t>(inStride);
    a.put_bytes(taps, (size_t)tapsSize * 4);
    size_t span = (size_t)(count - 1) * inStride + (size_t)tapsSize * 4;
    a.put_bytes(in, span);
    shlibs::call(FN_VOLK_32F_X2_DOT_PROD_BATCH, a, r);
    const uint8_t* src = r.data();
    if (outStride == 4) memcpy(out, src, (size_t)count * 4);
    else { for (unsigned int j = 0; j < count; j++) memcpy((uint8_t*)out + (size_t)j * outStride, src + (size_t)j * 4, 4); }
}
extern "C" void volk_32fc_x2_dot_prod_batch(void* out, unsigned int outStride, const void* in,
                                            unsigned int inStride, const void* taps,
                                            unsigned int tapsSize, unsigned int count) {
    if (!count) return;
    Buf a; Buf r;
    a.put<uint32_t>(tapsSize);
    a.put<uint32_t>(count);
    a.put<uint32_t>(outStride);
    a.put<uint32_t>(inStride);
    a.put_bytes(taps, (size_t)tapsSize * 8);
    size_t span = (size_t)(count - 1) * inStride + (size_t)tapsSize * 8;
    a.put_bytes(in, span);
    shlibs::call(FN_VOLK_32FC_X2_DOT_PROD_BATCH, a, r);
    const uint8_t* src = r.data();
    if (outStride == 8) memcpy(out, src, (size_t)count * 8);
    else { for (unsigned int j = 0; j < count; j++) memcpy((uint8_t*)out + (size_t)j * outStride, src + (size_t)j * 8, 8); }
}
extern "C" void volk_32fc_32f_phase_dot_batch(void* out, const void* buffer, unsigned int tapsPerPhase,
                                               const float* const* phases, unsigned int interp,
                                               unsigned int decim, unsigned int startPhase,
                                               unsigned int startOffset, unsigned int count,
                                               unsigned int inputCount) {
    if (!count) return;
    Buf a; Buf r;
    a.put<uint32_t>(tapsPerPhase);
    a.put<uint32_t>(interp);
    a.put<uint32_t>(decim);
    a.put<uint32_t>(startPhase);
    a.put<uint32_t>(startOffset);
    a.put<uint32_t>(count);
    a.put<uint32_t>(inputCount);
    a.put_bytes(buffer, (size_t)(tapsPerPhase + inputCount) * 8);
    for (unsigned int p = 0; p < interp; p++) a.put_bytes(phases[p], (size_t)tapsPerPhase * 4);
    shlibs::call(FN_VOLK_32FC_32F_PHASE_DOT_BATCH, a, r);
    memcpy(out, r.data(), (size_t)count * 8);
}
extern "C" void volk_32f_x2_phase_dot_batch(float* out, const void* buffer, unsigned int tapsPerPhase,
                                            const float* const* phases, unsigned int interp,
                                            unsigned int decim, unsigned int startPhase,
                                            unsigned int startOffset, unsigned int count,
                                            unsigned int inputCount) {
    if (!count) return;
    Buf a; Buf r;
    a.put<uint32_t>(tapsPerPhase);
    a.put<uint32_t>(interp);
    a.put<uint32_t>(decim);
    a.put<uint32_t>(startPhase);
    a.put<uint32_t>(startOffset);
    a.put<uint32_t>(count);
    a.put<uint32_t>(inputCount);
    a.put_bytes(buffer, (size_t)(tapsPerPhase + inputCount) * 4);
    for (unsigned int p = 0; p < interp; p++) a.put_bytes(phases[p], (size_t)tapsPerPhase * 4);
    shlibs::call(FN_VOLK_32F_X2_PHASE_DOT_BATCH, a, r);
    memcpy(out, r.data(), (size_t)count * 4);
}
// volk allocation helpers are local: the buffers never reach libvolk, every
// kernel ships its data over the shim channel.
void* volk_malloc(size_t size, size_t alignment) {
    (void)alignment;
    return malloc(size);
}
void volk_free(void* ptr) { free(ptr); }
size_t volk_get_alignment(void) { return 16; }

p_16i_s32f_convert_32f volk_16i_s32f_convert_32f = shl_volk_16i_s32f_convert_32f;
p_32f_accumulator_s32f volk_32f_accumulator_s32f = shl_volk_32f_accumulator_s32f;
p_32f_expfast_32f volk_32f_expfast_32f = shl_volk_32f_expfast_32f;
p_32f_index_max_32u volk_32f_index_max_32u = shl_volk_32f_index_max_32u;
p_32f_s32f_add_32f volk_32f_s32f_add_32f = shl_volk_32f_s32f_add_32f;
p_32f_s32f_convert_16i volk_32f_s32f_convert_16i = shl_volk_32f_s32f_convert_16i;
p_32f_s32f_convert_32i volk_32f_s32f_convert_32i = shl_volk_32f_s32f_convert_32i;
p_32f_s32f_convert_8i volk_32f_s32f_convert_8i = shl_volk_32f_s32f_convert_8i;
p_32f_s32f_multiply_32f volk_32f_s32f_multiply_32f = shl_volk_32f_s32f_multiply_32f;
p_32f_x2_add_32f volk_32f_x2_add_32f = shl_volk_32f_x2_add_32f;
p_32f_x2_divide_32f volk_32f_x2_divide_32f = shl_volk_32f_x2_divide_32f;
p_32f_x2_dot_prod_32f volk_32f_x2_dot_prod_32f = shl_volk_32f_x2_dot_prod_32f;
p_32f_x2_interleave_32fc volk_32f_x2_interleave_32fc = shl_volk_32f_x2_interleave_32fc;
p_32f_x2_multiply_32f volk_32f_x2_multiply_32f = shl_volk_32f_x2_multiply_32f;
p_32f_x2_subtract_32f volk_32f_x2_subtract_32f = shl_volk_32f_x2_subtract_32f;
p_32fc_32f_dot_prod_32fc volk_32fc_32f_dot_prod_32fc = shl_volk_32fc_32f_dot_prod_32fc;
p_32fc_32f_multiply_32fc volk_32fc_32f_multiply_32fc = shl_volk_32fc_32f_multiply_32fc;
p_32fc_conjugate_32fc volk_32fc_conjugate_32fc = shl_volk_32fc_conjugate_32fc;
p_32fc_deinterleave_real_32f volk_32fc_deinterleave_real_32f = shl_volk_32fc_deinterleave_real_32f;
p_32fc_magnitude_32f volk_32fc_magnitude_32f = shl_volk_32fc_magnitude_32f;
p_32fc_s32f_power_spectrum_32f volk_32fc_s32f_power_spectrum_32f = shl_volk_32fc_s32f_power_spectrum_32f;
p_32fc_s32fc_multiply_32fc volk_32fc_s32fc_multiply_32fc = shl_volk_32fc_s32fc_multiply_32fc;
p_32fc_s32fc_x2_rotator2_32fc volk_32fc_s32fc_x2_rotator2_32fc = shl_volk_32fc_s32fc_x2_rotator2_32fc;
p_32fc_x2_add_32fc volk_32fc_x2_add_32fc = shl_volk_32fc_x2_add_32fc;
p_32fc_x2_dot_prod_32fc volk_32fc_x2_dot_prod_32fc = shl_volk_32fc_x2_dot_prod_32fc;
p_32fc_x2_multiply_32fc volk_32fc_x2_multiply_32fc = shl_volk_32fc_x2_multiply_32fc;
p_32i_s32f_convert_32f volk_32i_s32f_convert_32f = shl_volk_32i_s32f_convert_32f;
p_8i_s32f_convert_32f volk_8i_s32f_convert_32f = shl_volk_8i_s32f_convert_32f;