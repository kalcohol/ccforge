# Keep the source include directory private to the provider and policy test.
set(_parallel_src "${FORGE_ROOT_DIR}/src/std/parallel_scheduler")
_forge_test_owner(_i1a_owner OWNER STD)
set(_i1a_source "${FORGE_EXECUTION_RUNTIME_DIR}/test_execution_parallel_backend")
# Proofs are scoped to this configure and embedded in the matching fixture
# binaries. CTest writes them only after observing the control fire.
string(RANDOM LENGTH 12 _i1a_run_id)
set(_i1a_proof_dir "${CMAKE_CURRENT_BINARY_DIR}/i1a-controls/${_i1a_run_id}/$<CONFIG>")
function(_forge_parallel_provider target)
    add_library(${target} OBJECT "${_i1a_source}_provider.cpp" "${_parallel_src}/default_workers.cpp")
    set_target_properties(${target} PROPERTIES UNITY_BUILD OFF)
    target_link_libraries(${target} PRIVATE ${_i1a_owner})
    target_include_directories(${target} PRIVATE "${_parallel_src}")
endfunction()
_forge_parallel_provider(test_execution_parallel_backend_provider)

# An object-level UBSan witness distinguishes actual instrumentation from a
# handler already linked into a different sanitizer's runtime.
function(_forge_i1a_fixture target provider)
    add_library(${target}_objects OBJECT ${ARGN})
    target_link_libraries(${target}_objects PRIVATE ${_i1a_owner})
    target_compile_definitions(${target}_objects PRIVATE "FORGE_I1A_CONTROL_DIR=\"${_i1a_proof_dir}\"")
    add_executable(${target} $<TARGET_OBJECTS:${target}_objects>)
    target_link_libraries(${target} PRIVATE ${_i1a_owner} ${provider})
    if(FORGE_TEST_TBB_LIBRARY)
        target_link_libraries(${target} PRIVATE ${FORGE_TEST_TBB_LIBRARY})
    endif()
    if(APPLE OR CMAKE_EXECUTABLE_FORMAT STREQUAL "ELF")
        set(witness "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/${target}_ubsan.cpp")
        set(scanner "${FORGE_EXECUTION_TEST_ROOT}/parallel_backend_ubsan_witness.cmake")
        set(nm "${CMAKE_NM}")
        if(CMAKE_CXX_COMPILER_NM)
            set(nm "${CMAKE_CXX_COMPILER_NM}")
        endif()
        add_custom_command(OUTPUT "${witness}"
            COMMAND "${CMAKE_COMMAND}" "-DNM=${nm}" "-DOUTPUT=${witness}"
                "-DOBJECTS=$<TARGET_OBJECTS:${target}_objects>;$<TARGET_OBJECTS:${provider}>"
                -P "${scanner}"
            DEPENDS "${scanner}" $<TARGET_OBJECTS:${target}_objects> $<TARGET_OBJECTS:${provider}>
            VERBATIM)
        target_sources(${target} PRIVATE "${witness}")
    endif()
endfunction()

set(_parallel_main
    "${_i1a_source}.cpp"
    "${_i1a_source}_allocations.cpp"
    "${_i1a_source}_receiver.cpp"
    "${_i1a_source}_exit.cpp"
    "${_i1a_source}_bulk.cpp"
    "${_i1a_source}_bulk_frontend.cpp")
_forge_i1a_fixture(test_execution_parallel_backend test_execution_parallel_backend_provider ${_parallel_main})
_forge_i1a_fixture(test_execution_parallel_backend_static test_execution_parallel_backend_provider "${_i1a_source}_static.cpp")
if(COMMAND forge_policy_test_target)
    forge_policy_test_target(test_execution_parallel_backend_objects DEFAULT)
endif()
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    _forge_parallel_provider(test_execution_parallel_backend_experimental_provider)
    _forge_i1a_fixture(test_execution_parallel_backend_experimental
        test_execution_parallel_backend_experimental_provider ${_parallel_main})
    foreach(suffix IN ITEMS "_provider" "_objects" "")
        forge_policy_test_target(test_execution_parallel_backend_experimental${suffix} EXPERIMENTAL)
    endforeach()
endif()

forge_detect_cxx_source_compiles(FORGE_I1A_TEST_HAS_QUICK_EXIT
    "${FORGE_EXECUTION_TEST_ROOT}/compile/test_execution_parallel_backend_quick_exit.cpp" OWNER STD)
