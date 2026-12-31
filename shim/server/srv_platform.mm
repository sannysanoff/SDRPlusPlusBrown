// Platform helper server handlers: CFNetwork HTTPS and AudioToolbox AAC.
// This file is compiled with the host compiler and links the macOS frameworks;
// the FTLC client reaches it over the shim channel.
#include "../shim_ids.h"
#include "server.h"

#import <Foundation/Foundation.h>
#import <CoreFoundation/CoreFoundation.h>
#import <CoreServices/CoreServices.h>
#import <CFNetwork/CFNetwork.h>
#import <Security/Security.h>
#import <Security/SecureTransport.h>
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

extern "C" void srv_macos_init(void);

namespace {

std::pair<std::vector<uint8_t>, std::string> darwin_https_transact(const std::string& host, const std::vector<uint8_t>& send) {
    CFStringRef hostStr = CFStringCreateWithCString(kCFAllocatorDefault, host.c_str(), kCFStringEncodingUTF8);
    CFStreamCreatePairWithSocketToHost(kCFAllocatorDefault, hostStr, 443, NULL, NULL);

    CFReadStreamRef readStream;
    CFWriteStreamRef writeStream;
    CFStreamCreatePairWithSocketToHost(kCFAllocatorDefault, hostStr, 443, &readStream, &writeStream);
    CFRelease(hostStr);

    CFMutableDictionaryRef sslSettings = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(sslSettings, kCFStreamSSLPeerName, hostStr);
    CFReadStreamSetProperty(readStream, kCFStreamPropertySSLSettings, sslSettings);
    CFWriteStreamSetProperty(writeStream, kCFStreamPropertySSLSettings, sslSettings);
    CFRelease(sslSettings);

    if (!CFReadStreamOpen(readStream) || !CFWriteStreamOpen(writeStream)) {
        CFRelease(readStream);
        CFRelease(writeStream);
        return std::make_pair(std::vector<uint8_t>(), std::string("Failed to open SSL streams"));
    }

    CFIndex totalWritten = 0;
    while (totalWritten < (CFIndex)send.size()) {
        CFIndex written = CFWriteStreamWrite(writeStream, send.data() + totalWritten, send.size() - totalWritten);
        if (written <= 0) {
            CFReadStreamClose(readStream);
            CFWriteStreamClose(writeStream);
            CFRelease(readStream);
            CFRelease(writeStream);
            return std::make_pair(std::vector<uint8_t>(), std::string("Error writing to SSL stream"));
        }
        totalWritten += written;
    }

    std::vector<uint8_t> response;
    uint8_t buffer[4096];
    while (true) {
        CFIndex bytesRead = CFReadStreamRead(readStream, buffer, sizeof(buffer));
        if (bytesRead > 0) {
            response.insert(response.end(), buffer, buffer + bytesRead);
        }
        else if (bytesRead == 0) {
            break;
        }
        else {
            CFReadStreamClose(readStream);
            CFWriteStreamClose(writeStream);
            CFRelease(readStream);
            CFRelease(writeStream);
            return std::make_pair(std::vector<uint8_t>(), std::string("Error reading from SSL stream"));
        }
    }

    CFReadStreamClose(readStream);
    CFWriteStreamClose(writeStream);
    CFRelease(readStream);
    CFRelease(writeStream);
    return std::make_pair(response, std::string());
}

CFStringRef stdStringToCFString(const std::string& input) {
    return CFStringCreateWithCString(kCFAllocatorDefault, input.c_str(), kCFStringEncodingUTF8);
}

std::pair<std::vector<uint8_t>, std::string> aac_encode_impl(const std::vector<float>& mono, int sampleRate) {
    std::vector<uint8_t> out;
    AudioBufferList bufferList;
    bufferList.mNumberBuffers = 1;
    bufferList.mBuffers[0].mNumberChannels = 1;
    bufferList.mBuffers[0].mDataByteSize = static_cast<UInt32>(mono.size() * sizeof(float));
    bufferList.mBuffers[0].mData = const_cast<float*>(mono.data());

    AudioStreamBasicDescription asbd = {0};
    asbd.mSampleRate = sampleRate;
    asbd.mFormatID = kAudioFormatMPEG4AAC;
    asbd.mFormatFlags = kMPEG4Object_AAC_LC;
    asbd.mFramesPerPacket = 1024;
    asbd.mChannelsPerFrame = 1;
    asbd.mBitsPerChannel = 0;
    asbd.mBytesPerPacket = 0;
    asbd.mBytesPerFrame = 0;

    AudioStreamBasicDescription clientFormat = {0};
    clientFormat.mSampleRate = sampleRate;
    clientFormat.mFormatID = kAudioFormatLinearPCM;
    clientFormat.mFormatFlags = kAudioFormatFlagsNativeFloatPacked;
    clientFormat.mBitsPerChannel = 32;
    clientFormat.mChannelsPerFrame = 1;
    clientFormat.mBytesPerPacket = 4;
    clientFormat.mBytesPerFrame = 4;
    clientFormat.mFramesPerPacket = 1;

    std::string filePath = "temp_whisper.m4a";
    auto cfFilePath = stdStringToCFString(filePath);
    CFURLRef tempFileURL = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, cfFilePath, kCFURLPOSIXPathStyle, false);
    if (!tempFileURL) {
        CFRelease(cfFilePath);
        return {out, "wav"};
    }

