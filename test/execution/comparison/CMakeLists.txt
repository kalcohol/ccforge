# Standalone consumer for scripts/probe-execution-comparison.sh only.
cmake_minimum_required(VERSION 3.20)
project(ExecutionComparison LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Hash the actual include tree, including local edits. No Git installation is
# needed on the build machine, and the projects' own CMake files never run.
function(check_headers root revision expected)
    file(GLOB_RECURSE headers RELATIVE "${root}/include" "${root}/include/*")
    set(manifest "")
    foreach(header IN LISTS headers)
        file(SHA256 "${root}/include/${header}" digest)
        string(APPEND manifest "${digest}  ${header}\n")
    endforeach()
    string(SHA256 actual "${manifest}")
    if(NOT "${actual}" STREQUAL "${expected}")
        message(FATAL_ERROR "Header set in ${root}/include does not match ${revision}")
    endif()
endfunction()

check_headers("${STDEXEC_ROOT}"
    225947df8188fe48ebf04f5fd5084cf4bf76f7df
    553a8471729a0087d2159d442f910c07f8ef0d867ff254b041c079601b5b6f4d)
check_headers("${BEMAN_EXECUTION_ROOT}"
    9275270055b34aa9e319632128d89e8ea401858b
    e07ac93469f2b1ae4805f1be7840e7a202c2a87da63f24bef93f7a18ce900a83)

find_package(Threads REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/../../../forge.cmake")
get_target_property(has_backend forge::std_parallel_scheduler FORGE_HAS_STD_PARALLEL_SCHEDULER_DEFAULT)

function(comparison_target target impl)
    string(TOUPPER "${impl}" macro)
    target_compile_definitions(${target} PRIVATE REFERENCE_${macro})
    target_link_libraries(${target} PRIVATE Threads::Threads)
    if(impl STREQUAL "forge")
        target_link_libraries(${target} PRIVATE forge::std)
    elseif(impl STREQUAL "stdexec")
        target_include_directories(${target} PRIVATE "${STDEXEC_ROOT}/include")
    else()
        target_include_directories(${target} PRIVATE "${BEMAN_EXECUTION_ROOT}/include")
    endif()
endfunction()

foreach(impl IN ITEMS forge stdexec beman)
    add_executable(probe_${impl} behavior.cpp)
    comparison_target(probe_${impl} ${impl})

    # Keep the call forms and task environments independent. A policy
    # that cannot be bound in a closure may still work in a direct call.
    foreach(case IN ITEMS when_all bulk bulk_default bulk_direct bulk_default_direct)
        if(impl STREQUAL "forge" AND NOT case STREQUAL "when_all" AND NOT has_backend)
            continue()
        endif()
        set(target observe_${case}_${impl})
        add_executable(${target} EXCLUDE_FROM_ALL composition.cpp)
        comparison_target(${target} ${impl})
        if(case STREQUAL "when_all")
            continue()
        endif()
        target_compile_definitions(${target} PRIVATE OBSERVE_BULK)
        if(case MATCHES "_direct$")
            target_compile_definitions(${target} PRIVATE DIRECT_BULK)
        endif()
        if(case STREQUAL "bulk" OR case STREQUAL "bulk_direct")
            target_compile_definitions(${target} PRIVATE EXPLICIT_SCHEDULER)
        endif()
        if(impl STREQUAL "forge")
            target_link_libraries(${target} PRIVATE forge::std_parallel_scheduler)
        elseif(impl STREQUAL "stdexec")
            target_compile_definitions(${target} PRIVATE STDEXEC_PARALLEL_SCHEDULER_HEADER_ONLY)
        endif()
    endforeach()
endforeach()
