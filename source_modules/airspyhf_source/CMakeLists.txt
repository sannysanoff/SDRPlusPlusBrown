cmake_minimum_required(VERSION 3.13)
project(airspyhf_source)

file(GLOB SRC "src/*.cpp")

include(${SDRPP_MODULE_CMAKE})

if (MSVC)
    # Lib path
    target_link_directories(airspyhf_source PRIVATE "C:/Program Files/PothosSDR/bin/")

    target_include_directories(airspyhf_source PUBLIC "C:/Program Files/PothosSDR/include/libairspyhf/")

    target_link_libraries(airspyhf_source PRIVATE airspyhf)
elseif (ANDROID)
    target_include_directories(airspyhf_source PUBLIC
        ${SDR_KIT_ROOT}/${ANDROID_ABI}/include/libairspyhf
    )

    target_link_libraries(airspyhf_source PUBLIC
            ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/libusb1.0.so
            ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/libairspyhf.so
    )
else (MSVC)
    sdrpp_module_pkg(airspyhf_source airspyhf libairspyhf)

    # Include it because for some reason pkgconfig doesn't look here?
    if (${CMAKE_SYSTEM_NAME} MATCHES "Darwin")
        target_include_directories(airspyhf_source PRIVATE "/usr/local/include")
    endif()
    
endif ()