// CoreAudio / AudioToolbox server handlers. The framework is dlopen'd; all
// entry points are resolved through the handle passed to load().
#include "../shim_ids.h"
#include "server.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>

#include <string.h>
#include <string>
#include <vector>

namespace {

OSStatus (*p_AudioObjectGetPropertyDataSize)(AudioObjectID, const AudioObjectPropertyAddress*, UInt32, const void*, UInt32*) = nullptr;
OSStatus (*p_AudioObjectGetPropertyData)(AudioObjectID, const AudioObjectPropertyAddress*, UInt32, const void*, UInt32*, void*) = nullptr;
AudioComponent (*p_AudioComponentFindNext)(AudioComponent, const AudioComponentDescription*) = nullptr;
OSStatus (*p_AudioComponentInstanceNew)(AudioComponent, AudioComponentInstance*) = nullptr;
OSStatus (*p_AudioComponentInstanceDispose)(AudioComponentInstance) = nullptr;
OSStatus (*p_AudioUnitSetProperty)(AudioUnit, AudioUnitPropertyID, AudioUnitScope, AudioUnitElement, const void*, UInt32) = nullptr;
OSStatus (*p_AudioUnitInitialize)(AudioUnit) = nullptr;
OSStatus (*p_AudioUnitUninitialize)(AudioUnit) = nullptr;
OSStatus (*p_AudioOutputUnitStart)(AudioUnit) = nullptr;
OSStatus (*p_AudioOutputUnitStop)(AudioUnit) = nullptr;
OSStatus (*p_AudioUnitRender)(AudioUnit, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32, AudioBufferList*) = nullptr;

struct RenderState {
    uint32_t cb_id;
};

OSStatus coreaudio_trampoline(void* refCon,
                              AudioUnitRenderActionFlags* ioActionFlags,
                              const AudioTimeStamp* inTimeStamp,
                              UInt32 inBusNumber,
                              UInt32 inNumberFrames,
                              AudioBufferList* ioData) {
    RenderState* st = (RenderState*)refCon;
    Buf args;
    args.put<uint32_t>(ioActionFlags ? *ioActionFlags : 0);
    uint32_t tsSize = inTimeStamp ? (uint32_t)sizeof(AudioTimeStamp) : 0;
    args.put<uint32_t>(tsSize);
    if (tsSize) args.put_bytes(inTimeStamp, tsSize);
    args.put<uint32_t>(inBusNumber);
    args.put<uint32_t>(inNumberFrames);
    UInt32 nbufs = ioData ? ioData->mNumberBuffers : 0;
    args.put<uint32_t>(nbufs);
    for (UInt32 i = 0; i < nbufs; i++) {
        args.put<uint32_t>(ioData->mBuffers[i].mNumberChannels);
        args.put<uint32_t>(ioData->mBuffers[i].mDataByteSize);
    }
    Buf reply;
    srv::send_cb(st ? st->cb_id : 0, args, reply);
    BufRd rd(reply.data(), reply.size());
    int32_t status = rd.get<int32_t>();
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
        }
    }
    return (OSStatus)status;
}

bool is_cfstring_selector(UInt32 sel) {
    return sel == kAudioObjectPropertyName || sel == kAudioObjectPropertyManufacturer;
}

