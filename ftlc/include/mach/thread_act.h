// FTLC shim: thread policy calls are performance hints. Under the shim the
// real-time audio callback runs on the client callback thread; the policy hint
// is a no-op.
#pragma once

#include <stdint.h>
#include "mach_time.h"

typedef int32_t integer_t;
typedef integer_t* thread_policy_t;
typedef mach_port_t thread_act_t;
typedef int32_t thread_policy_flavor_t;
typedef uint32_t mach_msg_type_number_t;

typedef struct thread_time_constraint_policy {
    uint32_t period;
    uint32_t computation;
    uint32_t constraint;
    int preemptible;
} thread_time_constraint_policy_data_t;

#define THREAD_TIME_CONSTRAINT_POLICY 2
#define THREAD_TIME_CONSTRAINT_POLICY_COUNT 4

#ifdef __cplusplus
extern "C" {
#endif

static inline thread_act_t mach_thread_self(void) {
    return 0;
}

static inline kern_return_t thread_policy_set(thread_act_t thread,
                                              thread_policy_flavor_t flavor,
                                              thread_policy_t policy_info,
                                              mach_msg_type_number_t count) {
    (void)thread;
    (void)flavor;
    (void)policy_info;
    (void)count;
    return 0;
}

#ifdef __cplusplus
}
#endif
