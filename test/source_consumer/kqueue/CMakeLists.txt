cmake_minimum_required(VERSION 3.20)
project(ForgeKqueueConfig LANGUAGES CXX)

# Isolate the real extension probes from the standard library feature checks.
find_package(Threads REQUIRED)
add_library(forge::std INTERFACE IMPORTED)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(FORGE_INCLUDE_DIR "${root}/include")
include("${root}/cmake/ForgeConfiguration.cmake")

# Set the requested slices after compiler identification. A rejection must
# come from the extension probe, not CMake's compiler bootstrap.
set(CMAKE_OSX_ARCHITECTURES arm64)
if(UNIVERSAL)
    list(APPEND CMAKE_OSX_ARCHITECTURES x86_64)
endif()
set(CMAKE_OSX_DEPLOYMENT_TARGET "${DEPLOYMENT}")
if(BAD_LINK)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    list(APPEND CMAKE_REQUIRED_LIBRARIES ccforge_missing_kqueue_test_library)
endif()
include("${root}/cmake/ForgeExtensions.cmake")

get_target_property(definitions forge INTERFACE_COMPILE_DEFINITIONS)
foreach(feature IN ITEMS FORGE_HAS_FORGE_IO_BACKEND FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
    if(EXPECT_ENABLED)
        if(NOT ${feature} OR NOT "${feature}=1" IN_LIST definitions)
            message(FATAL_ERROR "Missing ${feature} in the macOS configuration")
        endif()
    elseif(NOT DEFINED ${feature} OR ${feature} OR "${feature}=1" IN_LIST definitions)
        message(FATAL_ERROR "Unexpected ${feature} in the macOS configuration")
    endif()
endforeach()
