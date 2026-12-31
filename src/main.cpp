#include <core.h>
#include <platform/platform.h>

#ifdef __APPLE__
extern "C" {
    void macosInit();
}
#endif

int main(int argc, char* argv[]) {
    sdrpp_preinit();
#ifdef __APPLE__
    macosInit();
#endif

    return sdrpp_main(argc, argv);
}
