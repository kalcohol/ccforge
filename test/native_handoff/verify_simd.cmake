if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is required")
endif()
if(NOT DEFINED BINARY_DIR)
    message(FATAL_ERROR "BINARY_DIR is required")
endif()
if(NOT DEFINED FORGE_ROOT_DIR)
    message(FATAL_ERROR "FORGE_ROOT_DIR is required")
endif()
if(NOT DEFINED CXX_STANDARD OR CXX_STANDARD STREQUAL "")
    set(CXX_STANDARD 23)
endif()
if(NOT DEFINED GENERATOR OR GENERATOR STREQUAL "")
    set(GENERATOR "Ninja")
endif()

set(configure_args
    "${CMAKE_COMMAND}"
    -G "${GENERATOR}"
    -S "${SOURCE_DIR}"
    -B "${BINARY_DIR}"
    -DCMAKE_CXX_STANDARD=${CXX_STANDARD}
    -DFORGE_ROOT_DIR=${FORGE_ROOT_DIR}
    -DSIMD_CASE=${SIMD_CASE}
    -DFORGE_ENABLE_EXTENSIONS=OFF
    -DFORGE_BUILD_TESTS=OFF
    -DFORGE_BUILD_EXAMPLES=OFF
    -DFORGE_ENABLE_FORGE_IO=OFF)
if(DEFINED PARENT_CACHE AND NOT PARENT_CACHE STREQUAL "")
    list(APPEND configure_args -C "${PARENT_CACHE}")
endif()
if(DEFINED CXX_COMPILER AND NOT CXX_COMPILER STREQUAL "")
    list(APPEND configure_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()
if(DEFINED MAKE_PROGRAM AND NOT MAKE_PROGRAM STREQUAL "")
    list(APPEND configure_args "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()

file(REMOVE_RECURSE "${BINARY_DIR}")

execute_process(
    COMMAND ${configure_args}
    RESULT_VARIABLE configure_result
    OUTPUT_VARIABLE configure_output
    ERROR_VARIABLE configure_error)

set(configure_log "${configure_output}\n${configure_error}")
if(NOT configure_result EQUAL 0)
    message(FATAL_ERROR "${SIMD_CASE} std::simd handoff configure failed:\n${configure_log}")
endif()

string(REGEX REPLACE "[ \t\r\n]+" " " warnings "${configure_error}")
if(SIMD_CASE STREQUAL "cpp26")
    if(NOT configure_log MATCHES "CC Forge probe: SIMD=COMPLETE"
            OR configure_log MATCHES "std::simd native support is present but INCOMPLETE"
            OR warnings MATCHES "FORGE_SIMD_FULL did not pass")
        message(FATAL_ERROR "C++26 std::simd must pass the complete probe:\n${configure_log}")
    endif()
elseif(NOT configure_log MATCHES "CC Forge probe: SIMD=PARTIAL"
        OR NOT warnings MATCHES "std::simd native support is present but INCOMPLETE"
        OR NOT warnings MATCHES "FORGE_SIMD_FULL did not pass"
        OR NOT warnings MATCHES "Individual checks did not confirm .*std::simd::basic_mask"
        OR warnings MATCHES "std::simd::basic_vec")
    message(FATAL_ERROR "partial std::simd must warn and stand aside:\n${configure_log}")
endif()

if(configure_log MATCHES "std::simd backport enabled")
    message(FATAL_ERROR "${SIMD_CASE} std::simd configure injected the backport instead of standing aside:\n${configure_log}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${BINARY_DIR}" --target simd_consumer
    RESULT_VARIABLE build_result
    OUTPUT_VARIABLE build_output
    ERROR_VARIABLE build_error)

if(NOT build_result EQUAL 0)
    message(FATAL_ERROR "${SIMD_CASE} std::simd consumer build failed:\n${build_output}\n${build_error}")
endif()