if(FORGE_I1A_TEST_HAS_QUICK_EXIT)
    target_compile_definitions(test_execution_parallel_backend_objects PRIVATE FORGE_I1A_TEST_HAS_QUICK_EXIT)
endif()

include("${FORGE_EXECUTION_TEST_ROOT}/parallel_backend_sanitizers.cmake")
set(_i1a_child "${FORGE_EXECUTION_TEST_ROOT}/parallel_backend_child.cmake")
set(_i1a_diagnostic "ERROR: AddressSanitizer;WARNING: ThreadSanitizer;LeakSanitizer;runtime error:;Sanitizer: CHECK failed")
set(_i1a_timeout 30)
set(_i1a_outer_timeout 35)
set(_i1a_required)
set(_i1a_controls)
set(_i1a_control_configs)
set(_i1a_expect_tsan-thread-leak "WARNING: ThreadSanitizer: thread leak")
set(_i1a_expect_tsan-exit-race "WARNING: ThreadSanitizer: data race")
set(_i1a_expect_asan "ERROR: AddressSanitizer: heap-use-after-free")
set(_i1a_expect_lsan "LeakSanitizer: detected memory leaks")
set(_i1a_expect_ubsan "runtime error: signed integer overflow")

get_property(_i1a_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_i1a_multi)
    set(_i1a_configs ${CMAKE_CONFIGURATION_TYPES})
else()
    # A single-config generator can have an empty build type.
    set(_i1a_configs single)
endif()
foreach(config IN LISTS _i1a_configs)
    if(_i1a_multi)
        _forge_i1a_config_instruments(instruments "${config}")
    else()
        _forge_i1a_config_instruments(instruments "${CMAKE_BUILD_TYPE}")
    endif()
    set(controls)
    if("thread" IN_LIST instruments)
        list(APPEND controls tsan-thread-leak tsan-exit-race)
    endif()
    if("address" IN_LIST instruments)
        list(APPEND controls asan)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            list(APPEND controls lsan)
        endif()
    endif()
    if("undefined" IN_LIST instruments)
        list(APPEND controls ubsan)
    elseif("undefined-trap" IN_LIST instruments)
        list(APPEND controls ubsan-trap)
    endif()
    if(controls)
        list(APPEND _i1a_control_configs "${config}")
    endif()
    foreach(control IN LISTS controls)
        list(APPEND _i1a_controls "${control}")
        list(APPEND _i1a_configs_${control} "${config}")
    endforeach()
endforeach()
list(REMOVE_DUPLICATES _i1a_controls)

if(_i1a_controls)
    set(config_filter)
    if(_i1a_multi)
        set(config_filter CONFIGURATIONS ${_i1a_control_configs})
    endif()
    add_test(NAME execution_i1a_remove_control_proofs COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_i1a_proof_dir}"
        ${config_filter})
    add_executable(test_execution_parallel_backend_sanitizer_control "${_i1a_source}_sanitizer_control.cpp")
    target_link_libraries(test_execution_parallel_backend_sanitizer_control PRIVATE ${_i1a_owner})
    if("tsan-thread-leak" IN_LIST _i1a_controls)
        if(_i1a_multi)
            list(JOIN _i1a_configs_tsan-thread-leak "," tsan_configs)
            set(tsan "$<CONFIG:${tsan_configs}>")
        else()
            set(tsan 1)
        endif()
        target_compile_definitions(test_execution_parallel_backend_sanitizer_control PRIVATE
            "$<${tsan}:FORGE_I1A_CONTROL_TSAN>")
        set(_i1a_timeout "$<IF:${tsan},31,30>")
        set(_i1a_outer_timeout "$<IF:${tsan},36,35>")
    endif()
    foreach(control IN LISTS _i1a_controls)
        set(name execution_i1a_control_${control})
        set(config_filter)
        if(_i1a_multi)
            set(config_filter CONFIGURATIONS ${_i1a_configs_${control}})
            list(JOIN _i1a_configs_${control} "," control_configs)
            list(APPEND _i1a_required "$<$<CONFIG:${control_configs}>:i1a_${control}>")
        else()
            list(APPEND _i1a_required "i1a_${control}")
        endif()
        set(row "${control}")
        if(control STREQUAL "ubsan-trap")
            # Both modes witness the same signed overflow with the same proof key.
            set(row ubsan)
            set(expect -DEXPECT_TRAP=ON)
        else()
            set(expect "-DEXPECT_REPORT=${_i1a_expect_${control}}")
        endif()
        add_test(NAME ${name} COMMAND "${CMAKE_COMMAND}"
            "-DTEST_BINARY=$<TARGET_FILE:test_execution_parallel_backend_sanitizer_control>"
            "-DTEST_ROW=${row}" ${expect}
            "-DCONTROL_PROOF=${_i1a_proof_dir}/${row}"
            "-DCHILD_TIMEOUT=${_i1a_timeout}" -P "${_i1a_child}" ${config_filter})
        set_tests_properties(${name} PROPERTIES TIMEOUT "${_i1a_outer_timeout}" FIXTURES_SETUP "i1a_${control}")
        set_property(TEST execution_i1a_remove_control_proofs APPEND PROPERTY FIXTURES_CLEANUP "i1a_${control}")
    endforeach()
