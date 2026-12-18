# Change only a synthetic native header across successive configurations.
# An imported target exercises the path without a dependency scanner.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeProbeDependencies.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")
set(CMAKE_CXX_STANDARD 17)
set(_forge_sender_markers FORGE_SENDERS_PARTIAL_SET_VALUE)
set(_forge_execution_marker_results
    ${_forge_sender_markers} FORGE_PARALLEL_SPI_PARTIAL_RECEIVER_PROXY)
if(MARKER_IMPORTED)
    # Keep the synthetic standard headers on the fixture's ordinary include
    # path. Imported include directories can follow the compiler's own STL.
    add_library(marker_requirements INTERFACE IMPORTED)
    target_compile_definitions(marker_requirements INTERFACE FORGE_MARKER_FROM_TARGET)
    set(CMAKE_REQUIRED_LIBRARIES marker_requirements)
endif()
_forge_refresh_probe_cache(FORGE_MARKER_KEY fixed WITH_DEPENDENCIES
    FORGE_EXECUTION_MARKERS_ABSENT ${_forge_execution_marker_results})
include("${CMAKE_CURRENT_LIST_DIR}/ForgeProbeExecutionMarkers.cmake")

if(FORGE_EXECUTION_MARKERS_ABSENT)
    if(FORGE_SENDERS_PARTIAL OR FORGE_TASK_PARTIAL OR FORGE_PARALLEL_SCHEDULER_PARTIAL
            OR FORGE_PARALLEL_SPI_PARTIAL OR FORGE_SENDERS_PARTIAL_SET_VALUE
            OR FORGE_PARALLEL_SPI_PARTIAL_RECEIVER_PROXY)
        message(FATAL_ERROR "A removed execution marker survived reconfiguration")
    endif()
    set(_answer absent)
elseif(FORGE_SENDERS_PARTIAL)
    set(_answer core)
elseif(FORGE_PARALLEL_SPI_PARTIAL)
    set(_answer spi)
else()
    message(FATAL_ERROR "No marker or proof of absence")
endif()
file(WRITE "${CMAKE_BINARY_DIR}/answer.txt" "${_answer}")
