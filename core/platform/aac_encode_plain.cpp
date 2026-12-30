#include <platform/platform.h>

namespace platform {

std::pair<std::vector<uint8_t>, std::string> aac_encode_mono(const std::vector<float>& mono, int sampleRate) {
    (void)mono;
    (void)sampleRate;
    return {std::vector<uint8_t>(), "wav"};
}

} // namespace platform
