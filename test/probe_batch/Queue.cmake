# These workers replay the native test configuration without importing
# arbitrary targets or a toolchain file.
if(NOT CMAKE_HOST_SYSTEM_NAME MATCHES "^(Linux|Darwin)$" OR NOT CMAKE_GENERATOR STREQUAL "Ninja"
        OR NOT CMAKE_BUILD_TYPE STREQUAL "Debug" OR CMAKE_TOOLCHAIN_FILE
        OR CMAKE_CROSSCOMPILING OR CMAKE_SYSROOT OR CMAKE_CXX_COMPILER_LAUNCHER)
    message(FATAL_ERROR "Parallel test probes require native Linux or macOS Ninja Debug without a toolchain or launcher")
endif()

set(_forge_worker_platform)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang" OR CMAKE_CXX_COMPILER_TARGET
            OR (CMAKE_OSX_ARCHITECTURES AND NOT CMAKE_OSX_ARCHITECTURES STREQUAL CMAKE_HOST_SYSTEM_PROCESSOR))
        message(FATAL_ERROR "Parallel macOS probes require AppleClang and a single native architecture")
    endif()
    # Configure the worker's compiler for the same SDK before project().
    foreach(_key IN ITEMS CMAKE_OSX_ARCHITECTURES CMAKE_OSX_DEPLOYMENT_TARGET CMAKE_OSX_SYSROOT)
        if(DEFINED ${_key})
            list(APPEND _forge_worker_platform "-D${_key}=${${_key}}")
        endif()
    endforeach()
endif()

# Execution selects individual files. Other suites opt in through their
# terminal assertion helpers. Each directory owns and drains its own queue.
set(_forge_independent_sources
    test_execution_accept_boundary_probes.cpp
    test_execution_accept_continues_on_multi_value.cpp
    test_execution_bulk_d1_constraints.cpp
    test_execution_bulk_policy_pipe.cpp
    test_execution_completion_site_demands.cpp
    test_execution_connect_requirements.cpp
    test_execution_parallel_scheduler.cpp
    test_execution_proxy_callback_compatibility.cpp
    test_execution_proxy_query_mandate.cpp
    test_execution_reject_adaptor_constraints.cpp
    test_execution_reject_awaitable.cpp
    test_execution_reject_empty_when_all.cpp
    test_execution_reject_mismatched_upon_error.cpp
    test_execution_reject_movable_operation_state.cpp
    test_execution_reject_move_only_lvalue_sender.cpp
    test_execution_reject_query_mandates.cpp
    test_execution_reject_removed_names.cpp
    test_execution_reject_spawn_error_sender.cpp
    test_execution_reject_stopped_optional_dependent_connect.cpp
    test_execution_reject_stopped_optional_dependent_const_connect.cpp
    test_execution_reject_stopped_optional_dependent_signatures.cpp
    test_execution_reject_stopped_optional_empty_value.cpp
    test_execution_reject_stopped_optional_multi_value.cpp
    test_execution_reject_stopped_optional_no_value.cpp
    test_execution_reject_throwing_error_receiver.cpp
    test_execution_reject_throwing_receiver.cpp
    test_execution_reject_throwing_stopped_receiver.cpp
    test_execution_stopped_optional_constraints.cpp
    test_execution_sync_wait_mandates.cpp
    test_execution_task_allocation_mandate.cpp
    test_execution_task_configuration.cpp
    test_execution_task_environment_rejections.cpp
    test_execution_task_rejections.cpp
    test_execution_task_scheduler_bulk_error.cpp
    test_execution_task_scheduler_mandate.cpp
    test_execution_task_scheduler_transform.cpp
    test_execution_task_stop_rejections.cpp)

# FindThreads can prove that libc supplies pthreads and create an empty
# interface target. Only that case needs no worker-side target or link flags.
# Keep nontrivial thread requirements, TBB and other libraries in the parent.
function(_forge_check_empty_threads out)
    set(${out} OFF PARENT_SCOPE)
    if(NOT CMAKE_HAVE_LIBC_PTHREAD OR NOT "${CMAKE_THREAD_LIBS_INIT}" STREQUAL ""
            OR NOT TARGET Threads::Threads)
        return()
    endif()
    get_target_property(_type Threads::Threads TYPE)
    get_target_property(_imported Threads::Threads IMPORTED)
    if(NOT _imported OR NOT _type STREQUAL "INTERFACE_LIBRARY")
        return()
    endif()
    foreach(_property IN ITEMS ALIASED_TARGET INTERFACE_COMPILE_DEFINITIONS
            INTERFACE_COMPILE_FEATURES INTERFACE_COMPILE_OPTIONS INTERFACE_INCLUDE_DIRECTORIES
            INTERFACE_SYSTEM_INCLUDE_DIRECTORIES INTERFACE_LINK_DIRECTORIES INTERFACE_LINK_OPTIONS
            INTERFACE_LINK_LIBRARIES INTERFACE_LINK_LIBRARIES_DIRECT INTERFACE_LINK_LIBRARIES_DIRECT_EXCLUDE
            INTERFACE_LINK_DEPENDS INTERFACE_POSITION_INDEPENDENT_CODE INTERFACE_PRECOMPILE_HEADERS
            INTERFACE_SOURCES)
        get_property(_set TARGET Threads::Threads PROPERTY ${_property} SET)
        if(_set)
            return()
        endif()
    endforeach()
    set(${out} ON PARENT_SCOPE)
