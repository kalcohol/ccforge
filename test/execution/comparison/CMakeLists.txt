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
foreach(impl IN ITEMS forge stdexec beman)
    add_executable(probe_${impl} behavior.cpp)
    string(TOUPPER "${impl}" macro)
    target_compile_definitions(probe_${impl} PRIVATE REFERENCE_${macro})
    target_link_libraries(probe_${impl} PRIVATE Threads::Threads)
endforeach()
target_link_libraries(probe_forge PRIVATE forge::std)
target_include_directories(probe_stdexec PRIVATE "${STDEXEC_ROOT}/include")
target_include_directories(probe_beman PRIVATE "${BEMAN_EXECUTION_ROOT}/include")
