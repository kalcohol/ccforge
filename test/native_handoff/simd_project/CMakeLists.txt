cmake_minimum_required(VERSION 3.20)
project(forge_simd_handoff LANGUAGES CXX)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(simd_fixture_include "${CMAKE_CURRENT_SOURCE_DIR}/${SIMD_CASE}_include")
set(CMAKE_REQUIRED_INCLUDES "${simd_fixture_include}")
include("${FORGE_ROOT_DIR}/forge.cmake")

# Exercise the real example gate. The complete example uses backport-only APIs.
add_subdirectory("${FORGE_ROOT_DIR}/example" examples EXCLUDE_FROM_ALL)
add_executable(simd_consumer main.cpp)
target_link_libraries(simd_consumer PRIVATE forge::std)
if(TARGET simd_complete_example)
    message(FATAL_ERROR "The backport-only example must stay disabled with native SIMD")
endif()
if(SIMD_CASE STREQUAL "cpp26")
    if(NOT FORGE_SIMD_FULL OR NOT TARGET simd_example)
        message(FATAL_ERROR "The C++26 fixture must enable the portable SIMD example")
    endif()
    add_dependencies(simd_consumer simd_example)
elseif(FORGE_SIMD_FULL OR NOT FORGE_SIMD_PARTIAL OR TARGET simd_example)
    message(FATAL_ERROR "The partial fixture must disable the SIMD examples")
endif()

# Route both consumers through the wrapper before the synthetic native header.
target_include_directories(forge_std BEFORE INTERFACE
    "${FORGE_BACKPORT_DIR}" "${simd_fixture_include}")
if(MSVC)
    get_target_property(definitions forge_std INTERFACE_COMPILE_DEFINITIONS)
    list(FILTER definitions EXCLUDE REGEX "^FORGE_MSVC_SIMD_HEADER=")
    set_property(TARGET forge_std PROPERTY INTERFACE_COMPILE_DEFINITIONS "${definitions}")
    target_compile_definitions(forge_std INTERFACE
        FORGE_MSVC_SIMD_HEADER="${simd_fixture_include}/simd")
endif()