endfunction()

set(_forge_batch_dir "${CMAKE_CURRENT_BINARY_DIR}/probe-batch")
file(REMOVE_RECURSE "${_forge_batch_dir}")
set_property(DIRECTORY PROPERTY FORGE_BATCH_SIZE 0)

function(_forge_queue_probe name source_file expected failure_message)
    get_property(_count DIRECTORY PROPERTY FORGE_BATCH_SIZE)
    math(EXPR _slot "${_count} % ${FORGE_TEST_PROBE_JOBS}")
    math(EXPR _count "${_count} + 1")
    set_property(DIRECTORY PROPERTY FORGE_BATCH_SIZE "${_count}")
    set(_dir "${_forge_batch_dir}/${_slot}")
    set(_input "${_dir}/inputs/${name}")
    get_property(_seen DIRECTORY PROPERTY "FORGE_BATCH_EXPECT_${name}" SET)
    if(_seen)
        message(FATAL_ERROR "Duplicate test probe ${name}")
    endif()
    unset(${name} CACHE)
    file(MAKE_DIRECTORY "${_input}")
    file(APPEND "${_dir}/jobs" "${name}\n")
    # Keep flags as data, including spaces, semicolons and generator quotes.
    _forge_write_probe_owner("${_input}" ${ARGN})
    foreach(_key IN ITEMS source_file CMAKE_TRY_COMPILE_TARGET_TYPE CMAKE_TRY_COMPILE_CONFIGURATION
            CMAKE_CXX_STANDARD CMAKE_CXX_STANDARD_REQUIRED CMAKE_CXX_EXTENSIONS
            CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_POSITION_INDEPENDENT_CODE
            CMAKE_EXE_LINKER_FLAGS CMAKE_EXE_LINKER_FLAGS_DEBUG CMAKE_REQUIRED_FLAGS
            CMAKE_REQUIRED_DEFINITIONS CMAKE_REQUIRED_INCLUDES CMAKE_REQUIRED_LINK_OPTIONS)
        if(DEFINED ${_key})
            file(WRITE "${_input}/${_key}" "${${_key}}")
        endif()
    endforeach()
    set_property(DIRECTORY PROPERTY "FORGE_BATCH_EXPECT_${name}" "${expected}")
    set_property(DIRECTORY PROPERTY "FORGE_BATCH_MESSAGE_${name}" "${failure_message}")
endfunction()

function(_forge_finish_probes)
    get_property(_count DIRECTORY PROPERTY FORGE_BATCH_SIZE)
    if(NOT _count)
        return()
    endif()
    set(_workers "${FORGE_TEST_PROBE_JOBS}")
    if(_count LESS _workers)
        set(_workers "${_count}")
    endif()
    message(STATUS "Checking ${_count} independent compile probes in ${_workers} workers")
    math(EXPR _last "${_workers} - 1")
    # execute_process starts all COMMANDs concurrently but connects their
    # streams as a pipeline. Detach each worker from its neighbours so that
    # an early exit cannot interrupt another worker's diagnostic output.
    set(_commands)
    foreach(_slot RANGE ${_last})
        list(APPEND _commands COMMAND /bin/sh -c [=[exec "$@" </dev/null >&2]=] worker
            "${CMAKE_COMMAND}" --log-level=WARNING
            -S "${CMAKE_CURRENT_FUNCTION_LIST_DIR}" -B "${_forge_batch_dir}/${_slot}" -G Ninja
            "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}" -DCMAKE_BUILD_TYPE=Debug
            ${_forge_worker_platform})
    endforeach()
    execute_process(${_commands} RESULTS_VARIABLE _results ERROR_VARIABLE _diagnostics)
    list(LENGTH _results _finished)
    if(NOT _finished EQUAL _workers OR NOT _results MATCHES "^0(;0)*$")
        message(FATAL_ERROR "Compile probe workers failed (${_results})\n${_diagnostics}")
    endif()
    foreach(_slot RANGE ${_last})
        set(_dir "${_forge_batch_dir}/${_slot}")
        file(STRINGS "${_dir}/jobs" _names)
        foreach(_name IN LISTS _names)
            file(READ "${_dir}/results/${_name}" _answer)
            set(${_name} "${_answer}" CACHE INTERNAL "Test ${_name}")
            get_property(_expected DIRECTORY PROPERTY "FORGE_BATCH_EXPECT_${_name}")
            get_property(_message DIRECTORY PROPERTY "FORGE_BATCH_MESSAGE_${_name}")
            _forge_expect_probe_result("${_name}" "${_expected}" "${_message}")
        endforeach()
    endforeach()
endfunction()

cmake_language(DEFER CALL _forge_finish_probes)
