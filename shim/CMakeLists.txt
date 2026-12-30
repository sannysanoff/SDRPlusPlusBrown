# shlibs host: the server executable and the client-side sources compiled into
# sdrpp_core. Enabled by OPT_SHLIBS_HOST in the root CMakeLists.

find_package(PkgConfig REQUIRED)

pkg_check_modules(SH_AIRSPY REQUIRED libairspy)
pkg_check_modules(SH_AIRSPYHF REQUIRED libairspyhf)
pkg_check_modules(SH_HACKRF REQUIRED libhackrf)
pkg_check_modules(SH_RTLSDR REQUIRED librtlsdr)
pkg_check_modules(SH_LIBUSB REQUIRED libusb-1.0)
pkg_check_modules(SH_PORTAUDIO REQUIRED portaudio-2.0)
pkg_check_modules(SH_RTAUDIO REQUIRED rtaudio)
pkg_check_modules(SH_GLFW REQUIRED glfw3)

set(SH_INCLUDE_DIRS
    ${SH_GLFW_INCLUDE_DIRS}
    ${SH_AIRSPY_INCLUDE_DIRS}
    ${SH_AIRSPYHF_INCLUDE_DIRS}
    ${SH_HACKRF_INCLUDE_DIRS}
    ${SH_RTLSDR_INCLUDE_DIRS}
    ${SH_LIBUSB_INCLUDE_DIRS}
    ${SH_PORTAUDIO_INCLUDE_DIRS})
set(SH_EXTRA_DEFINES
    ${SH_AIRSPY_CFLAGS_OTHER}
    ${SH_AIRSPYHF_CFLAGS_OTHER}
    ${SH_HACKRF_CFLAGS_OTHER}
    ${SH_RTLSDR_CFLAGS_OTHER}
    ${SH_LIBUSB_CFLAGS_OTHER}
    ${SH_PORTAUDIO_CFLAGS_OTHER}
    ${SH_RTAUDIO_CFLAGS_OTHER})

set(SH_CLIENT_INCLUDE
    ${CMAKE_CURRENT_SOURCE_DIR}/client/include
    ${CMAKE_CURRENT_SOURCE_DIR}/client
    ${CMAKE_CURRENT_SOURCE_DIR})
if (SDRPP_SHLIBS_FTLC)
    list(APPEND SH_CLIENT_INCLUDE ${CMAKE_CURRENT_SOURCE_DIR}/client/ftlc_include)
endif ()

set(SH_CLIENT_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/client/shlibs_client.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/callbacks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_airspy.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_airspyhf.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_hackrf.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_rtlsdr.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_libusb.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_portaudio.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/rtaudio_client.cpp)
if (SDRPP_SHLIBS_FTLC)
    list(APPEND SH_CLIENT_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_volk.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_fftw3f.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_zstd.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_vdsp.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_glfw.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_opengl.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_coreaudio.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_discord.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_platform.cpp)
endif ()

add_executable(sdrpp_shlibs_server
    ${CMAKE_CURRENT_SOURCE_DIR}/server/server.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_volk.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_fftw3f.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_zstd.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_vdsp.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_glfw.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_opengl.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_platform.mm
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_macos.mm
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_coreaudio.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_airspy.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_airspyhf.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_hackrf.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_rtlsdr.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_libusb.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_portaudio.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/server/srv_rtaudio.cpp)

target_include_directories(sdrpp_shlibs_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/server
    ${SH_INCLUDE_DIRS}
    ${SH_RTAUDIO_INCLUDE_DIRS})

target_compile_options(sdrpp_shlibs_server PRIVATE -std=c++17 -O2)
if (APPLE)
    # RtAudio entry points are resolved lazily from the dlopen'd librtaudio.
    # The platform helper (srv_platform.mm) uses the macOS frameworks directly.
    target_link_options(sdrpp_shlibs_server PRIVATE -undefined dynamic_lookup)
    target_compile_definitions(sdrpp_shlibs_server PRIVATE __MACOSX_CORE__)
    target_link_libraries(sdrpp_shlibs_server PRIVATE
        "-framework Foundation" "-framework AVFoundation" "-framework CoreFoundation"
        "-framework CFNetwork" "-framework Security" "-framework CoreServices"
        "-framework AudioToolbox" "-framework CoreAudio")
endif ()

set_target_properties(sdrpp_shlibs_server PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

install(TARGETS sdrpp_shlibs_server DESTINATION bin)

set(SDRPP_SHLIBS_CLIENT_SOURCES ${SH_CLIENT_SOURCES} PARENT_SCOPE)
set(SDRPP_SHLIBS_CLIENT_INCLUDE ${SH_CLIENT_INCLUDE} PARENT_SCOPE)
set(SDRPP_SHLIBS_C_INCLUDE ${SH_INCLUDE_DIRS} PARENT_SCOPE)
set(SDRPP_SHLIBS_RTAUDIO_INCLUDE ${SH_RTAUDIO_INCLUDE_DIRS} PARENT_SCOPE)
set(SDRPP_SHLIBS_EXTRA_DEFINES ${SH_EXTRA_DEFINES} PARENT_SCOPE)
