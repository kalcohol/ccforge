cmake_minimum_required(VERSION 3.20)

project(forge_task_family_handoff LANGUAGES CXX)

# Native handoff of the task cohort of <execution>, through the public
# wrapper. TASK_FIXTURE selects the simulated native headers. It is read anew
# on every configure, so one build tree can be taken from one fixture to
# another, which is how the probe fingerprint is exercised. TASK_ENTRY selects
# how Forge is consumed: include (forge.cmake) or subdirectory.
if(NOT DEFINED TASK_FIXTURE OR TASK_FIXTURE STREQUAL "")
    message(FATAL_ERROR "TASK_FIXTURE is required")
endif()
if(NOT DEFINED TASK_ENTRY OR TASK_ENTRY STREQUAL "")
    set(TASK_ENTRY include)
endif()
if(NOT DEFINED CMAKE_CXX_STANDARD)
    message(FATAL_ERROR "The fixture's language mode must be given")
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(fixture_include "${CMAKE_CURRENT_SOURCE_DIR}/include")
# A link option that an executable link accepts and an archiver rejects. It
# must be valid for the platform's linker: Apple's ld64 has no --as-needed.
if(APPLE)
    set(fixture_executable_link_option "-Wl,-dead_strip_dylibs")
else()
    set(fixture_executable_link_option "-Wl,--as-needed")
endif()
set(complete_core "${CMAKE_CURRENT_SOURCE_DIR}/../senders_complete_project/complete_include")
set(native_task "${fixture_include}/native_task" "${complete_core}")
set(fixture_roots)
set(fixture_definitions)
if(TASK_FIXTURE STREQUAL "none")
    # 1. The toolchain as it is: no native core, family or marker.
elseif(TASK_FIXTURE STREQUAL "no_coroutines")
    # The same toolchain with coroutine support disabled for both the probes
    # and the consumer. Keep the change local to this configure.
    string(APPEND CMAKE_CXX_FLAGS " -fno-coroutines")
elseif(TASK_FIXTURE STREQUAL "no_coroutines_release")
    # Only the Release flags disable coroutines. Neither setting is cached,
    # so the next fixture in the sequence returns to the caller's settings.
    set(CMAKE_BUILD_TYPE Release)
    string(APPEND CMAKE_CXX_FLAGS_RELEASE " -fno-coroutines")
elseif(TASK_FIXTURE STREQUAL "partial_core")
    # 2. One core declaration.
    set(fixture_roots "${fixture_include}/partial_core")
elseif(TASK_FIXTURE STREQUAL "partial_core_unlinked")
    # 2, link control. The declaration is in a header that does not link alone.
    set(fixture_roots "${fixture_include}/partial_core_unlinked")
elseif(TASK_FIXTURE STREQUAL "unlinked_core")
    # The complete core with an undefined member, on a toolchain whose
    # try-compiles build static libraries: declared, and not usable.
    set(fixture_roots "${complete_core}")
    set(fixture_definitions -DFORGE_TEST_CORE_UNDEFINED_RUNTIME)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
elseif(TASK_FIXTURE STREQUAL "complete_core")
    # 3. The complete synthetic core, and no task cohort.
    set(fixture_roots "${complete_core}")
elseif(TASK_FIXTURE MATCHES "^(task_macro|spi_name|spi_name_unlinked|parallel_macro|parallel_type|parallel_getter|name_[a-z_]+)$")
    # 4, 5 and the isolated markers: one macro or one declaration, with no
    # core.
    set(fixture_roots "${fixture_include}/${TASK_FIXTURE}")
    if(NOT IS_DIRECTORY "${fixture_roots}")
        message(FATAL_ERROR "unknown TASK_FIXTURE: ${TASK_FIXTURE}")
    endif()
elseif(TASK_FIXTURE STREQUAL "spi_name_link_option")
    # 5, with a link option that only an executable link accepts. The option
    # must be valid for the platform's linker: ld64 has no --as-needed.
    set(fixture_roots "${fixture_include}/spi_name")
    set(CMAKE_REQUIRED_LINK_OPTIONS "${fixture_executable_link_option}")
