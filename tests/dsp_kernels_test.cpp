#include <dsp/volk_dot_batch.h>
#include <dsp/types.h>
#include <utils/flog.h>
#include <json.hpp>
#include <volk/volk.h>
#include "test_runner.h"
#include "test_utils.h"
#include <cmath>
#include <complex>
#include <cstring>
#include <vector>

// Unit tests for the batched VOLK helpers declared in dsp/volk_dot_batch.h.
// The reference code is the per-sample loop that the batched call replaced, so
// a mismatch means the batch layer changed the arithmetic.
namespace {

static bool near(float a, float b) {
    float d = a - b;
    if (d < 0) { d = -d; }
    float m = std::fabs(a) > std::fabs(b) ? std::fabs(a) : std::fabs(b);
    return d <= 1e-6f * (1.0f + m);
}

static std::vector<float> randomFloats(size_t n, unsigned seed) {
    std::vector<float> v(n);
    unsigned s = seed;
    for (size_t i = 0; i < n; i++) {
        s = s * 1664525u + 1013904223u;
        v[i] = ((float)(s >> 8) / 16777216.0f) * 2.0f - 1.0f;
    }
    return v;
}

// --- FIR: full-rate convolution, one output per input sample ---
static void checkFir32f() {
    const int taps = 17;
    const int count = 512;
    std::vector<float> buf = randomFloats(count + taps, 1);
    std::vector<float> t = randomFloats(taps, 2);
    std::vector<float> out(count, 0.0f);
    std::vector<float> ref(count, 0.0f);

    volk_32f_x2_dot_prod_batch(out.data(), sizeof(float), buf.data(), sizeof(float), t.data(), taps, count);
    for (int i = 0; i < count; i++) {
        volk_32f_x2_dot_prod_32f(&ref[i], &buf[i], t.data(), taps);
    }
    for (int i = 0; i < count; i++) {
        if (!near(out[i], ref[i])) {
            flog::error("[dsp kernels] fir 32f mismatch at {}: {} vs {}", (int)i, out[i], ref[i]);
            sdrpp::test::failed = true;
            return;
        }
    }
}

static void checkFir32fc32f() {
    const int taps = 23;
    const int count = 256;
    std::vector<float> raw = randomFloats((count + taps) * 2, 3);
    std::vector<float> t = randomFloats(taps, 4);
    std::vector<dsp::complex_t> buf(count + taps);
    memcpy(buf.data(), raw.data(), buf.size() * sizeof(dsp::complex_t));
    std::vector<dsp::complex_t> out(count), ref(count);

    volk_32fc_32f_dot_prod_batch(out.data(), sizeof(dsp::complex_t), buf.data(), sizeof(dsp::complex_t), t.data(), taps, count);
    for (int i = 0; i < count; i++) {
        volk_32fc_32f_dot_prod_32fc((lv_32fc_t*)&ref[i], (lv_32fc_t*)&buf[i], t.data(), taps);
    }
    for (int i = 0; i < count; i++) {
        if (!near(out[i].re, ref[i].re) || !near(out[i].im, ref[i].im)) {
            flog::error("[dsp kernels] fir 32fc_32f mismatch at {}", (int)i);
            sdrpp::test::failed = true;
            return;
        }
    }
}

static void checkFir32fcx2() {
    const int taps = 11;
    const int count = 128;
    std::vector<float> raw = randomFloats((count + taps) * 2, 5);
    std::vector<float> traw = randomFloats(taps * 2, 6);
    std::vector<dsp::complex_t> buf(count + taps);
    memcpy(buf.data(), raw.data(), buf.size() * sizeof(dsp::complex_t));
    std::vector<dsp::complex_t> t(taps);
    memcpy(t.data(), traw.data(), t.size() * sizeof(dsp::complex_t));
    std::vector<dsp::complex_t> out(count), ref(count);

    volk_32fc_x2_dot_prod_batch(out.data(), sizeof(dsp::complex_t), buf.data(), sizeof(dsp::complex_t), t.data(), taps, count);
    for (int i = 0; i < count; i++) {
        volk_32fc_x2_dot_prod_32fc((lv_32fc_t*)&ref[i], (lv_32fc_t*)&buf[i], (lv_32fc_t*)t.data(), taps);
    }
    for (int i = 0; i < count; i++) {
        if (!near(out[i].re, ref[i].re) || !near(out[i].im, ref[i].im)) {
            flog::error("[dsp kernels] fir 32fc_x2 mismatch at {}", (int)i);
            sdrpp::test::failed = true;
            return;
        }
    }
}

static void checkFirStereo() {
    const int taps = 13;
    const int count = 64;
    std::vector<float> raw = randomFloats((count + taps) * 2, 7);
    std::vector<float> t = randomFloats(taps, 8);
    std::vector<dsp::stereo_t> buf(count + taps), out(count), ref(count);
    memcpy(buf.data(), raw.data(), buf.size() * sizeof(dsp::stereo_t));

    volk_32f_x2_dot_prod_batch(&out[0].l, sizeof(dsp::stereo_t), &buf[0].l, sizeof(dsp::stereo_t), t.data(), taps, count);
    volk_32f_x2_dot_prod_batch(&out[0].r, sizeof(dsp::stereo_t), &buf[0].r, sizeof(dsp::stereo_t), t.data(), taps, count);
    for (int i = 0; i < count; i++) {
        volk_32f_x2_dot_prod_32f(&ref[i].l, &buf[i].l, t.data(), taps);
        volk_32f_x2_dot_prod_32f(&ref[i].r, &buf[i].r, t.data(), taps);
    }
    for (int i = 0; i < count; i++) {
        if (!near(out[i].l, ref[i].l) || !near(out[i].r, ref[i].r)) {
            flog::error("[dsp kernels] fir stereo mismatch at {}", (int)i);
            sdrpp::test::failed = true;
            return;
        }
    }
}

// --- Decimating FIR: input stride is _decimation samples ---
static void checkDecimating() {
    const int taps = 9;
    const int decim = 5;
    const int count = 333;
    const int outp = (count - 1) / decim + 1;
    std::vector<float> raw = randomFloats((count + taps) * 2, 9);
    std::vector<float> t = randomFloats(taps, 10);
    std::vector<dsp::complex_t> buf(count + taps);
    memcpy(buf.data(), raw.data(), buf.size() * sizeof(dsp::complex_t));
    std::vector<dsp::complex_t> out(outp), ref(outp);

    volk_32fc_32f_dot_prod_batch(out.data(), sizeof(dsp::complex_t), buf.data(), (unsigned)(decim * sizeof(dsp::complex_t)), t.data(), taps, outp);
    int n = 0;
    for (int off = 0; off < count; off += decim) {
        volk_32fc_32f_dot_prod_32fc((lv_32fc_t*)&ref[n], (lv_32fc_t*)&buf[off], t.data(), taps);
        n++;
    }
    if (n != outp) {
        flog::error("[dsp kernels] decimating count mismatch {} vs {}", n, outp);
        sdrpp::test::failed = true;
        return;
    }
    for (int i = 0; i < n; i++) {
        if (!near(out[i].re, ref[i].re) || !near(out[i].im, ref[i].im)) {
            flog::error("[dsp kernels] decimating mismatch at {}", (int)i);
            sdrpp::test::failed = true;
            return;
        }
    }
}

// --- Polyphase resampler: phase bank walk ---
static void checkPolyphase(bool complexSamples, unsigned interp, unsigned decim, int startOffset, unsigned startPhase, int count) {
    const unsigned tapsPerPhase = 15;
    std::vector<float> raw = randomFloats((size_t)(count + tapsPerPhase) * 2, complexSamples ? 11 : 12);
    std::vector<float> bank(interp * tapsPerPhase);
    for (size_t i = 0; i < bank.size(); i++) {
        bank[i] = raw[i % raw.size()];
    }
    std::vector<const float*> phases(interp);
    for (unsigned p = 0; p < interp; p++) { phases[p] = &bank[(size_t)p * tapsPerPhase]; }

    // Number of outputs and the resulting phase/offset, as the resampler computes them.
    unsigned pTmp = startPhase;
    int oTmp = startOffset;
    unsigned n = 0;
    while (oTmp < count) {
        pTmp += decim;
        oTmp += pTmp / interp;
        pTmp %= interp;
        n++;
    }

    // Reference: the per-sample walk the resampler used before batching.
    unsigned rp = startPhase;
    int ro = startOffset;
    std::vector<float> ref(n * (complexSamples ? 2 : 1), 0.0f);
    for (unsigned j = 0; j < n; j++) {
        if (complexSamples) {
            volk_32fc_32f_dot_prod_32fc((lv_32fc_t*)&ref[j * 2], (lv_32fc_t*)&((const dsp::complex_t*)raw.data())[ro], phases[rp], tapsPerPhase);
        } else {
            volk_32f_x2_dot_prod_32f(&ref[j], &raw[(size_t)ro], phases[rp], tapsPerPhase);
        }
        rp += decim;
        ro += rp / interp;
        rp %= interp;
    }

    std::vector<float> out(n * (complexSamples ? 2 : 1), 0.0f);
    if (complexSamples) {
        volk_32fc_32f_phase_dot_batch(out.data(), raw.data(), tapsPerPhase, phases.data(), interp, decim, startPhase, (unsigned)startOffset, n, (unsigned)count);
    } else {
        volk_32f_x2_phase_dot_batch(out.data(), raw.data(), tapsPerPhase, phases.data(), interp, decim, startPhase, (unsigned)startOffset, n, (unsigned)count);
    }
    for (size_t i = 0; i < out.size(); i++) {
        if (!near(out[i], ref[i])) {
            flog::error("[dsp kernels] polyphase mismatch at {}: {} vs {}", (int)i, out[i], ref[i]);
            sdrpp::test::failed = true;
            return;
        }
    }
}

static void checkJsonDefaultFn() {
    nlohmann::json j;
    j["a"] = 1;
    j["b"] = "x";
    nlohmann::json parsed = nlohmann::json::parse(j.dump());
    if (parsed["a"] != 1 || parsed["b"] != "x") {
        flog::error("[dsp kernels] json round trip failed");
        sdrpp::test::failed = true;
    }
}

void runAll() {
    checkFir32f();
    checkFir32fc32f();
    checkFir32fcx2();
    checkFirStereo();
    checkDecimating();
    checkPolyphase(false, 24, 3, 0, 0, 192);
    checkPolyphase(true, 24, 3, 0, 0, 192);
    checkPolyphase(false, 12, 5, 7, 3, 200);
    checkPolyphase(true, 12, 5, 7, 3, 200);
    checkJsonDefaultFn();
    if (!sdrpp::test::failed) { flog::info("[dsp kernels] all unit checks passed"); }
}

} // namespace

static void setup_dsp_kernels_unit() {
    sdrpp::test::renderLoopHook.verifyResultsFrames = 12;
    sdrpp::test::renderLoopHook.onStableRender = []() { runAll(); };
}

REGISTER_TEST(dsp_kernels_units, ::setup_dsp_kernels_unit);
