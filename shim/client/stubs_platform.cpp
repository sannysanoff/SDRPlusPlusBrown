// Platform helper client stubs.
#include "../shlibs_proto.h"
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include "shlibs_platform.h"
#include <string.h>

namespace shlibs_platform {

std::pair<std::vector<uint8_t>, std::string> https_transact(const std::string& host, const std::vector<uint8_t>& send) {
    Buf a; Buf r;
    a.put_str(host.c_str());
    a.put<uint64_t>(send.size());
    a.put_bytes(send.data(), send.size());
    shlibs::call(FN_PLATFORM_HTTPS_TRANSACT, a, r);
    BufRd rd(r.data(), r.size());
    std::string err = rd.get_str();
    uint64_t n = rd.get<uint64_t>();
    std::vector<uint8_t> data((size_t)n);
    if (n) rd.get_bytes(data.data(), (size_t)n);
    return std::make_pair(std::move(data), err);
}

std::pair<std::vector<uint8_t>, std::string> aac_encode(const std::vector<float>& mono, int sampleRate) {
    Buf a; Buf r;
    a.put<int32_t>(sampleRate);
    a.put<uint64_t>(mono.size());
    a.put_bytes(mono.data(), mono.size() * sizeof(float));
    shlibs::call(FN_PLATFORM_AAC_ENCODE, a, r);
    BufRd rd(r.data(), r.size());
    std::string ext = rd.get_str();
    uint64_t n = rd.get<uint64_t>();
    std::vector<uint8_t> data((size_t)n);
    if (n) rd.get_bytes(data.data(), (size_t)n);
    return std::make_pair(std::move(data), ext);
}

void macos_init() {
    Buf a; Buf r;
    shlibs::call(FN_PLATFORM_MACOS_INIT, a, r);
}

} // namespace shlibs_platform

extern "C" void macosInit() {
    shlibs_platform::macos_init();
}
