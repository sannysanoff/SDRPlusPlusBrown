#include <platform/platform.h>

namespace platform {

std::pair<std::vector<uint8_t>, std::string> https_transact(const std::string& host, const std::vector<uint8_t>& send) {
    (void)host;
    (void)send;
    return {std::vector<uint8_t>(), "not yet implemented"};
}

} // namespace platform
