# Forge Project CMakeLists.txt
cmake_minimum_required(VERSION 3.20)
project(CCForge VERSION 0.1.0 LANGUAGES CXX)

# This project relies on C++23 language features (e.g. requires-expressions).
# Do not silently downgrade user-provided standards; require at least C++23.
if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 23)
endif()
if(CMAKE_CXX_STANDARD LESS 23)
    message(FATAL_ERROR "Forge requires C++23 or later. Please set -DCMAKE_CXX_STANDARD=23 (or newer).")
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Always include forge.cmake to configure the library
include(${CMAKE_CURRENT_SOURCE_DIR}/forge.cmake)

# Detect if this is the top-level project
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(FORGE_IS_TOP_LEVEL TRUE)
else()
    set(FORGE_IS_TOP_LEVEL FALSE)
endif()

option(FORGE_ENABLE_INSTALL "Install CC Forge headers and CMake package config" ${FORGE_IS_TOP_LEVEL})

option(FORGE_INSTALL_RECIPES "Install optional CC Forge recipe headers" OFF)
if(FORGE_ENABLE_INSTALL)
    if(FORGE_INSTALL_RECIPES AND NOT _FORGE_RECIPE_INCLUDE_DIR)
        message(FATAL_ERROR "FORGE_INSTALL_RECIPES=ON requires Forge extensions and recipe headers")
    endif()
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    set(FORGE_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/CCForge"
        CACHE STRING "Install directory for CC Forge CMake package files")
    set(FORGE_INSTALL_BACKPORTDIR "${CMAKE_INSTALL_DATADIR}/ccforge/backport"
        CACHE STRING "Install directory for CC Forge standard-header backports")

    set(FORGE_INSTALL_SOURCEDIR "${CMAKE_INSTALL_DATADIR}/ccforge/src"
        CACHE STRING "Install directory for CC Forge optional sources")

    set(FORGE_INSTALL_RECIPEDIR "${CMAKE_INSTALL_DATADIR}/ccforge/recipes/include")
    set(_forge_package_extension_check "")
    if(FORGE_ENABLE_EXTENSIONS)
        set(_forge_package_extension_check [=[
if(NOT IS_DIRECTORY "${_CCFORGE_PACKAGE_INCLUDE_DIR}/forge")
    message(FATAL_ERROR "CC Forge requires an extension header directory at ${_CCFORGE_PACKAGE_INCLUDE_DIR}/forge")
endif()
]=])
    endif()
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CCForgeConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/CCForgeConfig.cmake"
        INSTALL_DESTINATION "${FORGE_INSTALL_CMAKEDIR}"
        PATH_VARS
            CMAKE_INSTALL_INCLUDEDIR
            FORGE_INSTALL_BACKPORTDIR
            FORGE_INSTALL_SOURCEDIR
            FORGE_INSTALL_RECIPEDIR
    )

    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/CCForgeConfigVersion.cmake"
        VERSION "${PROJECT_VERSION}"
        COMPATIBILITY SameMinorVersion
        ARCH_INDEPENDENT
    )

    if(FORGE_ENABLE_EXTENSIONS)
        install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    endif()
    if(FORGE_INSTALL_RECIPES)
        install(DIRECTORY "${_FORGE_RECIPE_INCLUDE_DIR}/forge/recipes"
            DESTINATION "${FORGE_INSTALL_RECIPEDIR}/forge"
            FILES_MATCHING PATTERN "*.hpp")
    endif()
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/backport/"
        DESTINATION "${FORGE_INSTALL_BACKPORTDIR}")
    install(FILES
        src/std/parallel_scheduler/parallel_scheduler_default.cpp
        src/std/parallel_scheduler/default_pool.cpp
        src/std/parallel_scheduler/default_workers.cpp
        src/std/parallel_scheduler/default_query.cpp
        DESTINATION "${FORGE_INSTALL_SOURCEDIR}/std/parallel_scheduler")
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/forge.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ForgeBackportProbes.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ForgeExtensions.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ForgeMsvcHeaders.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ForgeProbeFingerprint.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ForgeConfiguration.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ForgeLanguageGuard.h.in"
        "${CMAKE_CURRENT_BINARY_DIR}/CCForgeConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/CCForgeConfigVersion.cmake"
        DESTINATION "${FORGE_INSTALL_CMAKEDIR}")
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/cmake/probes/"
        DESTINATION "${FORGE_INSTALL_CMAKEDIR}/probes")
endif()

# If top-level project, build examples and tests
if(FORGE_IS_TOP_LEVEL)
    message(STATUS "Forge: Building as top-level project")

    option(FORGE_BUILD_EXAMPLES "Build Forge examples" ON)
    option(FORGE_BUILD_TESTS "Build Forge tests" ON)

    if(FORGE_BUILD_TESTS)
        enable_testing()
        if(TARGET forge::recipes)
            # A focused build for the registered recipe tests and smoke examples.
            add_custom_target(forge_recipe_programs)
        endif()
    endif()

    if(FORGE_BUILD_EXAMPLES)
        add_subdirectory(example)
    endif()

    if(FORGE_BUILD_TESTS)
        add_subdirectory(test)
    endif()

    # The runtime gate runs outside CTest. Record what this configuration
    # expects, independently of whether the build produced the executables.
    set(_forge_io_uring_gate "backend=${FORGE_HAS_FORGE_IO_URING_BACKEND}\n")
    if(FORGE_HAS_FORGE_IO_URING_BACKEND AND FORGE_BUILD_TESTS
            AND FORGE_TEST_ENABLE_FORGE AND FORGE_TEST_ENABLE_FORGE_IO)
        string(APPEND _forge_io_uring_gate "strict=ON\n")
        if(FORGE_TEST_HAS_SYSCALL_WRAP)
            string(APPEND _forge_io_uring_gate "fault=ON\n")
        endif()
    endif()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ccforge-io-uring-gate.txt" "${_forge_io_uring_gate}")
else()
    message(STATUS "Forge: Building as subproject")
endif()
