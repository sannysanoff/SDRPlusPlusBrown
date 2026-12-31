# Shim: the server executable (dlopens the real libraries) and the client-side
# sources compiled into sdrpp_core. Enabled by OPT_SHIM in the root CMakeLists.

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
if (SDRPP_FTLC)
    list(APPEND SH_CLIENT_INCLUDE ${CMAKE_SOURCE_DIR}/ftlc/include)
endif ()

set(SH_CLIENT_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/client/shim_client.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/callbacks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_airspy.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_airspyhf.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_hackrf.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_rtlsdr.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_libusb.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_portaudio.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/client/rtaudio_client.cpp)

# One client stub per shimmed library, from the same id list the link decisions
# and the module gates use.
set(SH_LIB_STUBS
    "volk=stubs_volk.cpp"
    "fftw3f=stubs_fftw3f.cpp"
    "zstd=stubs_zstd.cpp"
    "vdsp=stubs_vdsp.cpp"
    "glfw=stubs_glfw.cpp"
    "opengl=stubs_opengl.cpp"
    "coreaudio=stubs_coreaudio.cpp"
    "platform=stubs_platform.cpp")
foreach (_entry ${SH_LIB_STUBS})
    string(REPLACE "=" ";" _pair "${_entry}")
    list(GET _pair 0 _lib_id)
    list(GET _pair 1 _lib_stub)
    sdrpp_shim_has(${_lib_id} _shimmed)
    if (_shimmed)
        list(APPEND SH_CLIENT_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/client/${_lib_stub})
    endif ()
endforeach ()

if (SDRPP_FTLC)
    # discord_register_osx.m is Objective-C, which ftlc cannot compile.
    list(APPEND SH_CLIENT_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/client/stubs_discord.cpp)
endif ()

add_executable(sdrpp_shim_server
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

target_include_directories(sdrpp_shim_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/server
    ${SH_INCLUDE_DIRS}
    ${SH_RTAUDIO_INCLUDE_DIRS})

target_compile_options(sdrpp_shim_server PRIVATE -std=c++17 -O2)
if (APPLE)
    # RtAudio entry points are resolved lazily from the dlopen'd librtaudio.
    # The platform helper (srv_platform.mm) uses the macOS frameworks directly.
    target_link_options(sdrpp_shim_server PRIVATE -undefined dynamic_lookup)
    target_compile_definitions(sdrpp_shim_server PRIVATE __MACOSX_CORE__)
    target_link_libraries(sdrpp_shim_server PRIVATE
        "-framework Foundation" "-framework AVFoundation" "-framework CoreFoundation"
        "-framework CFNetwork" "-framework Security" "-framework CoreServices"
        "-framework AudioToolbox" "-framework CoreAudio")
endif ()

set_target_properties(sdrpp_shim_server PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

install(TARGETS sdrpp_shim_server DESTINATION bin)

set(SDRPP_SHIM_CLIENT_SOURCES ${SH_CLIENT_SOURCES} PARENT_SCOPE)
set(SDRPP_SHIM_CLIENT_INCLUDE ${SH_CLIENT_INCLUDE} PARENT_SCOPE)
set(SDRPP_SHIM_C_INCLUDE ${SH_INCLUDE_DIRS} PARENT_SCOPE)
set(SDRPP_SHIM_RTAUDIO_INCLUDE ${SH_RTAUDIO_INCLUDE_DIRS} PARENT_SCOPE)
set(SDRPP_SHIM_EXTRA_DEFINES ${SH_EXTRA_DEFINES} PARENT_SCOPE)
