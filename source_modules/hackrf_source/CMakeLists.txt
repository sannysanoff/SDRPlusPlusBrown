cmake_minimum_required(VERSION 3.13)
project(hackrf_source)

file(GLOB SRC "src/*.cpp")

include(${SDRPP_MODULE_CMAKE})

if (MSVC)
    # Lib path
    target_link_directories(hackrf_source PRIVATE "C:/Program Files/PothosSDR/bin/")

    target_link_libraries(hackrf_source PRIVATE hackrf)
elseif (ANDROID)
    target_include_directories(hackrf_source PUBLIC
            ${SDR_KIT_ROOT}/${ANDROID_ABI}/include/libhackrf
    )

    target_link_libraries(hackrf_source PUBLIC
            ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/libusb1.0.so
            ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/libhackrf.so
    )
else (MSVC)
    sdrpp_module_pkg(hackrf_source hackrf libhackrf)
endif ()