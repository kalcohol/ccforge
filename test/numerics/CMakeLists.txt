cmake_minimum_required(VERSION 3.20)
project(CCForgeNumericChecks LANGUAGES CXX)

find_package(CCForge CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${CCForge_DIR}")
if(TARGET forge::forge OR NOT CMAKE_CROSSCOMPILING OR NOT CMAKE_CROSSCOMPILING_EMULATOR)
    message(FATAL_ERROR "Use the standard-only package and a target emulator")
endif()

enable_testing()
foreach(target IN ITEMS projected_covariance sliding_window)
    add_executable(${target} ${target}.cpp)
    target_link_libraries(${target} PRIVATE forge::std)
    if(NOT NUMERIC_SUITE STREQUAL "lengths")
        add_test(NAME ${target} COMMAND ${target})
    endif()
    target_compile_options(${target} PRIVATE -O3)
endforeach()

if(NUMERIC_SUITE STREQUAL "lengths")
    include(VectorLengths.cmake)
    return()
endif()

set(test_root "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(gtest "${test_root}/../3rdparty/googletest/googletest")
add_library(gtest_main STATIC "${gtest}/src/gtest-all.cc" "${gtest}/src/gtest_main.cc")
target_include_directories(gtest_main PUBLIC "${gtest}/include" PRIVATE "${gtest}")

# Use the same targets and feature definitions as the standard SIMD tests.
set(FORGE_SIMD_RUNTIME_DIR "${test_root}/simd/runtime")
set(FORGE_SIMD_SUPPORT_DIR "${test_root}/simd/support")
function(forge_add_simd_runtime_test target source)
    add_executable(${target} "${FORGE_SIMD_RUNTIME_DIR}/${source}")
    target_include_directories(${target} PRIVATE "${FORGE_SIMD_SUPPORT_DIR}")
    target_link_libraries(${target} PRIVATE gtest_main forge::std)
    add_test(NAME ${target} COMMAND ${target})
endfunction()
add_subdirectory("${FORGE_SIMD_RUNTIME_DIR}" simd)

# Use the same set on both toolchains. The target libc++ has no policy objects.
file(GLOB algorithms CONFIGURE_DEPENDS "${test_root}/linalg/runtime/*.cpp")
foreach(source IN LISTS algorithms)
    get_filename_component(target "${source}" NAME_WE)
    if(NOT target STREQUAL "test_linalg_execution_policy")
        add_executable(${target} "${source}")
        target_link_libraries(${target} PRIVATE gtest_main forge::std)
        add_test(NAME ${target} COMMAND ${target})
    endif()
endforeach()

# Exercise the hot matrix kernels with optimization. The exhaustive layout
# sweep also takes several minutes per emulated CPU without it.
# Keep the bitwise reference and the kernels on the same floating-point
# settings as test/linalg/CMakeLists.txt.
target_compile_options(test_linalg_product_layouts PRIVATE -O3 -fno-fast-math -ffp-contract=off)
