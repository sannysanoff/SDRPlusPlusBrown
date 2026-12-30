// FTLC shim: CoreAudio / AudioToolbox C API used by macos_coreaudio_sink.
// Types and constants mirror the macOS SDK layout; calls travel over the
// shlibs RPC channel to the audio server process.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <CoreFoundation/CoreFoundation.h>

typedef int32_t OSStatus;
typedef uint8_t Boolean;
typedef uint32_t UInt32;
typedef int16_t SInt16;
typedef int32_t SInt32;
typedef double Float64;

typedef uint32_t AudioDeviceID;
typedef uint32_t AudioObjectID;
typedef uint32_t AudioUnitPropertyID;
typedef uint32_t AudioUnitScope;
typedef uint32_t AudioUnitElement;
typedef uint32_t AudioUnitRenderActionFlags;

#define noErr 0

typedef struct OpaqueAudioComponent* AudioComponent;
typedef struct OpaqueAudioComponentInstance* AudioUnit;
typedef struct OpaqueAudioComponentInstance* AudioComponentInstance;

typedef struct AudioObjectPropertyAddress {
    UInt32 mSelector;
    UInt32 mScope;
    UInt32 mElement;
} AudioObjectPropertyAddress;

typedef struct AudioStreamBasicDescription {
    Float64 mSampleRate;
    UInt32 mFormatID;
    UInt32 mFormatFlags;
    UInt32 mBytesPerPacket;
    UInt32 mFramesPerPacket;
    UInt32 mBytesPerFrame;
    UInt32 mChannelsPerFrame;
    UInt32 mBitsPerChannel;
    UInt32 mReserved;
} AudioStreamBasicDescription;

typedef struct AudioBuffer {
    UInt32 mNumberChannels;
    UInt32 mDataByteSize;
    void* mData;
} AudioBuffer;

typedef struct AudioBufferList {
    UInt32 mNumberBuffers;
    AudioBuffer mBuffers[1];
} AudioBufferList;

typedef struct AudioValueRange {
    double mMinimum;
    double mMaximum;
} AudioValueRange;

typedef struct AudioComponentDescription {
    UInt32 componentType;
    UInt32 componentSubType;
    UInt32 componentManufacturer;
    UInt32 componentFlags;
    UInt32 componentFlagsMask;
} AudioComponentDescription;

typedef struct AudioTimeStamp {
    unsigned char _opaque[64];
} AudioTimeStamp;

typedef OSStatus (*AURenderCallback)(void* inRefCon,
                                     AudioUnitRenderActionFlags* ioActionFlags,
                                     const AudioTimeStamp* inTimeStamp,
                                     UInt32 inBusNumber,
                                     UInt32 inNumberFrames,
                                     AudioBufferList* ioData);

typedef struct AURenderCallbackStruct {
    AURenderCallback inputProc;
    void* inputProcRefCon;
} AURenderCallbackStruct;

enum {
    kAudioObjectUnknown = 0,
    kAudioObjectSystemObject = 1,

    kAudioObjectPropertyScopeGlobal = 0x676c6f62u,
    kAudioObjectPropertyScopeInput = 0x696e7074u,
    kAudioObjectPropertyScopeOutput = 0x6f757470u,
    kAudioObjectPropertyElementMain = 0,
    kAudioObjectPropertyElementMaster = 0,

    kAudioHardwarePropertyDevices = 0x64657623u,
    kAudioHardwarePropertyDefaultInputDevice = 0x64496e20u,
    kAudioHardwarePropertyDefaultOutputDevice = 0x644f7574u,

    kAudioObjectPropertyName = 0x6c6e616du,
    kAudioObjectPropertyManufacturer = 0x6c6d616bu,

    kAudioDevicePropertyStreamConfiguration = 0x736c6179u,
    kAudioDevicePropertyAvailableNominalSampleRates = 0x6e737223u,
    kAudioDevicePropertyBufferFrameSize = 0x6673697au,
    kAudioDevicePropertyScopeInput = kAudioObjectPropertyScopeInput,
    kAudioDevicePropertyScopeOutput = kAudioObjectPropertyScopeOutput,

    kAudioFormatLinearPCM = 0x6c70636du,
    kAudioFormatFlagIsFloat = (1u << 0),
    kAudioFormatFlagIsPacked = (1u << 3),
    kAudioFormatFlagIsNonInterleaved = (1u << 5),

    kAudioOutputUnitProperty_CurrentDevice = 2000,
    kAudioOutputUnitProperty_EnableIO = 2003,
    kAudioOutputUnitProperty_SetInputCallback = 2005,

    kAudioUnitProperty_StreamFormat = 8,
    kAudioUnitProperty_MaximumFramesPerSlice = 14,
    kAudioUnitProperty_SetRenderCallback = 23,

    kAudioUnitScope_Global = 0,
    kAudioUnitScope_Input = 1,
    kAudioUnitScope_Output = 2,

    kAudioUnitType_Output = 0x61756f75u,
    kAudioUnitSubType_HALOutput = 0x6168616cu,
    kAudioUnitManufacturer_Apple = 0x6170706cu
};

#ifdef __cplusplus
extern "C" {
#endif

OSStatus AudioObjectGetPropertyDataSize(AudioObjectID inObjectID,
                                       const AudioObjectPropertyAddress* inAddress,
                                       UInt32 inQualifierDataSize,
                                       const void* inQualifierData,
                                       UInt32* ioDataSize);
OSStatus AudioObjectGetPropertyData(AudioObjectID inObjectID,
                                    const AudioObjectPropertyAddress* inAddress,
                                    UInt32 inQualifierDataSize,
                                    const void* inQualifierData,
                                    UInt32* ioDataSize,
                                    void* outData);

AudioComponent AudioComponentFindNext(AudioComponent inComponent,
                                      const AudioComponentDescription* inDesc);
OSStatus AudioComponentInstanceNew(AudioComponent inComponent,
                                   AudioComponentInstance* outInstance);
OSStatus AudioComponentInstanceDispose(AudioComponentInstance inInstance);
OSStatus AudioUnitSetProperty(AudioUnit inUnit,
                              AudioUnitPropertyID inID,
                              AudioUnitScope inScope,
                              AudioUnitElement inElement,
                              const void* inData,
                              UInt32 inDataSize);
OSStatus AudioUnitInitialize(AudioUnit inUnit);
OSStatus AudioUnitUninitialize(AudioUnit inUnit);
OSStatus AudioOutputUnitStart(AudioUnit ci);
OSStatus AudioOutputUnitStop(AudioUnit ci);
OSStatus AudioUnitRender(AudioUnit inUnit,
                         AudioUnitRenderActionFlags* ioActionFlags,
                         const AudioTimeStamp* inTimeStamp,
                         UInt32 inBusNumber,
                         UInt32 inNumberFrames,
                         AudioBufferList* ioData);

#ifdef __cplusplus
}
#endif