endif()

add_executable(test_execution_parallel_worker_count
    "${FORGE_EXECUTION_RUNTIME_DIR}/test_execution_parallel_worker_count.cpp")
target_link_libraries(test_execution_parallel_worker_count PRIVATE ${_i1a_owner})
target_include_directories(test_execution_parallel_worker_count PRIVATE "${_parallel_src}")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
        AND FORGE_TEST_NATIVE_LIBCPP AND "tsan-thread-leak" IN_LIST _i1a_controls)
    unset(FORGE_TEST_WORKER_GLIBC CACHE)
    _forge_check_native_cxx_source_compiles([=[
        #include <pthread.h>
        static_assert(__GLIBC__ > 0);
        int main() {}
    ]=] FORGE_TEST_WORKER_GLIBC)
    if(FORGE_TEST_WORKER_GLIBC)
        # glibc starts cancellation in libgcc_s even when Clang selects
        # compiler-rt and LLVM libunwind. Resolve the TSan cleanup there too,
        # before libc++ or the driver brings in another unwinder.
        find_library(FORGE_TEST_WORKER_GCC_S NAMES gcc_s libgcc_s.so.1
            HINTS ${CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES})
        if(FORGE_TEST_WORKER_GCC_S)
            target_link_libraries(test_execution_parallel_worker_count PRIVATE
                "$<${tsan}:${FORGE_TEST_WORKER_GCC_S}>")
        else()
            message(WARNING "Worker cancellation under Clang TSan and libc++ on glibc requires libgcc_s")
        endif()
    endif()
endif()
if(FORGE_TEST_TBB_LIBRARY)
    target_link_libraries(test_execution_parallel_worker_count PRIVATE ${FORGE_TEST_TBB_LIBRARY})
endif()
add_test(NAME execution_parallel_worker_count COMMAND test_execution_parallel_worker_count)
set_tests_properties(execution_parallel_worker_count PROPERTIES TIMEOUT "${_i1a_timeout}"
    FAIL_REGULAR_EXPRESSION "${_i1a_diagnostic}" FIXTURES_REQUIRED "${_i1a_required}")

function(_forge_i1a_row group row)
    if(row MATCHES "^bulk-|^protocol-")
        set(name "execution_i1b_${group}_${row}")
    else()
        set(name "execution_i1a_${group}_${row}")
    endif()
    if(ARGN OR _i1a_allocation)
        add_test(NAME "${name}" COMMAND "${CMAKE_COMMAND}"
            "-DTEST_BINARY=$<TARGET_FILE:test_execution_parallel_backend>"
            "-DTEST_ROW=${row}" "-DEXPECT_MARKERS=${ARGN}" "-DCHILD_TIMEOUT=${_i1a_timeout}"
            "-DALLOW_ALLOCATION_SKIP=${_i1a_allocation}"
            -P "${_i1a_child}")
        set_tests_properties("${name}" PROPERTIES TIMEOUT "${_i1a_outer_timeout}")
    else()
        add_test(NAME "${name}" COMMAND test_execution_parallel_backend "${row}")
        set_tests_properties("${name}" PROPERTIES TIMEOUT "${_i1a_timeout}")
    endif()
    set_tests_properties("${name}" PROPERTIES
        FAIL_REGULAR_EXPRESSION "${_i1a_diagnostic}" FIXTURES_REQUIRED "${_i1a_required}")
