// FTLC shim: mach timebase query used only to size a thread scheduling hint.
#pragma once

#include <stdint.h>

typedef uint32_t mach_port_t;
typedef int32_t kern_return_t;

typedef struct mach_timebase_info {
    uint32_t numer;
    uint32_t denom;
} mach_timebase_info_data_t;

#ifdef __cplusplus
extern "C" {
#endif

static inline kern_return_t mach_timebase_info(mach_timebase_info_data_t* info) {
    if (info) {
        info->numer = 1;
        info->denom = 1;
    }
    return 0;
}

static inline uint64_t mach_absolute_time(void) {
    return 0;
}

#ifdef __cplusplus
}
#endif
