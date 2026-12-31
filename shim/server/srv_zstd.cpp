// zstd server handler.
#include "server.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace {

void* g_createCCtx = nullptr;
void* g_freeCCtx = nullptr;
void* g_compressCCtx = nullptr;
void* g_createDCtx = nullptr;
void* g_freeDCtx = nullptr;
void* g_decompressDCtx = nullptr;

} // namespace

bool srv_zstd_load(void* handle) {
    if (!srv::sym(handle, "ZSTD_createCCtx", &g_createCCtx)) return false;
    srv::sym(handle, "ZSTD_freeCCtx", &g_freeCCtx);
    if (!srv::sym(handle, "ZSTD_compressCCtx", &g_compressCCtx)) return false;
    if (!srv::sym(handle, "ZSTD_createDCtx", &g_createDCtx)) return false;
    if (!srv::sym(handle, "ZSTD_freeDCtx", &g_freeDCtx)) return false;
    if (!srv::sym(handle, "ZSTD_decompressDCtx", &g_decompressDCtx)) return false;
    return true;
}

void srv_zstd_handle(uint32_t fn, BufRd& in, Buf& out) {
    switch (fn & 0xFFFF) {
    case 1: {
        void* c = ((void*(*)(void))g_createCCtx)();
        out.put<uint64_t>((uint64_t)(uintptr_t)c);
        break;
    }
    case 2: {
        void* c = (void*)(uintptr_t)in.get<uint64_t>();
        uint64_t cap = in.get<uint64_t>();
        int32_t level = in.get<int32_t>();
        uint64_t srcSize = in.get<uint64_t>();
        uint8_t* src = (uint8_t*)malloc(srcSize ? srcSize : 1);
        in.get_bytes(src, srcSize);
        uint8_t* dst = (uint8_t*)malloc(cap ? cap : 1);
        size_t sz = ((size_t(*)(void*, void*, size_t, const void*, size_t, int))g_compressCCtx)(c, dst, cap, src, srcSize, level);
        out.put<uint64_t>(sz);
        if (sz <= cap) out.put_bytes(dst, sz);
        free(src);
        free(dst);
        break;
    }
    case 3: {
        void* d = ((void*(*)(void))g_createDCtx)();
        out.put<uint64_t>((uint64_t)(uintptr_t)d);
        break;
    }
    case 4: {
        void* d = (void*)(uintptr_t)in.get<uint64_t>();
        uint64_t cap = in.get<uint64_t>();
        uint64_t srcSize = in.get<uint64_t>();
        uint8_t* src = (uint8_t*)malloc(srcSize ? srcSize : 1);
        in.get_bytes(src, srcSize);
        uint8_t* dst = (uint8_t*)malloc(cap ? cap : 1);
        size_t sz = ((size_t(*)(void*, void*, size_t, const void*, size_t))g_decompressDCtx)(d, dst, cap, src, srcSize);
        out.put<uint64_t>(sz);
        if (sz <= cap) out.put_bytes(dst, sz);
        free(src);
        free(dst);
        break;
    }
    case 5: {
        void* d = (void*)(uintptr_t)in.get<uint64_t>();
        size_t r = ((size_t(*)(void*))g_freeDCtx)(d);
        out.put<uint64_t>(r);
        break;
    }
    case 6: {
        void* c = (void*)(uintptr_t)in.get<uint64_t>();
        size_t r = g_freeCCtx ? ((size_t(*)(void*))g_freeCCtx)(c) : 0;
        out.put<uint64_t>(r);
        break;
    }
    default:
        srv::die("zstd bad fn %u", fn & 0xFFFF);
    }
}

static bool _load_wrap(void* h) { return srv_zstd_load(h); }
static void _handle_wrap(uint32_t fn, BufRd& in, Buf& out) { srv_zstd_handle(fn, in, out); }
const SvrLib srv_lib_zstd = { SHIM_LIB_ZSTD, _load_wrap, _handle_wrap };
