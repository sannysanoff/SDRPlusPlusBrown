# Shared setup for a module target compiled into the single sdrpp image in the
# shlibs host build (used by sdrpp_module.cmake and by the modules that carry
# their own CMakeLists: hl2_source, ft8_decoder, tci_server).

function(sdrpp_shlibs_configure_module TARGET)
    target_include_directories(${TARGET} PRIVATE ${SDRPP_SHLIBS_CLIENT_INCLUDE} ${SDRPP_SHLIBS_C_INCLUDE})
    target_compile_options(${TARGET} PRIVATE ${SDRPP_SHLIBS_EXTRA_DEFINES})
    # Rename the five module ABI symbols so every module can live in one image.
    target_compile_definitions(${TARGET} PRIVATE
        _INFO_=${TARGET}_INFO_
        _INIT_=${TARGET}_INIT_
        _CREATE_INSTANCE_=${TARGET}_CREATE_INSTANCE_
        _DELETE_INSTANCE_=${TARGET}_DELETE_INSTANCE_
        _END_=${TARGET}_END_)
    # Generated 6th method: availability gate for this module's shim dependencies.
    set(_shlibs_deps ${SDRPP_STATIC_MODULE_DEPS_${TARGET}})
    set(_shlibs_deps_c "0")
    if (_shlibs_deps)
        set(_shlibs_deps_c "")
        foreach (_d ${_shlibs_deps})
            set(_shlibs_deps_c "${_shlibs_deps_c}\"${_d}\", ")
        endforeach ()
        set(_shlibs_deps_c "${_shlibs_deps_c}0")
    endif ()
    set(_shlibs_gate "${CMAKE_BINARY_DIR}/shlibs_gen/${TARGET}_gate.cpp")
    file(WRITE "${_shlibs_gate}"
"#include \"shlibs_client.h\"
static const char* const shlibs_gate_deps[] = { ${_shlibs_deps_c} };
extern \"C\" const char* ${TARGET}_SHLIBS_GATE_(void) { return sdrpp_shlibs_check(shlibs_gate_deps); }
")
    target_sources(${TARGET} PRIVATE "${_shlibs_gate}")
    set_property(GLOBAL APPEND PROPERTY SDRPP_STATIC_MODULES ${TARGET})
endfunction()
