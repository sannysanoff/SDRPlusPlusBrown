// Optional per-call profile log for the shlibs host.
//
// Enabled by SDRPP_SHLIBS_PROFILE=<prefix>: the client writes <prefix>.cli and
// the server writes <prefix>.srv. Each record is a fixed 40-byte little-endian
// (native) struct appended asynchronously through a small per-thread buffer,
// so the hot path pays only two monotonic clock reads and a memory copy.
//
// Record fields:
//   ts_ns      monotonic end timestamp (ns)
//   dur_ns     duration (ns)
//   kind       0 = server library handler, 1 = client RPC round trip
//              2 = server callback RPC, 3 = client callback handler
//   fn         SHLIB_FN(lib, idx) for calls, callback id for callbacks
//   tid        client thread id (calls) or server/client thread tag
//   in_bytes / out_bytes  payload sizes on the wire
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <mutex>

struct ShlibsProfRec {
    uint64_t ts_ns;
    uint64_t dur_ns;
    uint32_t kind;
    uint32_t fn;
    uint32_t tid;
    uint32_t in_bytes;
    uint32_t out_bytes;
    uint32_t pad;
};
static_assert(sizeof(ShlibsProfRec) == 40, "profile record layout");

static int g_shlibs_prof_fd = -1;
static std::mutex g_shlibs_prof_mu;

static inline bool shlibs_prof_active() {
    return g_shlibs_prof_fd >= 0;
}

static inline uint64_t shlibs_prof_now_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static inline void shlibs_prof_open(const char* suffix) {
    const char* env = getenv("SDRPP_SHLIBS_PROFILE");
    if (!env || !*env) return;
    char path[1024];
    snprintf(path, sizeof(path), "%s%s", env, suffix);
    g_shlibs_prof_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
}

struct ShlibsProfBuf {
    ShlibsProfRec recs[64];
    int n = 0;
};
static thread_local ShlibsProfBuf g_shlibs_prof_buf;

static inline void shlibs_prof_flush() {
    ShlibsProfBuf& b = g_shlibs_prof_buf;
    if (b.n == 0) return;
    if (g_shlibs_prof_fd < 0) { b.n = 0; return; }
    const char* p = (const char*)b.recs;
    size_t left = (size_t)b.n * sizeof(ShlibsProfRec);
    std::lock_guard<std::mutex> lk(g_shlibs_prof_mu);
    while (left) {
        ssize_t r = write(g_shlibs_prof_fd, p, left);
        if (r <= 0) break;
        p += r;
        left -= (size_t)r;
    }
    b.n = 0;
}

static inline void shlibs_prof_record(uint64_t ts_ns, uint64_t dur_ns,
                                      uint32_t kind, uint32_t fn, uint32_t tid,
                                      uint32_t in_bytes, uint32_t out_bytes) {
    if (g_shlibs_prof_fd < 0) return;
    ShlibsProfBuf& b = g_shlibs_prof_buf;
    if (b.n >= (int)(sizeof(b.recs) / sizeof(b.recs[0]))) shlibs_prof_flush();
    ShlibsProfRec& r = b.recs[b.n++];
    r.ts_ns = ts_ns;
    r.dur_ns = dur_ns;
    r.kind = kind;
    r.fn = fn;
    r.tid = tid;
    r.in_bytes = in_bytes;
    r.out_bytes = out_bytes;
    r.pad = 0;
    if (b.n >= (int)(sizeof(b.recs) / sizeof(b.recs[0]))) shlibs_prof_flush();
}
