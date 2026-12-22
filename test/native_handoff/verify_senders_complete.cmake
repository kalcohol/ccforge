foreach(required_var IN ITEMS SOURCE_DIR BINARY_DIR FORGE_ROOT_DIR)
    if(NOT DEFINED ${required_var} OR "${${required_var}}" STREQUAL "")
        message(FATAL_ERROR "${required_var} is required")
    endif()
endforeach()
if(NOT DEFINED CXX_STANDARD OR CXX_STANDARD STREQUAL "")
    set(CXX_STANDARD 23)
endif()
if(NOT DEFINED GENERATOR OR GENERATOR STREQUAL "")
    set(GENERATOR "Ninja")
endif()
if(NOT DEFINED SENDERS_CASE)
    set(SENDERS_CASE complete)
endif()
if(SENDERS_CASE MATCHES "^(complete|literal_wait|missing_wait)$")
    set(expected_probe COMPLETE)
elseif(SENDERS_CASE MATCHES "^(missing_scheduler_allocator|legacy_signatures|runtime_signatures|missing_fallback|missing_dependency)$")
    set(expected_probe PARTIAL)
else()
    message(FATAL_ERROR "Unknown senders fixture case: ${SENDERS_CASE}")
endif()

set(configure_args
    "${CMAKE_COMMAND}"
    -G "${GENERATOR}"
    -S "${SOURCE_DIR}"
    -B "${BINARY_DIR}"
    -DCMAKE_CXX_STANDARD=${CXX_STANDARD}
    -DFORGE_ROOT_DIR=${FORGE_ROOT_DIR})
