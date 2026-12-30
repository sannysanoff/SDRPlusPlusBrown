// HTTPS transaction for macOS: TLS via CFNetwork streams.
#include <platform/platform.h>

#include <Security/Security.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>

// Add framework imports for SSL
#include <CFNetwork/CFNetwork.h>
#include <Security/SecureTransport.h>

#include <cstdint>
#include <string>
#include <vector>

namespace {

std::pair<std::vector<uint8_t>, std::string> https_transact_impl(const std::string& host, const std::vector<uint8_t>& send) {
    // Create SSL context
    CFStringRef hostStr = CFStringCreateWithCString(kCFAllocatorDefault, host.c_str(), kCFStringEncodingUTF8);
    CFStreamCreatePairWithSocketToHost(kCFAllocatorDefault, hostStr, 443, NULL, NULL);
    
    // Create SSL read/write streams
    CFReadStreamRef readStream;
    CFWriteStreamRef writeStream;
    CFStreamCreatePairWithSocketToHost(kCFAllocatorDefault, hostStr, 443, &readStream, &writeStream);
    CFRelease(hostStr);
    
    // Configure SSL
    CFMutableDictionaryRef sslSettings = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(sslSettings, kCFStreamSSLPeerName, hostStr);
    CFReadStreamSetProperty(readStream, kCFStreamPropertySSLSettings, sslSettings);
    CFWriteStreamSetProperty(writeStream, kCFStreamPropertySSLSettings, sslSettings);
    CFRelease(sslSettings);
    
    // Open streams
    if (!CFReadStreamOpen(readStream) || !CFWriteStreamOpen(writeStream)) {
        CFRelease(readStream);
        CFRelease(writeStream);
        return std::make_pair(std::vector<uint8_t>(), "Failed to open SSL streams");
    }
    
    // Write all data
    CFIndex totalWritten = 0;
    while (totalWritten < send.size()) {
        CFIndex written = CFWriteStreamWrite(writeStream, send.data() + totalWritten, send.size() - totalWritten);
        if (written <= 0) {
            CFReadStreamClose(readStream);
            CFWriteStreamClose(writeStream);
            CFRelease(readStream);
            CFRelease(writeStream);
            return std::make_pair(std::vector<uint8_t>(), "Error writing to SSL stream");
        }
        totalWritten += written;
    }
    
    // Read response
    std::vector<uint8_t> response;
    uint8_t buffer[4096];
    while (true) {
        CFIndex bytesRead = CFReadStreamRead(readStream, buffer, sizeof(buffer));
        if (bytesRead > 0) {
            response.insert(response.end(), buffer, buffer + bytesRead);
        } else if (bytesRead == 0) {
            break; // End of stream
        } else {
            CFReadStreamClose(readStream);
            CFWriteStreamClose(writeStream);
            CFRelease(readStream);
            CFRelease(writeStream);
            return std::make_pair(std::vector<uint8_t>(), "Error reading from SSL stream");
        }
    }
    
    // Clean up
    CFReadStreamClose(readStream);
    CFWriteStreamClose(writeStream);
    CFRelease(readStream);
    CFRelease(writeStream);
    
    return std::make_pair(response, "");
}
} // namespace

namespace platform {

std::pair<std::vector<uint8_t>, std::string> https_transact(const std::string& host, const std::vector<uint8_t>& send) {
    return https_transact_impl(host, send);
}

} // namespace platform
