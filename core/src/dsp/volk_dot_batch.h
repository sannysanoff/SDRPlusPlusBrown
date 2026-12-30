// Batched VOLK dot-product helpers. A batch carries many consecutive FIR
// outputs in one call: the local implementation loops over the per-sample VOLK
// kernels, the shlibs build forwards the whole batch over one RPC.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void volk_32fc_32f_dot_prod_batch(void* out, unsigned int outStride, const void* in,
                                  unsigned int inStride, const float* taps,
                                  unsigned int tapsSize, unsigned int count);
void volk_32f_x2_dot_prod_batch(float* out, unsigned int outStride, const void* in,
                                unsigned int inStride, const float* taps,
                                unsigned int tapsSize, unsigned int count);
void volk_32fc_x2_dot_prod_batch(void* out, unsigned int outStride, const void* in,
                                 unsigned int inStride, const void* taps,
                                 unsigned int tapsSize, unsigned int count);
// Polyphase resampler batch: repeats the phase/offset walk over the buffer
// using the supplied phase bank.
void volk_32fc_32f_phase_dot_batch(void* out, const void* buffer, unsigned int tapsPerPhase,
                                   const float* const* phases, unsigned int interp,
                                   unsigned int decim, unsigned int startPhase,
                                   unsigned int startOffset, unsigned int count, unsigned int inputCount);
void volk_32f_x2_phase_dot_batch(float* out, const void* buffer, unsigned int tapsPerPhase,
                                 const float* const* phases, unsigned int interp,
                                 unsigned int decim, unsigned int startPhase,
                                 unsigned int startOffset, unsigned int count, unsigned int inputCount);
#ifdef __cplusplus
}
#endif