endfunction()

function(_forge_i1a_allocation_row group row)
    set(_i1a_allocation ON)
    _forge_i1a_row("${group}" "${row}" ${ARGN})
    set_tests_properties("execution_i1a_${group}_${row}" PROPERTIES
        SKIP_REGULAR_EXPRESSION "I1a CTest skip: allocation replacements unavailable")
endfunction()

_forge_i1a_row(01 ordinary)
_forge_i1a_row(01 ordinary-fit-spill)
_forge_i1a_allocation_row(01 ordinary-allocations)
_forge_i1a_row(02 identity-concurrent)
_forge_i1a_allocation_row(02 identity-cold)
_forge_i1a_allocation_row(02 identity-warm)
_forge_i1a_row(02 identity-exit-foreign "foreign identity checked inside live handler")
add_test(NAME execution_i1a_02_identity-static COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY=$<TARGET_FILE:test_execution_parallel_backend_static>"
    "-DEXPECT_MARKERS=static initializer in caller TU;static destructor in caller TU;I1a identity evidence: atexit"
    "-DCHILD_TIMEOUT=${_i1a_timeout}" -P "${_i1a_child}")
set_tests_properties(execution_i1a_02_identity-static PROPERTIES TIMEOUT "${_i1a_outer_timeout}"
    FAIL_REGULAR_EXPRESSION "${_i1a_diagnostic}" FIXTURES_REQUIRED "${_i1a_required}")

foreach(row IN ITEMS progress-first progress-second progress-drain-one progress-drain-ungated)
    _forge_i1a_row(03 "${row}")
endforeach()
foreach(row IN ITEMS start-first start-middle start-last start-persistent
        start-core start-bad-alloc start-eagain start-system-error start-zero start-one
        start-retry-waiters start-partial-waiters start-success-waiters start-reentry start-concurrent-ungated start-retry-ungated)
    _forge_i1a_row(04 "${row}")
endforeach()
_forge_i1a_allocation_row(04 start-block)
add_test(NAME execution_i1a_04_start-block-unrelated-array-control COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY=$<TARGET_FILE:test_execution_parallel_backend>"
    "-DTEST_ROW=start-block-unrelated-array-control" "-DCHILD_TIMEOUT=${_i1a_timeout}"
    "-DEXPECT_FAILURE=retry did not allocate the slot block after its allocation failed"
    "-DALLOW_ALLOCATION_SKIP=ON" -P "${_i1a_child}")
set_tests_properties(execution_i1a_04_start-block-unrelated-array-control PROPERTIES TIMEOUT "${_i1a_outer_timeout}"
    FAIL_REGULAR_EXPRESSION "${_i1a_diagnostic}" FIXTURES_REQUIRED "${_i1a_required}"
    SKIP_REGULAR_EXPRESSION "I1a CTest skip: allocation replacements unavailable")
add_test(NAME execution_i1a_04_start-retry-block-control COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY=$<TARGET_FILE:test_execution_parallel_backend>"
    "-DTEST_ROW=start-retry-block-control" "-DEXPECT_FAILURE=retry replaced the retained slot block"
    "-DCHILD_TIMEOUT=${_i1a_timeout}" -P "${_i1a_child}")
set_tests_properties(execution_i1a_04_start-retry-block-control PROPERTIES TIMEOUT "${_i1a_outer_timeout}"
    FAIL_REGULAR_EXPRESSION "${_i1a_diagnostic}" FIXTURES_REQUIRED "${_i1a_required}")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    _forge_i1a_row(04 start-real-limit)
    set_tests_properties(execution_i1a_04_start-real-limit PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME execution_i1a_04_start-real-limit-restore-control COMMAND "${CMAKE_COMMAND}"
        "-DTEST_BINARY=$<TARGET_FILE:test_execution_parallel_backend>"
        "-DTEST_ROW=start-real-limit-restore-control" "-DEXPECT_LIMIT_SKIP=restore failed"
        "-DCHILD_TIMEOUT=${_i1a_timeout}" -P "${_i1a_child}")
    set_tests_properties(execution_i1a_04_start-real-limit-restore-control PROPERTIES TIMEOUT "${_i1a_outer_timeout}"
        FAIL_REGULAR_EXPRESSION "${_i1a_diagnostic}" FIXTURES_REQUIRED "${_i1a_required}")