elseif(TASK_FIXTURE STREQUAL "spi_name_imported_target")
    # 5, with the vendor's header supplied by an imported target and not by
    # an include directory of the probes, and with an executable-only link
    # option beside it. The target is not a system include: the consumer
    # below sees it before the toolchain's own headers, and a probe must see
    # what the consumer sees. Zig searches system directories after its own
    # standard library.
    add_library(task_family_vendor INTERFACE IMPORTED)
    set_property(TARGET task_family_vendor PROPERTY
        INTERFACE_INCLUDE_DIRECTORIES "${fixture_include}/spi_name")
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.25)
        set_property(TARGET task_family_vendor PROPERTY SYSTEM FALSE)
    else()
        set_property(TARGET task_family_vendor PROPERTY IMPORTED_NO_SYSTEM TRUE)
    endif()
    set(fixture_vendor_target task_family_vendor)
    set(CMAKE_REQUIRED_LIBRARIES task_family_vendor)
    set(CMAKE_REQUIRED_LINK_OPTIONS "${fixture_executable_link_option}")
elseif(TASK_FIXTURE MATCHES "^(partial_core|task_macro|spi_name)_host_macros$")
    # 2, 4 and 5 on a host whose own <version> publishes the sender and task
    # feature macros.
    string(REGEX REPLACE "_host_macros$" "" fixture_base "${TASK_FIXTURE}")
    set(fixture_roots "${fixture_include}/${fixture_base}" "${fixture_include}/host_macros")
elseif(TASK_FIXTURE MATCHES "^inplace_(updated|old)_task$")
    # 7, changed in place: the same paths and the same probe inputs, and a
    # private header of the simulated library that differs.
    set(inplace_root "${CMAKE_CURRENT_BINARY_DIR}/inplace_library")
    if(TASK_FIXTURE STREQUAL "inplace_old_task")
        set(inplace_ladder "#define FORGE_TEST_TASK_OLD_LADDER 1\n")
    else()
        set(inplace_ladder "// The current start ladder.\n")
    endif()
    file(WRITE "${inplace_root}/forge_test_task_ladder.h" "${inplace_ladder}")
    set(fixture_roots "${inplace_root}" ${native_task})
elseif(TASK_FIXTURE STREQUAL "threaded_task")
    # The updated task, usable only with the thread library's usage
    # requirements, which forge::std supplies to every consumer.
    set(fixture_roots ${native_task})
    set(fixture_wants_threads TRUE)
elseif(TASK_FIXTURE STREQUAL "old_task")
    # 7. The complete core with a task that has the earlier start ladder.
    set(fixture_roots ${native_task})
    set(fixture_definitions -DFORGE_TEST_TASK_OLD_LADDER)
elseif(TASK_FIXTURE MATCHES "^(missing|literal)_task_wait$")
    set(fixture_roots ${native_task})
    string(TOUPPER "FORGE_TEST_${TASK_FIXTURE}" wait_case)
    set(fixture_definitions -D${wait_case})
elseif(TASK_FIXTURE STREQUAL "updated_task")
    # 7, control. The same task with the current start ladder.
    set(fixture_roots ${native_task})
elseif(TASK_FIXTURE STREQUAL "unsigned_task")
    # The updated task without completion signatures.
    set(fixture_roots ${native_task})
    set(fixture_definitions -DFORGE_TEST_TASK_NO_SIGNATURES)
elseif(TASK_FIXTURE MATCHES "^(always_stopped|never_stopped|unlinked_schedule)$")
    set(fixture_roots ${native_task})
    string(TOUPPER "${TASK_FIXTURE}" schedule_case)
    set(fixture_definitions -DFORGE_TEST_TASK_${schedule_case})
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
elseif(TASK_FIXTURE STREQUAL "unlinked_task")
    # The updated task with an undefined constructor, on a toolchain whose
    # try-compiles build static libraries.
    set(fixture_roots ${native_task})
    set(fixture_definitions -DFORGE_TEST_TASK_UNDEFINED_RUNTIME)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