if(DEFINED CXX_COMPILER AND NOT CXX_COMPILER STREQUAL "")
    list(APPEND configure_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()
if(DEFINED MAKE_PROGRAM AND NOT MAKE_PROGRAM STREQUAL "")
    list(APPEND configure_args "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()

# Exercise the cache with compiler diagnostics in the recognized language.
set(ENV{LC_ALL} C)
file(REMOVE_RECURSE "${BINARY_DIR}")
function(check_fixture fixture expected_wait)
    execute_process(
        COMMAND ${configure_args} -DSENDERS_CASE=${fixture}
        RESULT_VARIABLE configure_result
        OUTPUT_VARIABLE configure_output
        ERROR_VARIABLE configure_error)
    set(configure_log "${configure_output}\n${configure_error}")
    if(NOT configure_result EQUAL 0)
        message(FATAL_ERROR
            "${fixture} senders fixture configure failed:\n${configure_log}")
    endif()
    if(NOT configure_log MATCHES "CC Forge probe: SENDERS=${expected_probe}")
        message(FATAL_ERROR
            "${fixture} senders fixture was not classified ${expected_probe}:\n${configure_log}")
    endif()

    string(REGEX REPLACE "[ \t\r\n]+" " " warnings "${configure_error}")
    if(expected_probe STREQUAL "PARTIAL")
        if(NOT warnings MATCHES "FORGE_SENDERS_FULL did not pass")
            message(FATAL_ERROR "${fixture}: missing sender probe guidance")
        endif()
    elseif(warnings MATCHES "FORGE_SENDERS_FULL did not pass")
        message(FATAL_ERROR "${fixture}: unexpected partial sender warning")
    endif()
    if(fixture STREQUAL "missing_scheduler_allocator")
        if(NOT warnings MATCHES "Individual checks did not confirm std::get_scheduler_allocator, std::get_scheduler_allocator_t")
            message(FATAL_ERROR "${fixture}: expected only unconfirmed allocator checks")
        endif()
    elseif(warnings MATCHES "Individual checks did not confirm [^.]*std::get_scheduler_allocator")
        message(FATAL_ERROR "${fixture}: unexpected allocator warning")
    endif()

    if(expected_wait)
        if(NOT configure_output MATCHES "CC Forge probe: SENDERS_PLAIN_WAIT=${expected_wait}\n"
                OR NOT configure_output MATCHES "CC Forge probe: TASK_PLAIN_WAIT=UNKNOWN\n")
            message(FATAL_ERROR "${fixture}: unexpected wait observations:\n${configure_log}")
        endif()
        if(expected_wait STREQUAL "REJECTED")
            foreach(text IN ITEMS "CMake Warning" "SENDERS_PLAIN_WAIT=REJECTED"
                    "[exec.sync.wait]/4" "docs/backports/execution.md#wait-portability")
                string(FIND "${warnings}" "${text}" found)
                if(found EQUAL -1)
                    message(FATAL_ERROR "${fixture}: missing warning ${text}:\n${configure_log}")
                endif()
            endforeach()
        elseif(warnings MATCHES "PLAIN_WAIT=REJECTED")
            message(FATAL_ERROR "${fixture}: unexpected warning:\n${configure_log}")
        endif()
    endif()

    if(SENDERS_CASE STREQUAL "literal_wait")
        file(STRINGS "${BINARY_DIR}/CMakeCache.txt" fingerprint REGEX "^FORGE_BACKPORT_PROBE_FINGERPRINT:")
        if(NOT fingerprint OR (DEFINED initial_fingerprint AND NOT fingerprint STREQUAL initial_fingerprint))
            message(FATAL_ERROR "The literal wait control requires a stable outer fingerprint")
        endif()
        set(initial_fingerprint "${fingerprint}" PARENT_SCOPE)
        if(configure_output MATCHES "Cached literal wait rejection: (_FORGE_PROBE_DEPS_[a-f0-9]+)")
            set(rejection "${CMAKE_MATCH_1}" PARENT_SCOPE)
        endif()
        if(rejection AND fixture STREQUAL "literal_wait")
            if(configure_output MATCHES "Performing Test _forge_wait_plain")
                message(FATAL_ERROR "The unchanged wait probe retried a cached rejection")
            endif()
            message(STATUS "Reused the cached literal wait rejection")
            return()
        elseif(rejection)
            file(STRINGS "${BINARY_DIR}/CMakeCache.txt" accepted REGEX "^${rejection}:INTERNAL=accept:")
            if(NOT accepted)
                message(FATAL_ERROR "The updated wait did not replace the cached rejection")
            endif()
        elseif(configure_output MATCHES "Cached literal wait rejection:" AND
                NOT configure_output MATCHES "Performing Test _forge_wait_plain")
            message(FATAL_ERROR "Missing initial wait compile control")
        endif()
    endif()

    execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${BINARY_DIR}"
        RESULT_VARIABLE build_result
        OUTPUT_VARIABLE build_output
        ERROR_VARIABLE build_error)
    if(NOT build_result EQUAL 0)
        message(FATAL_ERROR
            "${fixture} senders fixture build failed:\n${build_output}\n${build_error}")
    endif()
    if(NOT CROSSCOMPILING)
        execute_process(
            COMMAND "${CMAKE_COMMAND}" --build "${BINARY_DIR}" --target run_senders_consumer
            RESULT_VARIABLE run_result OUTPUT_VARIABLE run_output ERROR_VARIABLE run_error)
        if(NOT run_result EQUAL 0)
            message(FATAL_ERROR
                "${fixture} senders fixture run failed:\n${run_output}\n${run_error}")
        endif()
    endif()
endfunction()

if(SENDERS_CASE STREQUAL "literal_wait")
    check_fixture(literal_wait REJECTED)
    if(rejection)
        check_fixture(literal_wait REJECTED)
    endif()
    check_fixture(complete ACCEPTED)
elseif(SENDERS_CASE STREQUAL "missing_wait")
    check_fixture(missing_wait UNKNOWN)
elseif(SENDERS_CASE STREQUAL "complete")
    check_fixture(complete ACCEPTED)
else()
    check_fixture("${SENDERS_CASE}" "")
endif()
