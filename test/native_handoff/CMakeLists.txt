# Native handoff: all std-injecting wrappers in one TU. Guards against
# ODR/redefinition regressions when a toolchain ships (partial) native support
# and Forge is expected to stand aside.
forge_add_runtime_test(native_handoff_test native_handoff_test.cpp NativeHandoff OWNER STD)

# Only independent nested projects with private build and install paths get
# forge_fixture_parallel. The NativeHandoff executable stays in the serial suite.

# Synthetic policy/mechanics controls, not claims about native Hive quality.
# Preserve the parent's standard library, sanitizer and platform selection in
# nested configures. An initial cache avoids shell/list splitting of flags.
set(_hive_parent_cache "")
set(_hive_parent_variables
    CMAKE_BUILD_TYPE CMAKE_CXX_COMPILER_TARGET CMAKE_CXX_COMPILER_EXTERNAL_TOOLCHAIN
    CMAKE_CXX_COMPILER_LAUNCHER CMAKE_CXX_LINKER_LAUNCHER
    CMAKE_SYSROOT CMAKE_SYSROOT_COMPILE CMAKE_SYSROOT_LINK CMAKE_TOOLCHAIN_FILE
    CMAKE_OSX_SYSROOT CMAKE_OSX_ARCHITECTURES CMAKE_OSX_DEPLOYMENT_TARGET
    CMAKE_MSVC_RUNTIME_LIBRARY CMAKE_CXX_STANDARD_LIBRARIES)
foreach(_hive_flag_base CMAKE_CXX_FLAGS CMAKE_EXE_LINKER_FLAGS CMAKE_STATIC_LINKER_FLAGS)
    list(APPEND _hive_parent_variables ${_hive_flag_base})
    foreach(_hive_config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL ${CMAKE_CONFIGURATION_TYPES})
        string(TOUPPER "${_hive_config}" _hive_config)
        list(APPEND _hive_parent_variables ${_hive_flag_base}_${_hive_config})
    endforeach()
endforeach()
list(REMOVE_DUPLICATES _hive_parent_variables)
foreach(_hive_variable IN LISTS _hive_parent_variables)
    if(DEFINED ${_hive_variable})
        string(APPEND _hive_parent_cache
            "set(${_hive_variable} [==[${${_hive_variable}}]==] CACHE STRING \"Hive parent setting\" FORCE)\n")
    endif()
endforeach()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/hive_parent_$<CONFIG>.cmake"
    CONTENT "${_hive_parent_cache}")

