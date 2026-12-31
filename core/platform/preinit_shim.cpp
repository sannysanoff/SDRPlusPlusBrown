#include <platform/platform.h>

extern "C" void sdrpp_shim_client_init(void);

void sdrpp_preinit() {
    sdrpp_shim_client_init();
}
