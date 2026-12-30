// Shared-memory transport layout and single-producer/single-consumer byte
// rings for the shlibs host.
//
// Each direction has a fixed ring buffer in a shared mapping. Producers
// publish the monotonic head byte counter; consumers publish the tail byte
// counter. Sleeping and waking go through Darwin's shared ulock futex
// (os_sync_wait_on_address / os_sync_wake_by_address_any, which wrap
// __ulock_wait2 / __ulock_wake with the 4-byte shared operation).
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define SHLIBS_SHM_MAGIC 0x53484D31u   /* "SHM1" */
#define SHLIBS_SHM_VERSION 3u
#define SHLIBS_SHM_PAGE 4096u
#define SHLIBS_SHM_RING_BYTES (8u * 1024u * 1024u)
#define SHLIBS_SHM_RING_MASK (SHLIBS_SHM_RING_BYTES - 1u)
#define SHLIBS_SHM_C2S_OFF SHLIBS_SHM_PAGE
#define SHLIBS_SHM_S2C_OFF (SHLIBS_SHM_PAGE + SHLIBS_SHM_RING_BYTES)
#define SHLIBS_SHM_MAIN_BUF (32u * 1024u * 1024u)
#define SHLIBS_SHM_MAIN_REQ_OFF (SHLIBS_SHM_S2C_OFF + SHLIBS_SHM_RING_BYTES)
#define SHLIBS_SHM_MAIN_RSP_OFF (SHLIBS_SHM_MAIN_REQ_OFF + SHLIBS_SHM_MAIN_BUF)
#define SHLIBS_SHM_TID_SLOTS 32u
#define SHLIBS_SHM_TID_BUF (1u * 1024u * 1024u)
#define SHLIBS_SHM_TID_REQ_OFF (SHLIBS_SHM_MAIN_RSP_OFF + SHLIBS_SHM_MAIN_BUF)
#define SHLIBS_SHM_TID_RSP_OFF (SHLIBS_SHM_TID_REQ_OFF + SHLIBS_SHM_TID_SLOTS * SHLIBS_SHM_TID_BUF)
#define SHLIBS_SHM_SIZE (SHLIBS_SHM_TID_RSP_OFF + SHLIBS_SHM_TID_SLOTS * SHLIBS_SHM_TID_BUF)

/* __ulock_wait2 / __ulock_wake operation for a shared 4-byte word:
 * UL_COMPARE_AND_WAIT_SHARED (3) | 0x1000000. This is what
 * os_sync_*_on_address/address_any pass for SHARED with size 4. */
#define SHLIBS_SHM_ULOCK_SHARED_4 0x1000003u

struct ShmRingHdr {
    uint32_t head;        /* bytes published by the producer */
    uint32_t pad0[15];
    uint32_t tail;        /* bytes consumed by the consumer */
    uint32_t pad1[15];
    uint32_t wait_cons;   /* consumers waiting on head */
    uint32_t pad2[15];
    uint32_t wait_prod;   /* producers waiting on tail */
    uint32_t pad3[15];
};

struct ShmMainMb {
    uint32_t req_seq;   /* client -> server direct request sequence */
    uint32_t req_fn;
    uint32_t req_tid;
    uint32_t req_len;
    uint32_t wake_seq;  /* futex word: bumped by direct requests and ring->main tasks */
    uint32_t rep_seq;   /* server main -> client futex word */
    uint32_t rep_len;
    uint32_t pad[9];
};
static_assert(sizeof(ShmMainMb) == 64, "main mailbox layout");

struct ShmTidMb {
    uint32_t req_seq;   /* client thread -> its server worker */
    uint32_t req_fn;
    uint32_t req_len;
    uint32_t pad0;
    uint32_t rep_seq;   /* server worker -> client thread */
    uint32_t rep_len;
    uint32_t pad[10];
};
static_assert(sizeof(ShmTidMb) == 64, "tid mailbox layout");

struct ShmHdr {
    uint32_t magic;
    uint32_t version;
    uint32_t reserved[14];
    ShmRingHdr c2s;
    ShmRingHdr s2c;
    ShmMainMb main_mb;
    ShmTidMb tid_mb[SHLIBS_SHM_TID_SLOTS];
};

static_assert(sizeof(ShmRingHdr) == 256, "ring header layout");
static_assert(sizeof(ShmHdr) <= SHLIBS_SHM_PAGE, "shared header fits the first page");

