// vDSP (Accelerate) client stubs.
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <Accelerate/Accelerate.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

FFTSetup vDSP_create_fftsetup(int log2n, FFTRadix radix) {
    Buf a; Buf r;
    a.put<int32_t>(log2n);
    a.put<int32_t>(radix);
    shlibs::call(FN_VDSP_CREATE_FFTSETUP, a, r);
    BufRd rd(r.data(), r.size());
    return (FFTSetup)(uintptr_t)rd.get<uint64_t>();
}

void vDSP_destroy_fftsetup(FFTSetup setup) {
    Buf a; Buf r;
    a.put<uint64_t>((uint64_t)(uintptr_t)setup);
    shlibs::call(FN_VDSP_DESTROY_FFTSETUP, a, r);
}

void vDSP_fft_zip(FFTSetup setup, const DSPSplitComplex* c, vDSP_Stride ic, vDSP_Length log2n, FFTDirection direction) {
    (void)ic;
    size_t n = (size_t)1 << log2n;
    Buf a; Buf r;
    a.put<uint64_t>((uint64_t)(uintptr_t)setup);
    a.put<uint32_t>((uint32_t)log2n);
    a.put<int32_t>(direction);
    a.put_bytes(c->realp, n * sizeof(float));
    a.put_bytes(c->imagp, n * sizeof(float));
    shlibs::call(FN_VDSP_FFT_ZIP, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(c->realp, n * sizeof(float));
    rd.get_bytes(c->imagp, n * sizeof(float));
}
