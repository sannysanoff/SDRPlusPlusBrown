cmake_minimum_required(VERSION 3.13)
project(sdrpp_core)

if (USE_INTERNAL_LIBCORRECT)
    add_subdirectory("libcorrect/")
endif (USE_INTERNAL_LIBCORRECT)

if (USE_BUNDLE_DEFAULTS)
add_definitions(-DIS_MACOS_BUNDLE)
endif (USE_BUNDLE_DEFAULTS)

# Main code
file(GLOB_RECURSE SRC "src/*.cpp" "src/*.c"
        "../misc_modules/noise_reduction_logmmse/src/omlsa_mcra/*.cpp"
        "../misc_modules/noise_reduction_logmmse/src/omlsa_mcra.cpp"
        )
list(FILTER SRC EXCLUDE REGEX "sdrpp_ft8_mshv_main.cpp" )

# Platform service backends: one implementation per service, chosen here so the
# callers contain no build-mode branches. core/platform is outside the src glob.
sdrpp_shim_has(platform _shim_platform)
sdrpp_shim_has(volk _shim_volk)
set(PLATFORM_SRC "platform/coreaudio_period_watch_plain.cpp")
if (_shim_platform)
    list(APPEND PLATFORM_SRC
        "platform/preinit_shim.cpp"
        "platform/aac_encode_shim.cpp"
        "platform/https_transact_shim.cpp"
    )
else ()
    list(APPEND PLATFORM_SRC
        "platform/preinit_plain.cpp"
        "platform/aac_encode_plain.cpp"
        "platform/https_transact_plain.cpp"
    )
    if (APPLE)
        list(REMOVE_ITEM PLATFORM_SRC
            "platform/aac_encode_plain.cpp"
            "platform/https_transact_plain.cpp"
            "platform/coreaudio_period_watch_plain.cpp"
        )
        list(APPEND PLATFORM_SRC
            "platform/aac_encode_macos.cpp"
            "platform/https_transact_macos.cpp"
            "platform/coreaudio_period_watch_macos.cpp"
        )
    endif ()
endif ()
if (NOT _shim_volk)
    list(APPEND PLATFORM_SRC "platform/volk_dot_batch_local.cpp")
endif ()
set(SRC ${SRC} ${PLATFORM_SRC})

# Link inputs collected here; appended only for libraries not served by the shim.
set(CORE_LIB_DIRS "")
set(CORE_LIBS "")


add_definitions(-DSDRPP_IS_CORE)
add_definitions(-DFLOG_ANDROID_TAG="SDR++")

# Add BUILD_TESTS definition if tests are enabled
if(BUILD_TESTS)
    add_definitions(-DBUILD_TESTS)
    # The test recordings are the repository's own, in e2e/recordings. Compiled
    # in as the default so a test never resolves its data against the app's root
    # directory (~/.config/sdrpp-brown), which holds no recordings.
    add_definitions(-DSDRPP_E2E_RECORDINGS_DIR="${CMAKE_SOURCE_DIR}/e2e/recordings")
    file(GLOB_RECURSE TEST_SRC "../tests/*.cpp")
    # tests/omlsa_mcra is a standalone program built by its own run.sh, not a
    # harness test; it must not be linked into the core.
    list(FILTER TEST_SRC EXCLUDE REGEX "omlsa_mcra/")
    # tests/brown_audio_sink holds standalone programs (own main(), fake RtAudio
    # headers) built by its run.py, so they must not be linked into the core.
    list(FILTER TEST_SRC EXCLUDE REGEX "brown_audio_sink/")
    set(SRC ${SRC} ${TEST_SRC})
endif()

if(MSVC)
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
    add_compile_options(/wd4996)
else()
    add_compile_options(-Wno-deprecated-declarations)
endif()

# Configure backend sources
if (OPT_BACKEND_GLFW)
    file(GLOB_RECURSE BACKEND_SRC "backends/glfw/*.cpp" "backends/glfw/*.c")

