# Independent consumers of one relocated package. Use the source suites'
# expected diagnostics, target checks, guarded objects and runtime controls.
cmake_minimum_required(VERSION 3.23)
project(InstalledParallelSignals NONE)
enable_testing()

function(signals suite)
    foreach(fixture IN LISTS ARGN)
        add_test(NAME ${fixture}
            COMMAND "${CMAKE_COMMAND}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/.."
                "-DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/${fixture}"
                "-DCCFORGE_PREFIX=${CCFORGE_PREFIX}"
                "-DCXX_STANDARD=${STD}" -DTEST_CONFIG=Debug
                "-DSUITE=${suite}" "-DSIGNAL=${fixture}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/../../verify_parallel.cmake")
    endforeach()
endfunction()

signals(thread none broken_threads)
signals(fingerprint forced partial_core)
signals(cohort core spi macro core_macro core_spi missing_query_old_task complete_task)
signals(native no_policies)
if(COMPILER_ID STREQUAL "GNU")
    signals(no_coroutines no_coroutines)
endif()

# Also exercise the consumer diagnostics on the remote link lanes, where
# ordinary native-handoff tests can be disabled. Reuse the relocated prefix.
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
foreach(mode subdirectory package)
    foreach(kind static module)
        set(name provider_${mode}_${kind})
        add_test(NAME ${name}
            COMMAND "${CMAKE_COMMAND}"
                "-DSOURCE_DIR=${root}/test/native_handoff/configuration_project"
                "-DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/${name}"
                "-DFORGE_SOURCE=${root}" "-DCCFORGE_PREFIX=${CCFORGE_PREFIX}"
                "-DPROBE_STANDARD=${STD}" -DTEST_CONFIG=Debug -DGENERATOR=Ninja
                "-DCASE=provider_${kind}" "-DMODE=${mode}"
                -P "${root}/test/native_handoff/verify_configuration.cmake")
    endforeach()
endforeach()
