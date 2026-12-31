cmake_minimum_required(VERSION 3.13)
project(rtl_sdr_source)

file(GLOB SRC "src/*.cpp")

include(${SDRPP_MODULE_CMAKE})

if (MSVC)
    # Lib path
    target_link_directories(rtl_sdr_source PRIVATE "C:/Program Files/PothosSDR/bin/")

    target_link_libraries(rtl_sdr_source PRIVATE rtlsdr)
elseif (ANDROID)
    target_link_libraries(rtl_sdr_source PUBLIC
            ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/libusb1.0.so
            ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/librtlsdr.so
    )
else (MSVC)
    sdrpp_module_pkg(rtl_sdr_source rtlsdr librtlsdr)
    sdrpp_module_pkg(rtl_sdr_source libusb-1.0 libusb-1.0)
endif ()