void coreaudio_handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn) {
    case FN_COREAUDIO_OBJECT_GET_PROPERTY_DATA_SIZE: {
        AudioObjectID obj = in.get<uint32_t>();
        AudioObjectPropertyAddress addr;
        in.get_bytes(&addr, sizeof(addr));
        UInt32 qs = in.get<uint32_t>();
        std::vector<uint8_t> qd(qs);
        if (qs) in.get_bytes(qd.data(), qs);
        UInt32 size = 0;
        OSStatus st = p_AudioObjectGetPropertyDataSize(obj, &addr, qs, qs ? qd.data() : nullptr, &size);
        out.put<int32_t>(st);
        out.put<uint32_t>(size);
        break;
    }
    case FN_COREAUDIO_OBJECT_GET_PROPERTY_DATA: {
        AudioObjectID obj = in.get<uint32_t>();
        AudioObjectPropertyAddress addr;
        in.get_bytes(&addr, sizeof(addr));
        UInt32 qs = in.get<uint32_t>();
        std::vector<uint8_t> qd(qs);
        if (qs) in.get_bytes(qd.data(), qs);
        UInt32 ioSize = in.get<uint32_t>();
        if (is_cfstring_selector(addr.mSelector)) {
            CFStringRef cf = nullptr;
            UInt32 size = sizeof(cf);
            OSStatus st = p_AudioObjectGetPropertyData(obj, &addr, qs, qs ? qd.data() : nullptr, &size, &cf);
            std::string s;
            if (st == noErr && cf) {
                char buf[1024];
                if (CFStringGetCString(cf, buf, sizeof(buf), kCFStringEncodingUTF8)) s = buf;
                CFRelease(cf);
            }
            out.put<int32_t>(st);
            out.put<uint32_t>(sizeof(void*));
            out.put<uint32_t>((uint32_t)s.size());
            if (!s.empty()) out.put_bytes(s.data(), s.size());
        }
        else {
            std::vector<uint8_t> buf(ioSize ? ioSize : 1);
            UInt32 size = ioSize;
            OSStatus st = p_AudioObjectGetPropertyData(obj, &addr, qs, qs ? qd.data() : nullptr, &size, buf.data());
            uint32_t dataLen = (st == noErr) ? (uint32_t)(size < buf.size() ? size : buf.size()) : 0;
            out.put<int32_t>(st);
            out.put<uint32_t>(size);
            out.put<uint32_t>(dataLen);
            if (dataLen) out.put_bytes(buf.data(), dataLen);
        }
        break;
    }
    case FN_COREAUDIO_COMPONENT_FIND_NEXT: {
        uint64_t h = in.get<uint64_t>();
        AudioComponentDescription desc;
        in.get_bytes(&desc, sizeof(desc));
        AudioComponent comp = p_AudioComponentFindNext((AudioComponent)(uintptr_t)h, &desc);
        out.put<uint64_t>((uint64_t)(uintptr_t)comp);
        break;
    }
    case FN_COREAUDIO_COMPONENT_INSTANCE_NEW: {
        uint64_t h = in.get<uint64_t>();
        AudioComponentInstance inst = nullptr;
        OSStatus st = p_AudioComponentInstanceNew((AudioComponent)(uintptr_t)h, &inst);
        out.put<int32_t>(st);
        out.put<uint64_t>((uint64_t)(uintptr_t)inst);
        break;
    }
    case FN_COREAUDIO_COMPONENT_INSTANCE_DISPOSE: {
        uint64_t h = in.get<uint64_t>();
        OSStatus st = p_AudioComponentInstanceDispose((AudioComponentInstance)(uintptr_t)h);
        out.put<int32_t>(st);
        break;
    }
    case FN_COREAUDIO_UNIT_SET_PROPERTY: {
        uint64_t u = in.get<uint64_t>();
        uint32_t prop = in.get<uint32_t>();
        uint32_t scope = in.get<uint32_t>();
        uint32_t elem = in.get<uint32_t>();
        uint8_t isCb = in.get<uint8_t>();
        OSStatus st = noErr;
        if (isCb) {
            uint32_t cbId = in.get<uint32_t>();
            RenderState* state = new RenderState{cbId};
            AURenderCallbackStruct cbs;
            cbs.inputProc = coreaudio_trampoline;
            cbs.inputProcRefCon = state;
            st = p_AudioUnitSetProperty((AudioUnit)(uintptr_t)u, prop, scope, elem, &cbs, sizeof(cbs));
        }
        else {
            uint32_t dataSize = in.get<uint32_t>();
            std::vector<uint8_t> data(dataSize);
            if (dataSize) in.get_bytes(data.data(), dataSize);
            st = p_AudioUnitSetProperty((AudioUnit)(uintptr_t)u, prop, scope, elem,
                                        dataSize ? data.data() : nullptr, dataSize);
        }
        out.put<int32_t>(st);
        break;
    }
    case FN_COREAUDIO_UNIT_INITIALIZE: {
        uint64_t u = in.get<uint64_t>();
        out.put<int32_t>(p_AudioUnitInitialize((AudioUnit)(uintptr_t)u));
        break;
    }
    case FN_COREAUDIO_UNIT_UNINITIALIZE: {
        uint64_t u = in.get<uint64_t>();
        out.put<int32_t>(p_AudioUnitUninitialize((AudioUnit)(uintptr_t)u));
        break;
    }
    case FN_COREAUDIO_OUTPUT_UNIT_START: {
        uint64_t u = in.get<uint64_t>();
        out.put<int32_t>(p_AudioOutputUnitStart((AudioUnit)(uintptr_t)u));
        break;
    }
    case FN_COREAUDIO_OUTPUT_UNIT_STOP: {
        uint64_t u = in.get<uint64_t>();
        out.put<int32_t>(p_AudioOutputUnitStop((AudioUnit)(uintptr_t)u));
        break;
    }
    case FN_COREAUDIO_UNIT_RENDER: {
        uint64_t u = in.get<uint64_t>();
        uint32_t flags = in.get<uint32_t>();
        uint32_t tsLen = in.get<uint32_t>();
        std::vector<uint8_t> tsBuf(tsLen);
        if (tsLen) in.get_bytes(tsBuf.data(), tsLen);
        AudioTimeStamp ts;
        memset(&ts, 0, sizeof(ts));
        memcpy(&ts, tsBuf.data(), tsLen < sizeof(ts) ? tsLen : sizeof(ts));
        uint32_t bus = in.get<uint32_t>();
        uint32_t frames = in.get<uint32_t>();
        uint32_t nbufs = in.get<uint32_t>();
        std::vector<uint32_t> chans(nbufs);
        std::vector<uint32_t> sizes(nbufs);
        std::vector<std::vector<uint8_t>> bufs(nbufs);
        for (uint32_t i = 0; i < nbufs; i++) {
            chans[i] = in.get<uint32_t>();
            sizes[i] = in.get<uint32_t>();
            bufs[i].assign(sizes[i], 0);
        }
        std::vector<uint8_t> ablStorage;
        AudioBufferList* abl = nullptr;
        if (nbufs) {
            ablStorage.assign(sizeof(AudioBufferList) + (nbufs - 1) * sizeof(AudioBuffer), 0);
            abl = (AudioBufferList*)ablStorage.data();
            abl->mNumberBuffers = nbufs;
            for (uint32_t i = 0; i < nbufs; i++) {
                abl->mBuffers[i].mNumberChannels = chans[i];
                abl->mBuffers[i].mDataByteSize = sizes[i];
                abl->mBuffers[i].mData = bufs[i].data();
            }
        }
        OSStatus st = p_AudioUnitRender((AudioUnit)(uintptr_t)u, (AudioUnitRenderActionFlags*)&flags,
                                        &ts, bus, frames, abl);
        out.put<int32_t>(st);
        out.put<uint32_t>(flags);
        out.put<uint32_t>(nbufs);
        for (uint32_t i = 0; i < nbufs; i++) {
            uint32_t ch = chans[i];
            uint32_t sz = sizes[i];
            if (abl) {
                ch = abl->mBuffers[i].mNumberChannels;
                if (abl->mBuffers[i].mDataByteSize <= sizes[i]) sz = abl->mBuffers[i].mDataByteSize;
            }
            out.put<uint32_t>(ch);
            out.put<uint32_t>(sz);
            if (sz) out.put_bytes(bufs[i].data(), sz);
        }
        break;
    }
    default:
        break;
    }
}

