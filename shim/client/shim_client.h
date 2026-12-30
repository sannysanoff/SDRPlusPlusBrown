// Public client-side API of the shlibs host (compiled into SDR++).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Connect to the shlibs server, which is started as a child process of the
// SDR++ executable. Fatal (aborts) if the channel cannot be established.
void sdrpp_shlibs_client_init(void);

// Ask the server-hosted library set (cached from the handshake) whether every
// listed dependency loaded. Returns NULL when all are present, otherwise a
// static string naming the missing libraries.
const char* sdrpp_shlibs_check(const char* const* deps);

#ifdef __cplusplus
}
#endif
