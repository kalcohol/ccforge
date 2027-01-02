cmake_minimum_required(VERSION 3.20)

project(CCForgeInstallConsumer LANGUAGES CXX)

if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 23)
endif()
if(CMAKE_CXX_STANDARD LESS 23)
    message(FATAL_ERROR "CC Forge install consumer requires C++23 or later")
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(DEFINED CCFORGE_FOREIGN_TARGET)
    add_library(${CCFORGE_FOREIGN_TARGET} INTERFACE IMPORTED)
endif()
find_package(CCForge 0.1 CONFIG REQUIRED)
include(../execution/parallel_scheduler_smoke/consumer.cmake)
if(CCFORGE_EXPECT_RECIPES)
    # Re-importing an opted-in package must preserve the same targets.
    find_package(CCForge 0.1 CONFIG REQUIRED)
    include("${CMAKE_CURRENT_LIST_DIR}/../source_consumer/recipe.cmake")
elseif(TARGET forge::recipes)
    message(FATAL_ERROR "This consumer did not request a package containing recipes")
endif()

foreach(_ccforge_gtest_target IN ITEMS
        gtest
        gtest_main
        gmock
        gmock_main
        GTest::gtest
        GTest::gtest_main
        GTest::gmock
        GTest::gmock_main
        GTest::GTest
        GTest::Main)
    if(TARGET ${_ccforge_gtest_target})
        message(FATAL_ERROR
            "The installed CC Forge package unexpectedly exposed ${_ccforge_gtest_target}")
    endif()
endforeach()

if(FORGE_NEEDS_BACKPORT)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.25)
        get_target_property(_shadow_is_system forge::std SYSTEM)
        if(_shadow_is_system)
            message(FATAL_ERROR "The installed shadow root must precede system headers")
        endif()
    elseif(CMAKE_VERSION VERSION_GREATER_EQUAL 3.23)
        get_target_property(_shadow_no_system forge::std IMPORTED_NO_SYSTEM)
        if(NOT _shadow_no_system)
            message(FATAL_ERROR "The installed shadow root must precede system headers")
        endif()
    endif()
endif()

add_executable(ccforge_install_std_consumer std_main.cpp)
target_link_libraries(ccforge_install_std_consumer PRIVATE forge::std)
foreach(_component IN ITEMS INDIRECT POLYMORPHIC SATURATION_ARITHMETIC)
    if(FORGE_${_component}_FULL OR NOT FORGE_${_component}_PARTIAL)
        target_compile_definitions(ccforge_install_std_consumer PRIVATE
            CCFORGE_USE_${_component}=1)
    endif()
endforeach()
if(FORGE_RANGES_CONCAT_SURFACE OR NOT FORGE_RANGES_CONCAT_PARTIAL)
    target_compile_definitions(ccforge_install_std_consumer PRIVATE CCFORGE_USE_RANGES_CONCAT=1)
endif()
if(FORGE_RANGES_CACHE_LATEST_SURFACE OR FORGE_HAS_RANGES_CACHE_LATEST_BACKPORT)
    target_compile_definitions(ccforge_install_std_consumer PRIVATE CCFORGE_USE_RANGES_CACHE_LATEST=1)
endif()
if(NOT FORGE_RANGES_INDICES_PARTIAL)
    target_compile_definitions(ccforge_install_std_consumer PRIVATE CCFORGE_USE_RANGES_INDICES=1)
endif()
if(FORGE_RANGES_AS_INPUT_SURFACE OR FORGE_HAS_RANGES_AS_INPUT_BACKPORT)
    target_compile_definitions(ccforge_install_std_consumer PRIVATE CCFORGE_USE_RANGES_AS_INPUT=1)
endif()
if(FORGE_INPLACE_VECTOR_FULL OR FORGE_HAS_INPLACE_VECTOR_BACKPORT)
    target_compile_definitions(ccforge_install_std_consumer PRIVATE CCFORGE_USE_INPLACE_VECTOR=1)
endif()

add_library(ccforge_install_std_exported_consumer INTERFACE)
target_link_libraries(ccforge_install_std_exported_consumer INTERFACE forge::std)

