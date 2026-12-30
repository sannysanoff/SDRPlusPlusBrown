// FTLC shim: minimal CoreFoundation surface used by the CoreAudio device
// enumeration path. CFStringRef values are client-side fake strings that the
// CoreAudio stub fills from UTF-8 bytes sent by the server.
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef long CFIndex;
typedef uint32_t CFStringEncoding;
typedef struct __shlibs_cfstring* CFStringRef;

#define kCFStringEncodingUTF8 0x08000100u

#ifdef __cplusplus
extern "C" {
#endif

CFIndex CFStringGetLength(CFStringRef theString);
CFIndex CFStringGetMaximumSizeForEncoding(CFIndex length, CFStringEncoding encoding);
int CFStringGetCString(CFStringRef theString, char* buffer, CFIndex bufferSize, CFStringEncoding encoding);
void CFRelease(CFStringRef cf);

#ifdef __cplusplus
}
#endif
