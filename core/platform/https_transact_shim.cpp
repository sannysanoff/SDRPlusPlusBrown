#include <platform/platform.h>
#include <shlibs_platform.h>

namespace platform {

std::pair<std::vector<uint8_t>, std::string> https_transact(const std::string& host, const std::vector<uint8_t>& send) {
    return shlibs_platform::https_transact(host, send);
}

} // namespace platform
