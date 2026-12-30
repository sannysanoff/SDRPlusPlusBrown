#include <platform/platform.h>

extern "C" void sdrpp_shlibs_client_init(void);

void sdrpp_preinit() {
    sdrpp_shlibs_client_init();
}