if(CCFORGE_EXPECT_STANDARD_ONLY)
    if(FORGE_ENABLE_EXTENSIONS OR TARGET forge::forge OR TARGET forge)
        message(FATAL_ERROR "The standard-only package must not enable Forge extensions")
    endif()
    foreach(_backend IN ITEMS BACKEND LINUX_EPOLL_BACKEND WINDOWS_IOCP_BACKEND
            MACOS_KQUEUE_BACKEND URING_BACKEND)
        if(NOT DEFINED FORGE_HAS_FORGE_IO_${_backend} OR FORGE_HAS_FORGE_IO_${_backend})
            message(FATAL_ERROR "The standard-only package must publish OFF for ${_backend}")
        endif()
    endforeach()
    get_target_property(_guard_standard forge::std FORGE_PROBE_CXX_STANDARD)
    get_target_property(_guard_options forge::std INTERFACE_COMPILE_OPTIONS)
    if(NOT _guard_standard STREQUAL CMAKE_CXX_STANDARD OR
            NOT _guard_options MATCHES "CCForgeLanguageGuard[.]h" OR
            NOT EXISTS "${CMAKE_BINARY_DIR}/CMakeFiles/CCForgeLanguageGuard.h")
        message(FATAL_ERROR "forge::std did not propagate the consumer language guard")
    endif()

    # Additional negative control when CMake can request distinct dialects.
    file(REMOVE "${CMAKE_CURRENT_BINARY_DIR}/language-guard-negative.txt")
    if(CMAKE_CXX_STANDARD STREQUAL "23" AND "cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
        file(READ "${CMAKE_BINARY_DIR}/CMakeFiles/CCForgeLanguageGuard.h" _guard)
        if(_guard MATCHES "probes used C[+][+]23")
            file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/guard_mismatch.cpp" "int main() {}\n")
            add_executable(ccforge_install_guard_mismatch EXCLUDE_FROM_ALL guard_mismatch.cpp)
            target_link_libraries(ccforge_install_guard_mismatch PRIVATE forge::std)
            set_property(TARGET ccforge_install_guard_mismatch PROPERTY CXX_STANDARD 26)
            file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/language-guard-negative.txt" "ENABLED\n")
        endif()
    endif()
else()
    add_executable(ccforge_install_consumer main.cpp)
    target_link_libraries(ccforge_install_consumer PRIVATE forge::forge)
    if(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
        target_compile_definitions(ccforge_install_consumer PRIVATE CCFORGE_EXPECT_KQUEUE=1)
    endif()
endif()

if(FORGE_FORCE_HIVE_BACKPORT OR FORGE_HIVE_FULL OR
        (NOT FORGE_HIVE_PARTIAL_MACRO AND NOT FORGE_HIVE_PARTIAL_LIMITS
            AND NOT FORGE_HIVE_PARTIAL_TEMPLATE AND NOT FORGE_HIVE_PARTIAL_PMR))
    set(_surfaces std)
    if(NOT CCFORGE_EXPECT_STANDARD_ONLY)
        list(APPEND _surfaces forge)
    endif()
    foreach(surface IN LISTS _surfaces)
        add_executable(ccforge_install_hive_${surface} ../consumer_hive.cpp)
        target_link_libraries(ccforge_install_hive_${surface} PRIVATE forge::${surface})
    endforeach()
    target_compile_definitions(ccforge_install_hive_std PRIVATE CCFORGE_CONSUMER_STD_ONLY=1)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/hive-consumers.txt" "ENABLED\n")
else()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/hive-consumers.txt" "PARTIAL\n")
endif()

install(TARGETS ccforge_install_std_exported_consumer EXPORT CCForgeInstallConsumerTargets)
if(NOT CCFORGE_EXPECT_STANDARD_ONLY)
    add_library(ccforge_install_exported_consumer INTERFACE)
    target_link_libraries(ccforge_install_exported_consumer INTERFACE forge::forge)
    install(TARGETS ccforge_install_exported_consumer EXPORT CCForgeInstallConsumerTargets)
endif()
if(CCFORGE_TEST_REEXPORT)
    add_subdirectory(relay)
endif()
install(EXPORT CCForgeInstallConsumerTargets
    NAMESPACE ccforge_install_consumer::
    DESTINATION lib/cmake/CCForgeInstallConsumer)