typedef int (*ShmFutexWaitFn)(uint32_t* addr, uint32_t expected);
typedef int (*ShmFutexWakeFn)(uint32_t* addr);

struct ShmRing {
    ShmRingHdr* h;
    uint8_t* data;
    ShmFutexWaitFn wait_fn;
    ShmFutexWakeFn wake_fn;
};

static inline void shm_ring_init(ShmRing* r, ShmRingHdr* h, uint8_t* data,
                                 ShmFutexWaitFn wait_fn, ShmFutexWakeFn wake_fn) {
    r->h = h;
    r->data = data;
    r->wait_fn = wait_fn;
    r->wake_fn = wake_fn;
}

static inline void shm_ring_notify(ShmRing* r) {
    // Pairs with the consumer's increment of wait_cons before it sleeps:
    // the fence makes the head store visible before wait_cons is sampled.
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (__atomic_load_n(&r->h->wait_cons, __ATOMIC_ACQUIRE) != 0) {
        r->wake_fn(&r->h->head);
    }
}

// Write n bytes. When notify is 0 the caller must call shm_ring_notify()
// once after its last write; if the ring fills and the producer must wait
// for space, it notifies the consumer first so the consumer can drain.
static inline void shm_ring_write(ShmRing* r, const void* src, size_t n, int notify) {
    ShmRingHdr* h = r->h;
    const uint8_t* p = (const uint8_t*)src;
    uint32_t head = __atomic_load_n(&h->head, __ATOMIC_RELAXED);
    while (n) {
        uint32_t tail = __atomic_load_n(&h->tail, __ATOMIC_ACQUIRE);
        uint32_t used = head - tail;
        uint32_t freeb = SHLIBS_SHM_RING_BYTES - used;
        if (!freeb) {
            shm_ring_notify(r);
            __atomic_add_fetch(&h->wait_prod, 1, __ATOMIC_SEQ_CST);
            tail = __atomic_load_n(&h->tail, __ATOMIC_ACQUIRE);
            used = head - tail;
            freeb = SHLIBS_SHM_RING_BYTES - used;
            if (!freeb) r->wait_fn(&h->tail, tail);
            __atomic_sub_fetch(&h->wait_prod, 1, __ATOMIC_SEQ_CST);
            continue;
        }
        uint32_t off = head & SHLIBS_SHM_RING_MASK;
        uint32_t c = SHLIBS_SHM_RING_BYTES - off;
        if (c > freeb) c = freeb;
        if (c > n) c = (uint32_t)n;
        memcpy(r->data + off, p, c);
        head += c;
        __atomic_store_n(&h->head, head, __ATOMIC_RELEASE);
        p += c;
        n -= c;
    }
    if (notify) shm_ring_notify(r);
}

// Read at least one byte (blocks while empty); returns the number copied.
static inline size_t shm_ring_read_some(ShmRing* r, void* dst, size_t max) {
    ShmRingHdr* h = r->h;
    uint8_t* p = (uint8_t*)dst;
    uint32_t tail = __atomic_load_n(&h->tail, __ATOMIC_RELAXED);
    if (!max) return 0;
    for (;;) {
        uint32_t head = __atomic_load_n(&h->head, __ATOMIC_ACQUIRE);
        if (head != tail) {
            uint32_t avail = head - tail;
            uint32_t off = tail & SHLIBS_SHM_RING_MASK;
            uint32_t c = SHLIBS_SHM_RING_BYTES - off;
            if (c > avail) c = avail;
            if (c > max) c = (uint32_t)max;
            memcpy(p, r->data + off, c);
            tail += c;
            __atomic_store_n(&h->tail, tail, __ATOMIC_RELEASE);
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            if (__atomic_load_n(&h->wait_prod, __ATOMIC_ACQUIRE) != 0) {
                r->wake_fn(&h->tail);
            }
            return c;
        }
        __atomic_add_fetch(&h->wait_cons, 1, __ATOMIC_SEQ_CST);
        head = __atomic_load_n(&h->head, __ATOMIC_ACQUIRE);
        if (head == tail) r->wait_fn(&h->head, head);
        __atomic_sub_fetch(&h->wait_cons, 1, __ATOMIC_SEQ_CST);
    }
}