endif (OPT_BACKEND_GLFW)
if (OPT_BACKEND_ANDROID)
    file(GLOB_RECURSE BACKEND_SRC "backends/android/*.cpp" "backends/android/*.c")
    set(BACKEND_SRC ${BACKEND_SRC} ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
endif (OPT_BACKEND_ANDROID)

if(BUILD_TESTS)
    set(SRC ${SRC} ../tests/test_utils.cpp)
endif ()

# Add code to dyn lib (static archive when all modules live in one image)
set(CORE_SRC ${SRC} ${BACKEND_SRC})
if (SDRPP_SHIM)
    list(APPEND CORE_SRC ${SDRPP_SHIM_CLIENT_SOURCES})
endif ()
if (SDRPP_STATIC_MODULES)
    add_library(sdrpp_core STATIC ${CORE_SRC})
else ()
    add_library(sdrpp_core SHARED ${CORE_SRC})
endif ()
if (SDRPP_SHIM)
    if (SDRPP_FTLC)
        target_include_directories(sdrpp_core BEFORE PUBLIC ${SDRPP_SHIM_CLIENT_INCLUDE})
    else ()
        target_include_directories(sdrpp_core PUBLIC ${SDRPP_SHIM_CLIENT_INCLUDE})
    endif ()
    target_include_directories(sdrpp_core PRIVATE ${SDRPP_SHIM_C_INCLUDE})
    target_compile_options(sdrpp_core PRIVATE ${SDRPP_SHIM_EXTRA_DEFINES})
endif ()

if(APPLE)
    sdrpp_shim_has(coreaudio _shim_coreaudio)
    if (NOT _shim_platform)
        list(APPEND CORE_LIBS
            "-framework CoreFoundation"
            "-framework Security"
            "-framework CFNetwork"
        )
    endif ()
    if (NOT _shim_vdsp)
        list(APPEND CORE_LIBS "-framework Accelerate")
    endif ()
    if (NOT _shim_coreaudio)
        list(APPEND CORE_LIBS
            "-framework AudioToolbox"
            "-framework CoreAudio"
        )
    endif ()
endif()


# Set compiler options
target_compile_options(sdrpp_core PRIVATE ${SDRPP_COMPILER_FLAGS})

# Set the install prefix
target_compile_definitions(sdrpp_core PUBLIC INSTALL_PREFIX="${CMAKE_INSTALL_PREFIX}")

# Include core headers
target_include_directories(sdrpp_core PUBLIC "src/")
target_include_directories(sdrpp_core PUBLIC "src/imgui")

# Configure backend includes and libraries
if (OPT_BACKEND_GLFW)
    target_include_directories(sdrpp_core PUBLIC "backends/glfw")
    target_include_directories(sdrpp_core PUBLIC "backends/glfw/imgui")

    if (MSVC)
        # GLFW3
        find_package(glfw3 CONFIG REQUIRED)
        target_link_libraries(sdrpp_core PUBLIC glfw)
    else()
        find_package(PkgConfig)
        pkg_check_modules(GLFW3 REQUIRED glfw3)

        target_include_directories(sdrpp_core PUBLIC ${GLFW3_INCLUDE_DIRS})
        sdrpp_shim_has(glfw _shim_glfw)
        if (NOT _shim_glfw)
            list(APPEND CORE_LIB_DIRS ${GLFW3_LIBRARY_DIRS})
            list(APPEND CORE_LIBS ${GLFW3_LIBRARIES})
        endif ()
    endif()
endif (OPT_BACKEND_GLFW)
if (OPT_BACKEND_ANDROID)
    target_include_directories(sdrpp_core PUBLIC "backends/android")
    target_include_directories(sdrpp_core PUBLIC "backends/android/imgui")
endif (OPT_BACKEND_ANDROID)

# Link to libcorrect
if (USE_INTERNAL_LIBCORRECT)
    target_include_directories(sdrpp_core PUBLIC "libcorrect/include")
    set(CORRECT_TARGET_LIBS correct_static)
    if (SDRPP_FTLC)
        set(CORRECT_TARGET_LIBS correct-reed-solomon correct-convolutional)
    endif ()
    target_link_libraries(sdrpp_core PUBLIC ${CORRECT_TARGET_LIBS})
endif (USE_INTERNAL_LIBCORRECT)

if (OPT_OVERRIDE_STD_FILESYSTEM)
    target_include_directories(sdrpp_core PUBLIC "std_replacement")
endif (OPT_OVERRIDE_STD_FILESYSTEM)

if (MSVC)
    # Lib path
    target_link_directories(sdrpp_core PUBLIC "C:/Program Files/PothosSDR/lib/")

    # Misc headers
    target_include_directories(sdrpp_core PUBLIC "C:/Program Files/PothosSDR/include/")

    # Volk
    target_link_libraries(sdrpp_core PUBLIC volk)

    # OpenGL
    find_package(OpenGL REQUIRED)
    target_link_libraries(sdrpp_core PUBLIC OpenGL::GL)

    # GLFW3
    find_package(glfw3 CONFIG REQUIRED)
    target_link_libraries(sdrpp_core PUBLIC glfw)

    # FFTW3
    find_package(FFTW3f CONFIG REQUIRED)
    target_link_libraries(sdrpp_core PUBLIC FFTW3::fftw3f )
    set(FFTW3f_LIBRARIES ${FFTW3_LIBRARIES})
    set(FFTW3f_LIBRARY_DIRS ${FFTW3_LIBRARY_DIRS})
    set(FFTW3f_INCLUDE_DIRS ${FFTW3_INCLUDE_DIRS})
    find_package(FFTW3 CONFIG REQUIRED)
    target_link_libraries(sdrpp_core PUBLIC FFTW3::fftw3 )

    # WinSock2
    target_link_libraries(sdrpp_core PUBLIC wsock32 ws2_32 iphlpapi)

    # ZSTD
    find_package(zstd CONFIG REQUIRED)
    target_link_libraries(sdrpp_core PUBLIC zstd::libzstd_shared)
elseif (ANDROID)
    target_include_directories(sdrpp_core PUBLIC
        ${SDR_KIT_ROOT}/${ANDROID_ABI}/include
        ${ANDROID_NDK}/sources/android/native_app_glue
    )

    target_link_libraries(sdrpp_core PUBLIC
        ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/libvolk.so
        ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/libfftw3f.so
        ${SDR_KIT_ROOT}/${ANDROID_ABI}/lib/libzstd.so
        android
        EGL
        GLESv3
        log
    )
else()
    find_package(PkgConfig)
    find_package(OpenGL REQUIRED)



    pkg_check_modules(FFTW3 REQUIRED fftw3f)
    set(FFTW3F_LIBRARIES ${FFTW3_LIBRARIES})
    set(FFTW3F_LIBRARY_DIRS ${FFTW3_LIBRARY_DIRS})
    set(FFTW3F_INCLUDE_DIRS ${FFTW3_INCLUDE_DIRS})
    pkg_check_modules(FFTW3 REQUIRED fftw3)


    # temp

    pkg_check_modules(VOLK REQUIRED volk)
    pkg_check_modules(GLFW3 REQUIRED glfw3)
    pkg_check_modules(LIBZSTD REQUIRED libzstd)

    message(STATUS "VOLK=${VOLK_INCLUDE_DIRS}")


    target_include_directories(sdrpp_core PUBLIC
        ${OPENGL_INCLUDE_DIRS}
        ${FFTW3_INCLUDE_DIRS}
        ${FFTW3F_INCLUDE_DIRS}
        ${GLFW3_INCLUDE_DIRS}
        ${VOLK_INCLUDE_DIRS}
        ${LIBZSTD_INCLUDE_DIRS}
    )

    sdrpp_shim_has(opengl _shim_opengl)
    sdrpp_shim_has(fftw3f _shim_fftw3f)
    sdrpp_shim_has(glfw _shim_glfw)
    sdrpp_shim_has(zstd _shim_zstd)
    if (NOT _shim_opengl)
        list(APPEND CORE_LIB_DIRS ${OPENGL_LIBRARY_DIRS})
        list(APPEND CORE_LIBS ${OPENGL_LIBRARIES})
    endif ()
    # fftw3f is the only FFTW library used; the double-precision fftw3 link is
    # kept for parity with the reference build and dropped with it.
    if (NOT _shim_fftw3f)
        list(APPEND CORE_LIB_DIRS ${FFTW3_LIBRARY_DIRS} ${FFTW3F_LIBRARY_DIRS})
        list(APPEND CORE_LIBS ${FFTW3_LIBRARIES} ${FFTW3F_LIBRARIES})
    endif ()
    if (NOT _shim_glfw)
        list(APPEND CORE_LIB_DIRS ${GLFW3_LIBRARY_DIRS})
        list(APPEND CORE_LIBS ${GLFW3_LIBRARIES})
    endif ()
    if (NOT _shim_volk)
        list(APPEND CORE_LIB_DIRS ${VOLK_LIBRARY_DIRS})
        list(APPEND CORE_LIBS ${VOLK_LIBRARIES})
    endif ()
    if (NOT _shim_zstd)
        list(APPEND CORE_LIB_DIRS ${LIBZSTD_LIBRARY_DIRS})
        list(APPEND CORE_LIBS ${LIBZSTD_LIBRARIES})
    endif ()

    if (NOT USE_INTERNAL_LIBCORRECT)
        pkg_check_modules(CORRECT REQUIRED libcorrect)
        target_include_directories(sdrpp_core PUBLIC ${CORRECT_INCLUDE_DIRS})
        list(APPEND CORE_LIB_DIRS ${CORRECT_LIBRARY_DIRS})
        list(APPEND CORE_LIBS ${CORRECT_LIBRARIES})
    endif (NOT USE_INTERNAL_LIBCORRECT)

    if (${CMAKE_SYSTEM_NAME} MATCHES "Linux")
        list(APPEND CORE_LIBS stdc++fs)
    endif ()

endif ()

# Every non-system library not served by the shim was appended above.
target_link_directories(sdrpp_core PUBLIC ${CORE_LIB_DIRS})
target_link_libraries(sdrpp_core PUBLIC ${CORE_LIBS})

set(CORE_FILES ${RUNTIME_OUTPUT_DIRECTORY} PARENT_SCOPE)


# cmake .. "-DCMAKE_TOOLCHAIN_FILE=C:/dev/vcpkg/scripts/buildsystems/vcpkg.cmake"

# Install directives
if (NOT SDRPP_STATIC_MODULES)
    install(TARGETS sdrpp_core DESTINATION lib)
endif ()
