#include <platform/platform.h>
#include <shlibs_platform.h>

namespace platform {

std::pair<std::vector<uint8_t>, std::string> aac_encode_mono(const std::vector<float>& mono, int sampleRate) {
    return shlibs_platform::aac_encode(mono, sampleRate);
}

} // namespace platform