elseif(TASK_FIXTURE STREQUAL "forge_as_native")
    # A control for the complete-task probes themselves: Forge's own headers,
    # presented as the native library, satisfy them. The two feature macros
    # are supplied here because Forge publishes neither.
    set(fixture_roots "${FORGE_ROOT_DIR}/backport")
    set(fixture_definitions
        -DFORGE_FORCE_SENDERS_BACKPORT=1 -D__cpp_lib_senders=202506L -D__cpp_lib_task=202506L)
else()
    message(FATAL_ERROR "unknown TASK_FIXTURE: ${TASK_FIXTURE}")
endif()
if(fixture_wants_threads)
    # A stand-in for a platform whose thread library carries a usage
    # requirement. FindThreads keeps a Threads::Threads that already exists,
    # so this is the target forge::std links, and its definition is what the
    # simulated library tests for.
    add_library(Threads::Threads INTERFACE IMPORTED)
    set_property(TARGET Threads::Threads PROPERTY
        INTERFACE_COMPILE_DEFINITIONS FORGE_TEST_THREAD_USAGE=1)
    set(fixture_definitions -DFORGE_TEST_TASK_NEEDS_THREADS)
endif()
set(CMAKE_REQUIRED_INCLUDES ${fixture_roots})
set(CMAKE_REQUIRED_DEFINITIONS ${fixture_definitions})

set(FORGE_ENABLE_EXTENSIONS OFF CACHE BOOL "" FORCE)
if(TASK_ENTRY STREQUAL "subdirectory")
    add_subdirectory("${FORGE_ROOT_DIR}" forge-source)
    if(DEFINED FORGE_HAS_STD_TASK)
        message(FATAL_ERROR "This control expects add_subdirectory to keep Forge's variables")
    endif()
elseif(TASK_ENTRY STREQUAL "include")
    include("${FORGE_ROOT_DIR}/forge.cmake")
else()
    message(FATAL_ERROR "unknown TASK_ENTRY: ${TASK_ENTRY}")
endif()
unset(CMAKE_TRY_COMPILE_TARGET_TYPE)

