# Shim helpers. Included by the root CMakeLists before any module is added.

# True when ID is one of the library ids served by the shim server.
function(sdrpp_shim_has ID OUT)
    if (NOT SDRPP_SHIM)
        set(${OUT} FALSE PARENT_SCOPE)
        return()
    endif ()
    list(FIND SDRPP_SHIM_IDS "${ID}" _sdrpp_shim_idx)
    if (_sdrpp_shim_idx EQUAL -1)
        set(${OUT} FALSE PARENT_SCOPE)
    else ()
        set(${OUT} TRUE PARENT_SCOPE)
    endif ()
endfunction()

# Library names as they appear on a link line, per shim id.
set(SDRPP_SHIM_LIB_NAMES
    "airspy:airspy"
    "airspyhf:airspyhf"
    "hackrf:hackrf"
    "rtlsdr:rtlsdr"
    "libusb-1.0:usb-1.0"
    "portaudio:portaudio"
    "rtaudio:rtaudio"
    "glfw:glfw"
    "glfw:glfw3"
    "opengl:OpenGL"
    "opengl:GL"
    "fftw3f:fftw3f"
    "volk:volk"
    "zstd:zstd")

# Shared setup for a module target (used by sdrpp_module.cmake and by the
# modules that carry their own CMakeLists: hl2_source, ft8_decoder, tci_server,
# noise_reduction_logmmse).
function(sdrpp_shim_configure_module TARGET)
    if (SDRPP_SHIM)
        target_include_directories(${TARGET} PRIVATE ${SDRPP_SHIM_CLIENT_INCLUDE} ${SDRPP_SHIM_C_INCLUDE})
        target_compile_options(${TARGET} PRIVATE ${SDRPP_SHIM_EXTRA_DEFINES})
    endif ()
    if (SDRPP_STATIC_MODULES)
        # Rename the five module ABI symbols so every module can live in one image.
        target_compile_definitions(${TARGET} PRIVATE
            _INFO_=${TARGET}_INFO_
            _INIT_=${TARGET}_INIT_
            _CREATE_INSTANCE_=${TARGET}_CREATE_INSTANCE_
            _DELETE_INSTANCE_=${TARGET}_DELETE_INSTANCE_
            _END_=${TARGET}_END_)
        set_property(GLOBAL APPEND PROPERTY SDRPP_STATIC_MODULES ${TARGET})
    endif ()
endfunction()