    ExtAudioFileRef audioFile;
    OSStatus status = ExtAudioFileCreateWithURL(tempFileURL, kAudioFileM4AType, &asbd, nullptr, kAudioFileFlags_EraseFile, &audioFile);
    if (status != noErr) {
        CFRelease(cfFilePath);
        CFRelease(tempFileURL);
        return {out, "wav"};
    }

    status = ExtAudioFileSetProperty(audioFile, kExtAudioFileProperty_ClientDataFormat, sizeof(clientFormat), &clientFormat);
    if (status != noErr) {
        ExtAudioFileDispose(audioFile);
        CFRelease(cfFilePath);
        CFRelease(tempFileURL);
        return {out, "wav"};
    }

    UInt32 numFrames = static_cast<UInt32>(mono.size());
    status = ExtAudioFileWrite(audioFile, numFrames, &bufferList);
    if (status != noErr) {
        ExtAudioFileDispose(audioFile);
        CFRelease(cfFilePath);
        CFRelease(tempFileURL);
        return {out, "wav"};
    }

    ExtAudioFileDispose(audioFile);
    CFRelease(cfFilePath);
    CFRelease(tempFileURL);

    FILE* file = fopen(filePath.c_str(), "rb");
    if (file) {
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        out.resize(size);
        fread(out.data(), 1, size, file);
        fclose(file);
    }
    return {out, "m4a"};
}

} // namespace

bool srv_platform_load(void* handle) {
    (void)handle;
    return true;
}

void srv_platform_handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn & 0xFFFF) {
    case 1: { // https_transact
        std::string host = in.get_str();
        uint64_t n = in.get<uint64_t>();
        std::vector<uint8_t> send((size_t)n);
        if (n) in.get_bytes(send.data(), (size_t)n);
        auto res = darwin_https_transact(host, send);
        out.put_str(res.second.c_str());
        out.put<uint64_t>(res.first.size());
        out.put_bytes(res.first.data(), res.first.size());
        break;
    }
    case 2: { // aac_encode
        int32_t sr = in.get<int32_t>();
        uint64_t n = in.get<uint64_t>();
        std::vector<float> mono((size_t)n);
        if (n) in.get_bytes(mono.data(), (size_t)n * sizeof(float));
        auto res = aac_encode_impl(mono, sr);
        out.put_str(res.second.c_str());
        out.put<uint64_t>(res.first.size());
        out.put_bytes(res.first.data(), res.first.size());
        break;
    }
    case 3: { // macos_init
        srv_macos_init();
        break;
    }
    default:
        srv::die("platform bad fn %u", fn & 0xFFFF);
    }
}

static bool _load_wrap(void* h) { return srv_platform_load(h); }
static void _handle_wrap(uint32_t fn, BufRd& in, Buf& out) { srv_platform_handle(fn, in, out); }
const SvrLib srv_lib_platform = { SHIM_LIB_PLATFORM, _load_wrap, _handle_wrap };