# Each scheduler suite reconfigures a private build tree per language mode.
function(_forge_add_parallel_handoff)
    set(_parallel_standards 23)
    if("cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
        list(APPEND _parallel_standards 26)
    endif()
    foreach(_standard IN LISTS _parallel_standards)
        foreach(_suite IN LISTS ARGN)
            set(_name native_handoff_parallel_${_suite}_cxx${_standard})
            add_test(NAME ${_name}
                COMMAND ${CMAKE_COMMAND}
                    -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/parallel_project
                    -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/parallel_${_suite}_${_standard}
                    -DFORGE_ROOT_DIR=${CMAKE_SOURCE_DIR}
                    -DSUITE=${_suite}
                    -DCXX_STANDARD=${_standard}
                    -DCROSSCOMPILING=${CMAKE_CROSSCOMPILING}
                    "-DPARENT_CACHE=${CMAKE_CURRENT_BINARY_DIR}/hive_parent_$<CONFIG>.cmake"
                    "-DTEST_CONFIG=$<CONFIG>"
                    "-DGENERATOR=${CMAKE_GENERATOR}"
                    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
                    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
                    "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/verify_parallel.cmake)
            set_tests_properties(${_name} PROPERTIES
                LABELS forge_fixture_parallel TIMEOUT 900
                SKIP_REGULAR_EXPRESSION "parallel-handoff: skipped")
        endforeach()
    endforeach()
endfunction()

# Register the two longest sequences first for a cold parallel run. Leave
# COST unset so CTest can learn from actual runs in a reused build tree.
_forge_add_parallel_handoff(native cohort)

foreach(hive_case none macro_old macro_current limits template pmr complete broken_body force warm)
    add_test(NAME native_handoff_hive_${hive_case}
        COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/hive_project
            -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/hive_${hive_case}
            -DFORGE_ROOT_DIR=${CMAKE_SOURCE_DIR}
            -DHIVE_CASE_NAME=${hive_case}
            -DCXX_STANDARD=${CMAKE_CXX_STANDARD}
            "-DPARENT_CACHE=${CMAKE_CURRENT_BINARY_DIR}/hive_parent_$<CONFIG>.cmake"
            "-DTEST_CONFIG=$<CONFIG>"
            "-DGENERATOR=${CMAKE_GENERATOR}"
            "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
            "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
            "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/hive_verify.cmake)
    set_tests_properties(native_handoff_hive_${hive_case} PROPERTIES
        LABELS forge_fixture_parallel
        TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
endforeach()

foreach(simd_case IN ITEMS partial cpp26)
    add_test(
        NAME native_handoff_${simd_case}_simd_configure
        COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/simd_project
            -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/${simd_case}_simd_project
            -DFORGE_ROOT_DIR=${CMAKE_SOURCE_DIR}
            -DSIMD_CASE=${simd_case}
            -DCXX_STANDARD=${CMAKE_CXX_STANDARD}
            "-DPARENT_CACHE=${CMAKE_CURRENT_BINARY_DIR}/hive_parent_$<CONFIG>.cmake"
            "-DGENERATOR=${CMAKE_GENERATOR}"
            "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
            "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/verify_simd.cmake)
    set_tests_properties(native_handoff_${simd_case}_simd_configure PROPERTIES
        LABELS forge_fixture_parallel
        TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
endforeach()

if(NOT MSVC)
    foreach(senders_case IN ITEMS complete literal_wait missing_wait missing_scheduler_allocator
            legacy_signatures runtime_signatures missing_fallback missing_dependency)
        add_test(
            NAME native_handoff_senders_${senders_case}_configure
            COMMAND ${CMAKE_COMMAND}
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/senders_complete_project
                -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/senders_${senders_case}_project
                -DFORGE_ROOT_DIR=${CMAKE_SOURCE_DIR}
                -DSENDERS_CASE=${senders_case}
                -DCROSSCOMPILING=${CMAKE_CROSSCOMPILING}
                -DCXX_STANDARD=${CMAKE_CXX_STANDARD}
                "-DGENERATOR=${CMAKE_GENERATOR}"
                "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
                "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/verify_senders_complete.cmake)
        set_tests_properties(native_handoff_senders_${senders_case}_configure PROPERTIES
            LABELS forge_fixture_parallel
            TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
    endforeach()

    set(probe_surface_cases
        "sampled|macro"
        "sampled|factory"
        "sampled|set_value"
        "independent_roots|set_error"
        "independent_roots|set_stopped"
        "independent_roots|connect"
        "independent_roots|start"
        "independent_roots|get_env"
        "independent_roots|get_completion_signatures"
        "independent_roots|dependent_sender"
        "independent_roots|dependent_sender_error"
        "independent_roots|get_scheduler_allocator"
        "independent_roots|get_scheduler_allocator_type"
        "independent_roots|get_scheduler_allocator_object"
        "independent_roots|await_adaptor"
        "independent_roots|as_awaitable"
        "independent_roots|schedule_from"
        "independent_roots|transform_sender"
        "independent_roots|apply_sender"
        "independent_roots|sender_marker"
        "independent_roots|scheduler_marker"
        "independent_roots|receiver_marker"
        "independent_roots|operation_state_marker")
    foreach(probe_surface_case IN LISTS probe_surface_cases)
        string(REPLACE "|" ";" probe_surface_parts "${probe_surface_case}")
        list(GET probe_surface_parts 0 surface_case)
        list(GET probe_surface_parts 1 execution_case)
        add_test(
            NAME native_handoff_probe_surface_${surface_case}_${execution_case}
            COMMAND ${CMAKE_COMMAND}
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/probe_surface_project
                -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/probe_surface_${surface_case}_${execution_case}
                -DFORGE_ROOT_DIR=${CMAKE_SOURCE_DIR}
                -DSURFACE_CASE=${surface_case}
                -DEXECUTION_CASE=${execution_case}
                -DCXX_STANDARD=${CMAKE_CXX_STANDARD}
                "-DGENERATOR=${CMAKE_GENERATOR}"
                "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
                "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/verify_probe_surface.cmake)
        set_tests_properties(
            native_handoff_probe_surface_${surface_case}_${execution_case}
            PROPERTIES
            LABELS forge_fixture_parallel
            TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
    endforeach()

    set(standalone_surface_cases no_shadow_root no_shadow_root_no_mdspan)
    if(FORGE_OPTIONAL_REF_FULL OR FORGE_HAS_OPTIONAL_REF_BACKPORT)
        list(APPEND standalone_surface_cases missing_from_range)
    endif()
    if(FORGE_HAS_FUNCTION_REF_BACKPORT AND NOT FORGE_CONSTANT_WRAPPER_PARTIAL)
        list(APPEND standalone_surface_cases legacy_constant_wrapper)
    endif()
    foreach(surface_case IN LISTS standalone_surface_cases)
        add_test(
            NAME native_handoff_probe_surface_${surface_case}
            COMMAND ${CMAKE_COMMAND}
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/probe_surface_project
                -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/probe_surface_${surface_case}
                -DFORGE_ROOT_DIR=${CMAKE_SOURCE_DIR}
                -DSURFACE_CASE=${surface_case}
                -DEXECUTION_CASE=set_error
                -DCXX_STANDARD=${CMAKE_CXX_STANDARD}
                "-DPARENT_CACHE=${CMAKE_CURRENT_BINARY_DIR}/hive_parent_$<CONFIG>.cmake"
                "-DTEST_CONFIG=$<CONFIG>"
                "-DGENERATOR=${CMAKE_GENERATOR}"
                "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
                "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
                "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/verify_probe_surface.cmake)
        set_tests_properties(native_handoff_probe_surface_${surface_case} PROPERTIES
            LABELS forge_fixture_parallel
            TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
    endforeach()

    if(FORGE_BASE_MDSPAN_AVAILABLE)
        add_test(
            NAME native_handoff_probe_surface_linalg_empty_namespace
            COMMAND ${CMAKE_COMMAND}
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/probe_surface_project
                -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/probe_surface_linalg_empty_namespace
                -DFORGE_ROOT_DIR=${CMAKE_SOURCE_DIR}
                -DSURFACE_CASE=linalg_empty_namespace
                -DCXX_STANDARD=${CMAKE_CXX_STANDARD}
                "-DPARENT_CACHE=${CMAKE_CURRENT_BINARY_DIR}/hive_parent_$<CONFIG>.cmake"
                "-DTEST_CONFIG=$<CONFIG>"
                "-DGENERATOR=${CMAKE_GENERATOR}"
                "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
                "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
                "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/verify_probe_surface.cmake)
        set_tests_properties(native_handoff_probe_surface_linalg_empty_namespace PROPERTIES
            LABELS forge_fixture_parallel
            TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
    endif()
endif()

# The task cohort of <execution>: simulated native headers through the public
# wrapper, at C++23 and at C++26 where the compiler has it, whatever standard
# this build uses. Each case configures its own project in its own language
# mode. A sequence reconfigures one build tree from fixture to fixture, so a
# stale probe result would show. Fixture 1 is the toolchain itself: a case
# that starts with it decides in its own mode whether the toolchain is free of
# native execution declarations, and reports itself skipped if not. The
# forge_as_native control starts with it for that reason, because it puts
# Forge's own headers over the toolchain's. Every other case supplies all of
# its native evidence.
if(FORGE_HAS_NATIVE_TASK)
    add_executable(native_handoff_task_runtime task_family_project/task_runtime.cpp)
    target_link_libraries(native_handoff_task_runtime PRIVATE forge::std)
    if(NOT CMAKE_CROSSCOMPILING)
        add_test(NAME native_handoff_task_runtime COMMAND native_handoff_task_runtime)
        set_tests_properties(native_handoff_task_runtime PROPERTIES TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
    endif()
endif()
if(NOT MSVC)
    set(_task_family_standards 23)
    if("cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
        list(APPEND _task_family_standards 26)
    endif()
    set(_task_family_no_coroutines "")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set(_task_family_no_coroutines "no_coroutines,")
        get_property(_task_family_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
        if(NOT _task_family_multi_config)
            string(APPEND _task_family_no_coroutines "no_coroutines_release,")
        endif()
        unset(_task_family_multi_config)
    endif()
    foreach(_task_family_standard IN LISTS _task_family_standards)
        foreach(_task_family_case IN ITEMS
                "toolchain_sequence|include|none,${_task_family_no_coroutines}partial_core,none,task_macro,spi_name,none"
                "synthetic_sequence|include|partial_core,task_macro,spi_name,spi_name_unlinked,partial_core,partial_core_unlinked"
                "wait_sequence|include|missing_task_wait,literal_task_wait"
                "task_sequence|include|updated_task,old_task,updated_task,unsigned_task,unlinked_task,unlinked_core"
                "schedule_signatures|include|always_stopped,never_stopped,unlinked_schedule"
                "control_sequence|include|inplace_updated_task,inplace_old_task,inplace_updated_task,spi_name_link_option,spi_name_imported_target,threaded_task"
                "parallel_markers|include|parallel_macro,parallel_type,parallel_getter"
                "name_markers|include|name_task,name_task_scheduler,name_with_error,name_bulk_item_receiver_proxy,name_parallel_scheduler_backend,name_query_parallel_scheduler_backend"
                "complete_core|include|complete_core"
                "host_macros|include|partial_core_host_macros,task_macro_host_macros,spi_name_host_macros"
                "forge_as_native|include|none,forge_as_native"
                "subdirectory|subdirectory|updated_task,complete_core")
            string(REPLACE "|" ";" _task_family_parts "${_task_family_case}")
            list(GET _task_family_parts 0 _task_family_name)
            list(GET _task_family_parts 1 _task_family_entry)
            list(GET _task_family_parts 2 _task_family_fixtures)
            set(_task_family_test native_handoff_task_family_${_task_family_name}_cxx${_task_family_standard})
            add_test(NAME ${_task_family_test}
                COMMAND ${CMAKE_COMMAND}
                    -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/task_family_project
                    -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/task_family_${_task_family_name}_cxx${_task_family_standard}
                    -DFORGE_ROOT_DIR=${CMAKE_SOURCE_DIR}
                    -DFIXTURES=${_task_family_fixtures}
                    -DENTRY=${_task_family_entry}
                    -DCXX_STANDARD=${_task_family_standard}
                    -DCROSSCOMPILING=${CMAKE_CROSSCOMPILING}
                    "-DPARENT_CACHE=${CMAKE_CURRENT_BINARY_DIR}/hive_parent_$<CONFIG>.cmake"
                    "-DTEST_CONFIG=$<CONFIG>"
                    "-DGENERATOR=${CMAKE_GENERATOR}"
                    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
                    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
                    "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/verify_task_family.cmake)
            # Each case is several configures and builds. The time is generous so
            # that a slower or busier host does not time out.
            set_tests_properties(${_task_family_test} PROPERTIES
                LABELS forge_fixture_parallel
                TIMEOUT 900
                SKIP_REGULAR_EXPRESSION "task-family: skipped")
        endforeach()
    endforeach()
    unset(_task_family_standards)
    unset(_task_family_no_coroutines)
    unset(_task_family_standard)
    unset(_task_family_case)
    unset(_task_family_parts)
    unset(_task_family_name)
    unset(_task_family_entry)
    unset(_task_family_fixtures)
    unset(_task_family_test)
endif()

_forge_add_parallel_handoff(fingerprint thread)

# Configuration contracts run with the native-handoff group in existing lanes.
function(_forge_add_configuration_test name case mode standard)
    add_test(NAME native_handoff_configuration_${name}
        COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/configuration_project
            "-DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/configuration_${name} space"
            -DFORGE_SOURCE=${CMAKE_SOURCE_DIR}
            -DCASE=${case} -DMODE=${mode} -DPROBE_STANDARD=${standard}
            "-DPARENT_CACHE=${CMAKE_CURRENT_BINARY_DIR}/hive_parent_$<CONFIG>.cmake"
            "-DTEST_CONFIG=$<CONFIG>"
            "-DGENERATOR=${CMAKE_GENERATOR}"
            "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
            "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
            "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/verify_configuration.cmake)
    set_tests_properties(native_handoff_configuration_${name} PROPERTIES
        LABELS forge_fixture_parallel
        TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
endfunction()
foreach(_case consistent private same same_empty same_undefined
        different different_standard different_extensions unset
        different_deployment different_platform different_environment
        c_language same_header same_toolchain different_header different_toolchain)
    _forge_add_configuration_test(${_case} ${_case} include 23)
endforeach()
foreach(_mode subdirectory package)
    foreach(_kind static module)
        _forge_add_configuration_test(${_mode}_provider_${_kind} provider_${_kind} ${_mode} 23)
    endforeach()
endforeach()
foreach(_mode subdirectory fetchcontent package)
    _forge_add_configuration_test(${_mode} same ${_mode} 23)
    if(NOT _mode STREQUAL "package")
        _forge_add_configuration_test(${_mode}_default source_default ${_mode} 23)
    endif()
endforeach()
# CMake must know how to request C++26 for these consumers to reach compilation.
if("cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
    foreach(_case mismatch features transitive)
        _forge_add_configuration_test(${_case} ${_case} include 23)
    endforeach()
    _forge_add_configuration_test(promotion promotion include 26)
    foreach(_mode subdirectory fetchcontent package)
        _forge_add_configuration_test(${_mode}_mismatch mismatch ${_mode} 23)
    endforeach()
endif()