endif()
foreach(row IN ITEMS destroy-value destroy-stopped destroy-retry destroy-nested)
    _forge_i1a_row(05 "${row}")
endforeach()
_forge_i1a_allocation_row(05 destroy-external-spill)
_forge_i1a_allocation_row(05 destroy-nested-spill)
_forge_i1a_allocation_row(05 spill-one-shot)
_forge_i1a_allocation_row(05 spill-one-shot-control)
_forge_i1a_row(04 detach-retained)

foreach(row IN ITEMS exit-atexit-cold exit-atexit-warm exit-destructor-cold exit-destructor-warm)
    _forge_i1a_row(06 "${row}" "handler acquired terminal before return" "handler state remains alive")
    _forge_i1a_allocation_row(06 "${row}-allocations" "handler acquired terminal before return" "handler state remains alive")
endforeach()
_forge_i1a_row(06 exit-empty "queue empty with both workers parked before returning from main")
_forge_i1a_row(06 exit-foreign "foreign publication acknowledged inside live handler")
_forge_i1a_row(06 exit-return-queued "queued at return initiation")
_forge_i1a_row(06 exit-running "running at exit initiation")
_forge_i1a_row(06 exit-quick "queued at quick_exit initiation")
set_tests_properties(execution_i1a_06_exit-quick PROPERTIES SKIP_REGULAR_EXPRESSION "I1a exit SDK skip")
_forge_i1a_row(06 exit-immediate "queued at _Exit initiation")
_forge_i1a_row(06 exit-native-hc "I1a-06 hardware_concurrency=")
if(WIN32)
    _forge_i1a_row(06 exit-affinity-hc "I1a-06 hardware_concurrency=")
endif()


# Bulk rows use the ordinary image's sanitizer setup and proof directory.
_forge_i1a_row(01 bulk-coverage)
_forge_i1a_row(01 bulk-two-agents)
_forge_i1a_row(02 bulk-stop)
_forge_i1a_row(02 bulk-launch)
_forge_i1a_row(02 bulk-translated)
_forge_i1a_row(04 bulk-nested-one)
_forge_i1a_row(04 bulk-nested-two)
foreach(row IN ITEMS bulk-allocations bulk-allocation-control)
    set(expect)
    if(row STREQUAL "bulk-allocation-control")
        set(expect "-DEXPECT_FAILURE=bulk allocation count changed with work size")
    endif()
    add_test(NAME execution_i1b_02_${row} COMMAND "${CMAKE_COMMAND}"
        "-DTEST_BINARY=$<TARGET_FILE:test_execution_parallel_backend>"
        "-DTEST_ROW=${row}" ${expect} "-DALLOW_ALLOCATION_SKIP=ON"
        "-DCHILD_TIMEOUT=${_i1a_timeout}" -P "${_i1a_child}")
    set_tests_properties(execution_i1b_02_${row} PROPERTIES TIMEOUT "${_i1a_outer_timeout}"
        SKIP_REGULAR_EXPRESSION "I1a CTest skip: allocation replacements unavailable"
        FAIL_REGULAR_EXPRESSION "${_i1a_diagnostic}" FIXTURES_REQUIRED "${_i1a_required}")
endforeach()
if(FORGE_TEST_DEFAULT_POLICY_OBJECTS)
    _forge_i1a_row(03 bulk-public)
else()
    message(STATUS "I1b public policy row unavailable in the default mode; SPI rows enabled")
endif()
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    add_test(NAME execution_i1b_03_bulk-public-experimental
        COMMAND test_execution_parallel_backend_experimental bulk-public)
    set_tests_properties(execution_i1b_03_bulk-public-experimental PROPERTIES TIMEOUT "${_i1a_timeout}"
        FAIL_REGULAR_EXPRESSION "${_i1a_diagnostic}" FIXTURES_REQUIRED "${_i1a_required}")
endif()
foreach(row IN ITEMS wake held-poll after-unlock late-report)
    _forge_i1a_row(02 "protocol-${row}")
endforeach()
foreach(row IN ITEMS fit sizing range orders)
    _forge_i1a_row(05 "protocol-${row}")
endforeach()