if(TASK_FIXTURE STREQUAL "forge_as_native")
    # The probe's allocator-only scheduler under the repository's scheduler
    # parity check, on Forge's own core.
    include(CheckCXXSourceCompiles)
    include("${FORGE_ROOT_DIR}/test/TestOwner.cmake")
    unset(task_family_scheduler_agrees CACHE)
    set(CMAKE_REQUIRED_QUIET ON)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    _forge_check_native_cxx_source_compiles("
        #include <execution>
        #include <cstddef>
        #include <memory>
        #include <utility>
        namespace ex = std::execution;
        #include \"${FORGE_ROOT_DIR}/cmake/probes/ForgeProbeAllocatorOnlyScheduler.hpp\"
        #include \"${FORGE_ROOT_DIR}/test/execution/scheduler_fixture.hpp\"
        constexpr bool agrees() {
            const allocator_only_scheduler made(std::allocator<std::byte>{});
            return scheduler_fixture::agrees_with_schedule(made) &&
                   scheduler_fixture::agrees_with_schedule(made, ex::env<>{});
        }
        static_assert(agrees());
        int main() { return 0; }
    " task_family_scheduler_agrees)
    unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
    unset(CMAKE_REQUIRED_QUIET)
    if(task_family_scheduler_agrees)
        message(STATUS "task-family scheduler parity: agrees")
    else()
        message(STATUS "task-family scheduler parity: DISAGREES")
    endif()
    unset(task_family_scheduler_agrees CACHE)
endif()

# The task decisions as a consumer in any directory reads them.
get_target_property(std_task forge::std FORGE_HAS_STD_TASK)
get_target_property(native_task_selected forge::std FORGE_HAS_NATIVE_TASK)
message(STATUS "task-family selection: std_task=${std_task} native_task=${native_task_selected}")

# Fixture 1 stands for a toolchain without native execution declarations in
# this language mode. Whether this toolchain is one is decided here, at the
# fixture's own standard.
if(TASK_FIXTURE STREQUAL "none")
    get_target_property(std_definitions forge_std INTERFACE_COMPILE_DEFINITIONS)
    if("FORGE_HAS_NATIVE_SENDERS=1" IN_LIST std_definitions)
        message(STATUS "task-family: not applicable, the toolchain has native execution declarations in C++${CMAKE_CXX_STANDARD}")
        add_custom_target(task_family_consumer)
        add_custom_target(run_task_family_consumer)
        return()
    endif()
endif()

# This includes non-users and no-coroutine builds. The native-header control
# deliberately treats Forge's headers as the vendor's, so it too stands aside.
get_target_property(has_default forge::std_parallel_scheduler FORGE_HAS_STD_PARALLEL_SCHEDULER_DEFAULT)
if(TASK_FIXTURE MATCHES "^(none|no_coroutines(_release)?)$")
    if(NOT has_default)
        message(FATAL_ERROR "The injected fixture with working threads needs the default target")
    endif()
elseif(NOT has_default STREQUAL "FALSE")
    message(FATAL_ERROR "Stand-aside unexpectedly offers a default parallel scheduler")
endif()

# Everything forge::std makes a consumer link, transitively. A default
# parallel scheduler provider would show here. Threads::Threads is the one
# permitted dependency, with whatever the platform makes it carry.
set(link_closure)
set(link_pending forge::std)
while(link_pending)
    list(POP_FRONT link_pending link_item)
    if(link_item IN_LIST link_closure)
        continue()
    endif()
    list(APPEND link_closure "${link_item}")
    if(TARGET ${link_item} AND NOT link_item STREQUAL "Threads::Threads")
        get_target_property(link_next ${link_item} INTERFACE_LINK_LIBRARIES)
        if(link_next)
            list(APPEND link_pending ${link_next})
        endif()
    endif()
endwhile()
list(SORT link_closure)
list(JOIN link_closure " " link_closure)
message(STATUS "task-family link closure: ${link_closure}")

# What a translation unit that includes <execution> through the standard
# owner sees. The helper rebuilds the include order from Forge's decision, so
# these lines describe names and macros. The consumer below is the evidence
# for what the target itself propagates.
if(TASK_ENTRY STREQUAL "include")
    include(CheckCXXSourceCompiles)
    include("${FORGE_ROOT_DIR}/test/TestOwner.cmake")
    set(surface_summary "")
    function(task_family_compile source result)
        unset(task_family_seen CACHE)
        if(TASK_FIXTURE STREQUAL "no_coroutines_release")
            set(CMAKE_TRY_COMPILE_CONFIGURATION "${CMAKE_BUILD_TYPE}")
        endif()
        # Static-library observers take no link option. The libraries stay,
        # for the usage requirements of the targets among them.
        set(CMAKE_REQUIRED_LINK_OPTIONS "")
        _forge_check_std_cxx_source_compiles("
            #include <execution>
            ${source}
            int main() { return 0; }
        " task_family_seen)
        if(task_family_seen)
            set(${result} 1 PARENT_SCOPE)
        else()
            set(${result} 0 PARENT_SCOPE)
        endif()
        unset(task_family_seen CACHE)
    endfunction()
    set(CMAKE_REQUIRED_QUIET ON)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

    # Keep the expectations in the driver independent. Here a joint compile
    # can prove several positives (and explicit macro absences), never the
    # absence of a declaration. On failure measure each predicate separately.
    set(check_injected "defined(FORGE_EXECUTION_BACKPORT_ACTIVE)")
    set(check_macro_task "defined(__cpp_lib_task)")
    set(check_macro_task_202506 "defined(__cpp_lib_task) && __cpp_lib_task == 202506L")
    set(check_macro_parallel_scheduler "defined(__cpp_lib_parallel_scheduler)")
    set(check_macro_forge_task "defined(FORGE_HAS_STD_TASK)")
    set(check_macro_senders "defined(__cpp_lib_senders)")
    set(check_macro_senders_202506 "defined(__cpp_lib_senders) && __cpp_lib_senders == 202506L")
    set(labels injected just task task_scheduler with_error receiver_proxy parallel_scheduler
        get_parallel_scheduler macro_task macro_task_202506 macro_parallel_scheduler
        macro_forge_task macro_senders macro_senders_202506)
    set(separate ${labels})
    set(absent "")
    if(TASK_FIXTURE MATCHES "^(none|no_coroutines(_release)?)$")
        set(separate "")
        set(absent macro_task macro_task_202506 macro_parallel_scheduler macro_senders macro_senders_202506)
        if(NOT TASK_FIXTURE STREQUAL "none")
            set(separate task with_error)
            list(APPEND absent macro_forge_task)
        endif()
    endif()

    set(group "")
    foreach(label IN LISTS labels)
        if(label STREQUAL "injected" OR label MATCHES "^macro_")
            set(source_${label} "#if !(${check_${label}})\n#error\n#endif")
        elseif(label STREQUAL "receiver_proxy")
            set(source_${label} "using std::execution::parallel_scheduler_replacement::receiver_proxy;")
        else()
            set(source_${label} "using std::execution::${label};")
        endif()
        if(label IN_LIST absent)
            string(APPEND group "#if ${check_${label}}\n#error\n#endif\n")
        elseif(NOT label IN_LIST separate)
            string(APPEND group "${source_${label}}\n")
        endif()
    endforeach()
    set(group_ok FALSE)
    if(group)
        task_family_compile("${group}" group_ok)
    endif()
    foreach(label IN LISTS labels)
        if(NOT group_ok OR label IN_LIST separate)
            task_family_compile("${source_${label}}" value)
        elseif(label IN_LIST absent)
            set(value 0)
        else()
            set(value 1)
        endif()
        string(APPEND surface_summary " ${label}=${value}")
    endforeach()
    unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
    unset(CMAKE_REQUIRED_QUIET)
    message(STATUS "task-family surface:${surface_summary}")
endif()

set(fixture_sources main.cpp)
if(TASK_FIXTURE STREQUAL "forge_as_native")
    set(fixture_sources task_runtime.cpp)
elseif(native_task_selected)
    list(APPEND fixture_sources task_runtime.cpp)
endif()

# The consumer takes the wrapper from forge::std alone. The simulated native
# roots come from a second interface target linked after it, so they follow
# the directories forge::std supplies and precede the toolchain's own.
add_executable(task_family_consumer ${fixture_sources})
if(native_task_selected)
    target_compile_definitions(task_family_consumer PRIVATE TASK_FIXTURE_RUNTIME_MAIN=1)
endif()
set_property(TARGET task_family_consumer PROPERTY NO_SYSTEM_FROM_IMPORTED ON)
add_library(task_family_native_roots INTERFACE)
if(fixture_roots)
    target_include_directories(task_family_native_roots INTERFACE ${fixture_roots})
endif()
target_compile_options(task_family_consumer PRIVATE ${fixture_definitions})
string(TOUPPER "${TASK_FIXTURE}" fixture_upper)
target_compile_definitions(task_family_consumer PRIVATE TASK_FIXTURE_${fixture_upper}=1)
target_link_libraries(task_family_consumer PRIVATE forge::std task_family_native_roots ${fixture_vendor_target})
add_custom_target(run_task_family_consumer COMMAND task_family_consumer)

if(TASK_FIXTURE STREQUAL "none")
    # No default parallel scheduler provider reaches a consumer through
    # forge::std, by whatever property of the target: a program that uses the
    # getter does not link. Two controls say that this is the
    # reason. The reference compiles, and the same program links once the
    # application defines the query.
    add_library(task_family_provider_reference OBJECT EXCLUDE_FROM_ALL provider_reference.cpp)
    target_link_libraries(task_family_provider_reference PRIVATE forge::std)
    add_executable(task_family_provider_supplied EXCLUDE_FROM_ALL provider_reference.cpp provider_definition.cpp)
    target_link_libraries(task_family_provider_supplied PRIVATE forge::std)
    add_executable(task_family_provider_absent EXCLUDE_FROM_ALL provider_reference.cpp)
    target_link_libraries(task_family_provider_absent PRIVATE forge::std)
endif()
