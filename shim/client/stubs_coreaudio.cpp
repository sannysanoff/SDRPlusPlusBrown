// CoreAudio / AudioToolbox client stubs: device enumeration and AudioUnit
// calls are forwarded to the shim server; audio render/input callbacks arrive
// back through the generic callback channel (CB_COREAUDIO).
#include "../shlibs_proto.h"
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <AudioToolbox/AudioToolbox.h>
#include <string.h>
#include <string>
#include <vector>

namespace {

uint64_t H(const void* p) { return (uint64_t)(uintptr_t)p; }
void* P(uint64_t v) { return (void*)(uintptr_t)v; }

void rpc(uint32_t fn, Buf& a, Buf& r) {
    shlibs::call(fn, a, r);
}

bool is_cfstring_selector(UInt32 sel) {
    return sel == kAudioObjectPropertyName || sel == kAudioObjectPropertyManufacturer;
}

} // namespace

struct __shlibs_cfstring {
    std::string s;
};

extern "C" CFIndex CFStringGetLength(CFStringRef theString) {
    if (!theString) return 0;
    return (CFIndex)theString->s.size();
}

extern "C" CFIndex CFStringGetMaximumSizeForEncoding(CFIndex length, CFStringEncoding encoding) {
    (void)encoding;
    return length * 4 + 1;
}

extern "C" int CFStringGetCString(CFStringRef theString, char* buffer, CFIndex bufferSize, CFStringEncoding encoding) {
    (void)encoding;
    if (!theString || !buffer || bufferSize <= 0) return 0;
    size_t n = theString->s.size();
    if ((CFIndex)(n + 1) > bufferSize) return 0;
    memcpy(buffer, theString->s.c_str(), n + 1);
    return 1;
}

extern "C" void CFRelease(CFStringRef cf) {
    delete cf;
}

extern "C" OSStatus AudioObjectGetPropertyDataSize(AudioObjectID inObjectID,
                                                   const AudioObjectPropertyAddress* inAddress,
                                                   UInt32 inQualifierDataSize,
                                                   const void* inQualifierData,
                                                   UInt32* ioDataSize) {
    Buf a, r;
    a.put<uint32_t>(inObjectID);
    a.put_bytes(inAddress, sizeof(AudioObjectPropertyAddress));
    a.put<uint32_t>(inQualifierDataSize);
    if (inQualifierDataSize && inQualifierData) a.put_bytes(inQualifierData, inQualifierDataSize);
    rpc(FN_COREAUDIO_OBJECT_GET_PROPERTY_DATA_SIZE, a, r);
    BufRd rd(r.data(), r.size());
    int32_t st = rd.get<int32_t>();
    uint32_t outSize = rd.get<uint32_t>();
    if (ioDataSize) *ioDataSize = outSize;
    return (OSStatus)st;
}

extern "C" OSStatus AudioObjectGetPropertyData(AudioObjectID inObjectID,
                                               const AudioObjectPropertyAddress* inAddress,
                                               UInt32 inQualifierDataSize,
                                               const void* inQualifierData,
                                               UInt32* ioDataSize,
                                               void* outData) {
    Buf a, r;
    AudioObjectPropertyAddress addr;
    memset(&addr, 0, sizeof(addr));
    if (inAddress) addr = *inAddress;
    a.put<uint32_t>(inObjectID);
    a.put_bytes(&addr, sizeof(addr));
    a.put<uint32_t>(inQualifierDataSize);
    if (inQualifierDataSize && inQualifierData) a.put_bytes(inQualifierData, inQualifierDataSize);
    a.put<uint32_t>(ioDataSize ? *ioDataSize : 0);
    rpc(FN_COREAUDIO_OBJECT_GET_PROPERTY_DATA, a, r);
    BufRd rd(r.data(), r.size());
    int32_t st = rd.get<int32_t>();
    uint32_t outSize = rd.get<uint32_t>();
    uint32_t dataLen = rd.get<uint32_t>();
    std::vector<uint8_t> data(dataLen);
    if (dataLen) rd.get_bytes(data.data(), dataLen);
    if (st == noErr) {
        if (is_cfstring_selector(addr.mSelector)) {
            std::string s((const char*)data.data(), dataLen);
            CFStringRef cf = new __shlibs_cfstring{s};
            if (outData && ioDataSize && *ioDataSize >= sizeof(CFStringRef)) {
                *(CFStringRef*)outData = cf;
            }
            if (ioDataSize) *ioDataSize = sizeof(CFStringRef);
        }
        else {
            if (outData && ioDataSize) {
                size_t n = data.size();
                if (n > *ioDataSize) n = *ioDataSize;
                if (n) memcpy(outData, data.data(), n);
                *ioDataSize = outSize;
            }
        }
    }
    return (OSStatus)st;
}

extern "C" AudioComponent AudioComponentFindNext(AudioComponent inComponent,
                                                 const AudioComponentDescription* inDesc) {
    Buf a, r;
    a.put<uint64_t>(H(inComponent));
    if (inDesc) a.put_bytes(inDesc, sizeof(AudioComponentDescription));
    else {
        AudioComponentDescription z;
        memset(&z, 0, sizeof(z));
        a.put_bytes(&z, sizeof(z));
    }
    rpc(FN_COREAUDIO_COMPONENT_FIND_NEXT, a, r);
    BufRd rd(r.data(), r.size());
    return (AudioComponent)P(rd.get<uint64_t>());
}

