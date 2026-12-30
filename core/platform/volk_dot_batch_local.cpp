// Local implementation of the batched VOLK helpers: the same per-sample VOLK
// kernels, called in a loop here instead of travelling over the shlibs RPC.
#include <dsp/volk_dot_batch.h>
#include <volk/volk.h>

extern "C" void volk_32fc_32f_dot_prod_batch(void* out, unsigned int outStride, const void* in,
                                             unsigned int inStride, const float* taps,
                                             unsigned int tapsSize, unsigned int count) {
    char* o = (char*)out;
    const char* i = (const char*)in;
    for (unsigned int j = 0; j < count; j++) {
        volk_32fc_32f_dot_prod_32fc((lv_32fc_t*)(o + (size_t)j * outStride),
                                    (const lv_32fc_t*)(i + (size_t)j * inStride), taps, tapsSize);
    }
}

extern "C" void volk_32f_x2_dot_prod_batch(float* out, unsigned int outStride, const void* in,
                                           unsigned int inStride, const float* taps,
                                           unsigned int tapsSize, unsigned int count) {
    char* o = (char*)out;
    const char* i = (const char*)in;
    for (unsigned int j = 0; j < count; j++) {
        volk_32f_x2_dot_prod_32f((float*)(o + (size_t)j * outStride),
                                 (const float*)(i + (size_t)j * inStride), taps, tapsSize);
    }
}

extern "C" void volk_32fc_x2_dot_prod_batch(void* out, unsigned int outStride, const void* in,
                                            unsigned int inStride, const void* taps,
                                            unsigned int tapsSize, unsigned int count) {
    char* o = (char*)out;
    const char* i = (const char*)in;
    for (unsigned int j = 0; j < count; j++) {
        volk_32fc_x2_dot_prod_32fc((lv_32fc_t*)(o + (size_t)j * outStride),
                                   (const lv_32fc_t*)(i + (size_t)j * inStride),
                                   (const lv_32fc_t*)taps, tapsSize);
    }
}

extern "C" void volk_32fc_32f_phase_dot_batch(void* out, const void* buffer, unsigned int tapsPerPhase,
                                              const float* const* phases, unsigned int interp,
                                              unsigned int decim, unsigned int startPhase,
                                              unsigned int startOffset, unsigned int count, unsigned int inputCount) {
    (void)inputCount;
    unsigned int phase = startPhase;
    unsigned int offset = startOffset;
    for (unsigned int j = 0; j < count; j++) {
        volk_32fc_32f_dot_prod_32fc((lv_32fc_t*)((char*)out + (size_t)j * 8),
                                    (const lv_32fc_t*)((const char*)buffer + (size_t)offset * 8),
                                    phases[phase], tapsPerPhase);
        phase += decim;
        offset += phase / interp;
        phase %= interp;
    }
}

extern "C" void volk_32f_x2_phase_dot_batch(float* out, const void* buffer, unsigned int tapsPerPhase,
                                            const float* const* phases, unsigned int interp,
                                            unsigned int decim, unsigned int startPhase,
                                            unsigned int startOffset, unsigned int count, unsigned int inputCount) {
    (void)inputCount;
    unsigned int phase = startPhase;
    unsigned int offset = startOffset;
    for (unsigned int j = 0; j < count; j++) {
        volk_32f_x2_dot_prod_32f(&out[j], (const float*)buffer + offset, phases[phase], tapsPerPhase);
        phase += decim;
        offset += phase / interp;
        phase %= interp;
    }
}
