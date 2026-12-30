// zstd client stubs.
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <zstd.h>
#include <stdlib.h>
#include <string.h>

ZSTD_CCtx* ZSTD_createCCtx(void) {
    Buf a; Buf r;
    shlibs::call(FN_ZSTD_CREATE_CCTX, a, r);
    BufRd rd(r.data(), r.size());
    return (ZSTD_CCtx*)(uintptr_t)rd.get<uint64_t>();
}

size_t ZSTD_freeCCtx(ZSTD_CCtx* cctx) {
    Buf a; Buf r;
    a.put<uint64_t>((uint64_t)(uintptr_t)cctx);
    shlibs::call(FN_ZSTD_FREE_CCTX, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint64_t>();
}

size_t ZSTD_compressCCtx(ZSTD_CCtx* cctx, void* dst, size_t dstCapacity, const void* src, size_t srcSize, int compressionLevel) {
    Buf a; Buf r;
    a.put<uint64_t>((uint64_t)(uintptr_t)cctx);
    a.put<uint64_t>(dstCapacity);
    a.put<int32_t>(compressionLevel);
    a.put<uint64_t>(srcSize);
    a.put_bytes(src, srcSize);
    shlibs::call(FN_ZSTD_COMPRESS_CCTX, a, r);
    BufRd rd(r.data(), r.size());
    size_t sz = rd.get<uint64_t>();
    if (sz <= dstCapacity && sz != (size_t)-64 && sz <= r.size()) {
        // result bytes follow the size; only copy when it is a valid frame
        if (rd.len - rd.off >= sz && sz <= (1u << 30)) rd.get_bytes(dst, sz);
    }
    return sz;
}

ZSTD_DCtx* ZSTD_createDCtx(void) {
    Buf a; Buf r;
    shlibs::call(FN_ZSTD_CREATE_DCTX, a, r);
    BufRd rd(r.data(), r.size());
    return (ZSTD_DCtx*)(uintptr_t)rd.get<uint64_t>();
}

size_t ZSTD_freeDCtx(ZSTD_DCtx* dctx) {
    Buf a; Buf r;
    a.put<uint64_t>((uint64_t)(uintptr_t)dctx);
    shlibs::call(FN_ZSTD_FREE_DCTX, a, r);
    BufRd rd(r.data(), r.size());
    return rd.get<uint64_t>();
}

size_t ZSTD_decompressDCtx(ZSTD_DCtx* dctx, void* dst, size_t dstCapacity, const void* src, size_t srcSize) {
    Buf a; Buf r;
    a.put<uint64_t>((uint64_t)(uintptr_t)dctx);
    a.put<uint64_t>(dstCapacity);
    a.put<uint64_t>(srcSize);
    a.put_bytes(src, srcSize);
    shlibs::call(FN_ZSTD_DECOMPRESS_DCTX, a, r);
    BufRd rd(r.data(), r.size());
    size_t sz = rd.get<uint64_t>();
    if (sz <= dstCapacity && rd.len - rd.off >= sz && sz <= (1u << 30)) rd.get_bytes(dst, sz);
    return sz;
}
