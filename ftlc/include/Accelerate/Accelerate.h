// Minimal Accelerate surface for the FTLC build: only the vDSP FFT entry points
// used by core's optional accelerated FFT path. Calls are served by the shim.
#pragma once

typedef struct OpaqueFFTSetup* FFTSetup;

typedef struct DSPSplitComplex {
    float* realp;
    float* imagp;
} DSPSplitComplex;

typedef int FFTDirection;
typedef int FFTRadix;
typedef unsigned long vDSP_Length;
typedef long vDSP_Stride;

enum {
    kFFTDirection_Forward = +1,
    kFFTDirection_Inverse = -1
};
enum {
    kFFTRadix2 = 0,
    kFFTRadix3 = 1,
    kFFTRadix5 = 2
};
enum {
    FFT_RADIX2 = kFFTRadix2,
    FFT_RADIX3 = kFFTRadix3,
    FFT_RADIX5 = kFFTRadix5
};

#ifdef __cplusplus
extern "C" {
#endif

FFTSetup vDSP_create_fftsetup(int log2n, FFTRadix radix);
void vDSP_destroy_fftsetup(FFTSetup setup);
void vDSP_fft_zip(FFTSetup setup, const DSPSplitComplex* c, vDSP_Stride ic, vDSP_Length log2n, FFTDirection direction);

#ifdef __cplusplus
}
#endif
