cmake_minimum_required(VERSION 3.13)
project(noise_reduction_logmmse)

if (SDRPP_STATIC_MODULES)
# The omlsa_mcra sources are compiled into sdrpp_core for the core noise
# reduction backend; the module reuses those definitions in the static image.
file(GLOB SRC "src/*.cpp")
else ()
file(GLOB SRC "src/*.cpp" "src/omlsa_mcra/*.cpp")
endif ()

include(${SDRPP_MODULE_CMAKE})

target_include_directories(noise_reduction_logmmse PRIVATE "src/")
target_include_directories(noise_reduction_logmmse PRIVATE "src/omlsa_mcra")
target_include_directories(noise_reduction_logmmse PRIVATE "../../decoder_modules/radio/src")