bool coreaudio_load(void* handle) {
    if (!srv::sym(handle, "AudioObjectGetPropertyDataSize", (void**)&p_AudioObjectGetPropertyDataSize)) return false;
    if (!srv::sym(handle, "AudioObjectGetPropertyData", (void**)&p_AudioObjectGetPropertyData)) return false;
    if (!srv::sym(handle, "AudioComponentFindNext", (void**)&p_AudioComponentFindNext)) return false;
    if (!srv::sym(handle, "AudioComponentInstanceNew", (void**)&p_AudioComponentInstanceNew)) return false;
    if (!srv::sym(handle, "AudioComponentInstanceDispose", (void**)&p_AudioComponentInstanceDispose)) return false;
    if (!srv::sym(handle, "AudioUnitSetProperty", (void**)&p_AudioUnitSetProperty)) return false;
    if (!srv::sym(handle, "AudioUnitInitialize", (void**)&p_AudioUnitInitialize)) return false;
    if (!srv::sym(handle, "AudioUnitUninitialize", (void**)&p_AudioUnitUninitialize)) return false;
    if (!srv::sym(handle, "AudioOutputUnitStart", (void**)&p_AudioOutputUnitStart)) return false;
    if (!srv::sym(handle, "AudioOutputUnitStop", (void**)&p_AudioOutputUnitStop)) return false;
    if (!srv::sym(handle, "AudioUnitRender", (void**)&p_AudioUnitRender)) return false;
    return true;
}

} // namespace

const SvrLib srv_lib_coreaudio = { SHIM_LIB_COREAUDIO, coreaudio_load, coreaudio_handle };
