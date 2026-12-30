// Platform helper shims: macOS-only implementations that live on the shim
// server so the FTLC-compiled client carries no framework dependencies.
#pragma once

#include <string>
#include <vector>

namespace shlibs_platform {

// Full HTTPS transaction using the server's CFNetwork stack.
std::pair<std::vector<uint8_t>, std::string> https_transact(const std::string& host, const std::vector<uint8_t>& send);

// Encode mono float PCM as AAC/m4a using the server's AudioToolbox stack.
// Returns the encoded file bytes and the file extension ("m4a" on success).
std::pair<std::vector<uint8_t>, std::string> aac_encode(const std::vector<float>& mono, int sampleRate);

// macOS permission bootstrap (was src/macos_init.m).
void macos_init();

} // namespace shlibs_platform
