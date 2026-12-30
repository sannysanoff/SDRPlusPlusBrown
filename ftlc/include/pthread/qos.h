// FTLC shim: pthread/qos.h is not in ftlc's sysroot; the symbol itself is
// supplied by the runtime, so only the declarations are needed.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#ifndef QOS_CLASS_USER_INTERACTIVE
#define QOS_CLASS_USER_INTERACTIVE 0x21
#endif
#ifndef QOS_CLASS_USER_INITIATED
#define QOS_CLASS_USER_INITIATED 0x19
#endif
#ifndef QOS_CLASS_DEFAULT
#define QOS_CLASS_DEFAULT 0x15
#endif
#ifndef QOS_CLASS_UTILITY
#define QOS_CLASS_UTILITY 0x11
#endif
#ifndef QOS_CLASS_BACKGROUND
#define QOS_CLASS_BACKGROUND 0x09
#endif
#ifndef QOS_CLASS_UNSPECIFIED
#define QOS_CLASS_UNSPECIFIED 0x00
#endif

typedef unsigned int qos_class_t;

int pthread_set_qos_class_self_np(qos_class_t qos_class, int priority);

#ifdef __cplusplus
}
#endif
