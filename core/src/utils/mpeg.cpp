
#include <vector>
#include <cstdint>
#include <cstring>

#include "mpeg.h"
#include "flog.h"
#include <platform/platform.h>

namespace mpeg {

std::pair<std::vector<uint8_t>, std::string> produce_speech_file_for_whisper(const std::vector<dsp::stereo_t>& in, int sampleRate) {
    std::vector<uint8_t> wavData;

    if (in.empty()) {
        return {wavData, "wav"};
    }

    // Convert stereo_t to mono float samples (average of L/R channels)
    std::vector<float> mono;
    mono.reserve(in.size());
    for (const auto& sample : in) {
        mono.push_back((sample.l + sample.r) * 0.5f);
    }

    return platform::aac_encode_mono(mono, sampleRate);
}

} // namespace mpeg