extern "C" OSStatus AudioComponentInstanceNew(AudioComponent inComponent,
                                              AudioComponentInstance* outInstance) {
    Buf a, r;
    a.put<uint64_t>(H(inComponent));
    rpc(FN_COREAUDIO_COMPONENT_INSTANCE_NEW, a, r);
    BufRd rd(r.data(), r.size());
    int32_t st = rd.get<int32_t>();
    uint64_t inst = rd.get<uint64_t>();
    if (outInstance) *outInstance = (AudioComponentInstance)P(inst);
    return (OSStatus)st;
}

extern "C" OSStatus AudioComponentInstanceDispose(AudioComponentInstance inInstance) {
    Buf a, r;
    a.put<uint64_t>(H(inInstance));
    rpc(FN_COREAUDIO_COMPONENT_INSTANCE_DISPOSE, a, r);
    return (OSStatus)BufRd(r.data(), r.size()).get<int32_t>();
}

extern "C" OSStatus AudioUnitSetProperty(AudioUnit inUnit,
                                         AudioUnitPropertyID inID,
                                         AudioUnitScope inScope,
                                         AudioUnitElement inElement,
                                         const void* inData,
                                         UInt32 inDataSize) {
    Buf a, r;
    a.put<uint64_t>(H(inUnit));
    a.put<uint32_t>(inID);
    a.put<uint32_t>(inScope);
    a.put<uint32_t>(inElement);
    bool cbProp = (inID == kAudioUnitProperty_SetRenderCallback ||
                   inID == kAudioOutputUnitProperty_SetInputCallback) &&
                  inData && inDataSize >= sizeof(AURenderCallbackStruct);
    if (cbProp) {
        AURenderCallbackStruct cbs;
        memcpy(&cbs, inData, sizeof(cbs));
        uint32_t cbId = shlibs::cb_alloc(CB_COREAUDIO, (void*)cbs.inputProc, cbs.inputProcRefCon);
        a.put<uint8_t>(1);
        a.put<uint32_t>(cbId);
    }
    else {
        a.put<uint8_t>(0);
        a.put<uint32_t>(inDataSize);
        if (inData && inDataSize) a.put_bytes(inData, inDataSize);
    }
    rpc(FN_COREAUDIO_UNIT_SET_PROPERTY, a, r);
    return (OSStatus)BufRd(r.data(), r.size()).get<int32_t>();
}

extern "C" OSStatus AudioUnitInitialize(AudioUnit inUnit) {
    Buf a, r;
    a.put<uint64_t>(H(inUnit));
    rpc(FN_COREAUDIO_UNIT_INITIALIZE, a, r);
    return (OSStatus)BufRd(r.data(), r.size()).get<int32_t>();
}

extern "C" OSStatus AudioUnitUninitialize(AudioUnit inUnit) {
    Buf a, r;
    a.put<uint64_t>(H(inUnit));
    rpc(FN_COREAUDIO_UNIT_UNINITIALIZE, a, r);
    return (OSStatus)BufRd(r.data(), r.size()).get<int32_t>();
}

extern "C" OSStatus AudioOutputUnitStart(AudioUnit ci) {
    Buf a, r;
    a.put<uint64_t>(H(ci));
    rpc(FN_COREAUDIO_OUTPUT_UNIT_START, a, r);
    return (OSStatus)BufRd(r.data(), r.size()).get<int32_t>();
}

extern "C" OSStatus AudioOutputUnitStop(AudioUnit ci) {
    Buf a, r;
    a.put<uint64_t>(H(ci));
    rpc(FN_COREAUDIO_OUTPUT_UNIT_STOP, a, r);
    return (OSStatus)BufRd(r.data(), r.size()).get<int32_t>();
}

extern "C" OSStatus AudioUnitRender(AudioUnit inUnit,
                                    AudioUnitRenderActionFlags* ioActionFlags,
                                    const AudioTimeStamp* inTimeStamp,
                                    UInt32 inBusNumber,
                                    UInt32 inNumberFrames,
                                    AudioBufferList* ioData) {
    Buf a, r;
    a.put<uint64_t>(H(inUnit));
    a.put<uint32_t>(ioActionFlags ? *ioActionFlags : 0);
    AudioTimeStamp ts;
    memset(&ts, 0, sizeof(ts));
    if (inTimeStamp) memcpy(&ts, inTimeStamp, sizeof(ts));
    a.put<uint32_t>(sizeof(ts));
    a.put_bytes(&ts, sizeof(ts));
    a.put<uint32_t>(inBusNumber);
    a.put<uint32_t>(inNumberFrames);
    UInt32 nbufs = ioData ? ioData->mNumberBuffers : 0;
    a.put<uint32_t>(nbufs);
    for (UInt32 i = 0; i < nbufs; i++) {
        a.put<uint32_t>(ioData->mBuffers[i].mNumberChannels);
        a.put<uint32_t>(ioData->mBuffers[i].mDataByteSize);
    }
    rpc(FN_COREAUDIO_UNIT_RENDER, a, r);
    BufRd rd(r.data(), r.size());
    int32_t st = rd.get<int32_t>();
    uint32_t flags = rd.get<uint32_t>();
    if (ioActionFlags) *ioActionFlags = flags;
    uint32_t outBufs = rd.get<uint32_t>();
    for (uint32_t i = 0; i < outBufs; i++) {
        uint32_t ch = rd.get<uint32_t>();
        uint32_t sz = rd.get<uint32_t>();
        std::vector<uint8_t> data(sz);
        if (sz) rd.get_bytes(data.data(), sz);
        if (ioData && i < ioData->mNumberBuffers) {
            AudioBuffer& b = ioData->mBuffers[i];
            b.mNumberChannels = ch;
            if (b.mData && sz) {
                size_t n = sz < b.mDataByteSize ? sz : b.mDataByteSize;
                memcpy(b.mData, data.data(), n);
            }
            b.mDataByteSize = sz;
        }
    }
    return (OSStatus)st;
}
