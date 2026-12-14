cmake_minimum_required(VERSION 3.20)

project(CCForgeSourceConsumer LANGUAGES CXX)

if(NOT DEFINED CCFORGE_SOURCE_DIR)
    message(FATAL_ERROR "CCFORGE_SOURCE_DIR must point at the CC Forge source tree")
endif()
if(NOT DEFINED CCFORGE_CONSUMER_MODE)
    message(FATAL_ERROR "CCFORGE_CONSUMER_MODE must be INCLUDE, ADD_SUBDIRECTORY or FETCH")
endif()

if(DEFINED CCFORGE_FOREIGN_TARGET)
    if(CCFORGE_FOREIGN_TARGET MATCHES "^forge(_|::)std_parallel_scheduler$")
        add_library(${CCFORGE_FOREIGN_TARGET} INTERFACE IMPORTED)
    elseif(CCFORGE_FOREIGN_TARGET MATCHES "^(std|forge|recipes)$")
        add_library(forge::${CCFORGE_FOREIGN_TARGET} INTERFACE IMPORTED)
    else()
        message(FATAL_ERROR
            "Unsupported CCFORGE_FOREIGN_TARGET=${CCFORGE_FOREIGN_TARGET}")
    endif()
endif()

if(CCFORGE_CONSUMER_MODE STREQUAL "INCLUDE")
    include("${CCFORGE_SOURCE_DIR}/forge.cmake")
    include("${CCFORGE_SOURCE_DIR}/forge.cmake")
elseif(CCFORGE_CONSUMER_MODE STREQUAL "ADD_SUBDIRECTORY")
    add_subdirectory("${CCFORGE_SOURCE_DIR}" ccforge)
elseif(CCFORGE_CONSUMER_MODE STREQUAL "FETCH")
    include(FetchContent)
    FetchContent_Declare(ccforge SOURCE_DIR "${CCFORGE_SOURCE_DIR}")
    FetchContent_MakeAvailable(ccforge)
else()
    message(FATAL_ERROR "Unsupported CCFORGE_CONSUMER_MODE=${CCFORGE_CONSUMER_MODE}")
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
            "CC Forge source consumption unexpectedly created ${_ccforge_gtest_target}")
    endif()
endforeach()

include(../execution/parallel_scheduler_smoke/consumer.cmake)
include("${CMAKE_CURRENT_LIST_DIR}/recipe.cmake")

add_executable(ccforge_source_consumer main.cpp)
target_link_libraries(ccforge_source_consumer PRIVATE forge::forge)

# Root probes are cached and remain visible after add_subdirectory returns;
# the derived PARTIAL variable belongs to the child directory's scope.
if(FORGE_FORCE_HIVE_BACKPORT OR FORGE_HIVE_FULL OR
        (NOT FORGE_HIVE_PARTIAL_MACRO AND NOT FORGE_HIVE_PARTIAL_LIMITS
            AND NOT FORGE_HIVE_PARTIAL_TEMPLATE AND NOT FORGE_HIVE_PARTIAL_PMR))
    foreach(surface IN ITEMS std forge)
        add_executable(ccforge_source_hive_${surface} ../consumer_hive.cpp)
        target_link_libraries(ccforge_source_hive_${surface} PRIVATE forge::${surface})
    endforeach()
    target_compile_definitions(ccforge_source_hive_std PRIVATE CCFORGE_CONSUMER_STD_ONLY=1)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/hive-consumers.txt" "ENABLED\n")
else()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/hive-consumers.txt" "PARTIAL\n")
endif()

add_library(ccforge_source_exported_consumer INTERFACE)
target_link_libraries(ccforge_source_exported_consumer INTERFACE forge::forge)

add_library(ccforge_source_std_exported_consumer INTERFACE)
target_link_libraries(ccforge_source_std_exported_consumer INTERFACE forge::std)

add_library(ccforge_source_recipes_exported_consumer INTERFACE)
target_link_libraries(ccforge_source_recipes_exported_consumer INTERFACE forge::recipes)

install(TARGETS
        ccforge_source_recipes_exported_consumer
        ccforge_source_exported_consumer
        ccforge_source_std_exported_consumer
    EXPORT CCForgeSourceConsumerTargets)
install(EXPORT CCForgeSourceConsumerTargets
    NAMESPACE ccforge_source_consumer::
    DESTINATION lib/cmake/CCForgeSourceConsumer)
