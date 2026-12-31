# Get needed values depending on if this is in-tree or out-of-tree
if (NOT SDRPP_CORE_ROOT)
    set(SDRPP_CORE_ROOT "@SDRPP_CORE_ROOT@")
endif ()
if (NOT SDRPP_MODULE_COMPILER_FLAGS)
    set(SDRPP_MODULE_COMPILER_FLAGS @SDRPP_MODULE_COMPILER_FLAGS@)
endif ()

# Created shared lib and link to core (object library when all modules are
# linked into the sdrpp executable)
if (SDRPP_STATIC_MODULES)
    add_library(${PROJECT_NAME} OBJECT ${SRC})
else ()
    add_library(${PROJECT_NAME} SHARED ${SRC})
endif ()
target_link_libraries(${PROJECT_NAME} PRIVATE sdrpp_core)
target_include_directories(${PROJECT_NAME} PRIVATE "${SDRPP_CORE_ROOT}/src/")
set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "")
if(MSVC)
    add_compile_options(/wd4996)
else()
    add_compile_options(-Wno-deprecated-declarations)
endif()
# Set compile arguments; avoid applying C++-only flags to C sources.
set(_sdrpp_module_c_flags ${SDRPP_MODULE_COMPILER_FLAGS})
list(REMOVE_ITEM _sdrpp_module_c_flags -std=c++17 /std:c++17 /EHsc)
target_compile_options(${PROJECT_NAME} PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SDRPP_MODULE_COMPILER_FLAGS}>
    $<$<COMPILE_LANGUAGE:C>:${_sdrpp_module_c_flags}>
)

if (SDRPP_STATIC_MODULES OR SDRPP_SHIM)
    sdrpp_shim_configure_module(${PROJECT_NAME})
endif ()
if (NOT SDRPP_STATIC_MODULES)
    # Install directives
    install(TARGETS ${PROJECT_NAME} DESTINATION lib/sdrpp/plugins)
endif ()

# Resolve a module dependency. The shim id is recorded on the target for the
# module availability gate; when the build links libraries directly, the
# pkg-config module is resolved and linked here as well.
function(sdrpp_module_pkg TARGET ID PKG)
    set_property(TARGET ${TARGET} APPEND PROPERTY SDRPP_SHIM_DEPS ${ID})
    sdrpp_shim_has(${ID} _shimmed)
    if (_shimmed)
        return()
    endif ()
    string(TOUPPER "${ID}" _id_upper)
    string(REGEX REPLACE "[^A-Z0-9]" "_" _id_upper "${_id_upper}")
    set(_prefix "SDRPP_PKG_${_id_upper}")
    find_package(PkgConfig)
    pkg_check_modules(${_prefix} REQUIRED ${PKG})
    target_include_directories(${TARGET} PRIVATE ${${_prefix}_INCLUDE_DIRS})
    target_link_directories(${TARGET} PRIVATE ${${_prefix}_LIBRARY_DIRS})
    target_link_libraries(${TARGET} PRIVATE ${${_prefix}_LIBRARIES})
endfunction()

# Record a shim dependency for a module whose library is not resolved through
# pkg-config (framework or directly linked library).
function(sdrpp_module_requires TARGET ID)
    set_property(TARGET ${TARGET} APPEND PROPERTY SDRPP_SHIM_DEPS ${ID})
endfunction()
