// Platform services used by core code that needs a framework or a library the
// build may not link directly. One implementation file per service is chosen
// in core/CMakeLists.txt, so callers never branch on the build mode.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Runs before sdrpp_main. Connects the shim client when the build uses the
// shim build, otherwise empty.
void sdrpp_preinit();

namespace platform {

// Encodes mono float PCM as an audio file for speech recognition.
// Returns the file bytes and the file extension ("m4a" on success, "wav" when
// no encoder is available).
std::pair<std::vector<uint8_t>, std::string> aac_encode_mono(const std::vector<float>& mono, int sampleRate);

// One HTTPS request/response exchange. Returns the response bytes and an error
// text (empty on success).
std::pair<std::vector<uint8_t>, std::string> https_transact(const std::string& host, const std::vector<uint8_t>& send);

} // namespace platform
