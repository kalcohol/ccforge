# HELDOUT-B part I2a (stage-2 qualification, Q-01): the public parallel
# frontend with a program-supplied backend. Each image compiles its own
# provider, as the program must; the Forge targets never supply one.

set(_forge_q2_i2a_dir "${CMAKE_CURRENT_LIST_DIR}/stage2_heldout_i2a")

function(forge_add_stage2_heldout_i2a mode suffix)
    set(_target "test_execution_stage2_heldout_i2a${suffix}")
    forge_add_execution_runtime_test(${_target} test_execution_stage2_heldout_i2a.cpp
        "execution_stage2_heldout_i2a${suffix}" OWNER STD)
    target_sources(${_target} PRIVATE
        "${_forge_q2_i2a_dir}/provider.cpp" "${_forge_q2_i2a_dir}/other_unit.cpp")
    target_include_directories(${_target} PRIVATE "${_forge_q2_i2a_dir}")
    target_link_libraries(${_target} PRIVATE Threads::Threads)
    forge_policy_test_target(${_target} ${mode})
    if(MSVC)
        target_compile_options(${_target} PRIVATE /bigobj /Zc:__cplusplus)
    endif()

    # B-I2A-03: a null backend terminates, in a child process.
    add_test(NAME "execution_stage2_heldout_i2a_null${suffix}"
        COMMAND ${CMAKE_COMMAND} "-DTEST_BINARY=$<TARGET_FILE:${_target}>"
            -P "${_forge_q2_i2a_dir}/check_null.cmake")
    set_tests_properties("execution_stage2_heldout_i2a_null${suffix}"
        PROPERTIES TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
endfunction()

# One must-fail unit and its compiling, linking positive.
function(_forge_q2_i2a_pair mode name case algo pf)
    set(_definitions "${CMAKE_REQUIRED_DEFINITIONS}")
    list(APPEND CMAKE_REQUIRED_DEFINITIONS
        -DFORGE_Q2_CASE=${case} -DFORGE_Q2_ALGO=${algo} -DFORGE_Q2_PF=${pf} ${ARGN})
    forge_expect_execution_cxx_source_compiles(FORGE_Q2_I2A_${mode}_${name}_CONTROL
        test_execution_stage2_heldout_i2a_probes.cpp TRUE
        "HELDOUT-B I2a positive control ${name} must compile and link (${mode})" OWNER STD)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -DFORGE_Q2_REJECT=1)
    forge_expect_execution_cxx_source_compiles(FORGE_Q2_I2A_${mode}_${name}_REJECT
        test_execution_stage2_heldout_i2a_probes.cpp FALSE
        "HELDOUT-B I2a negative control ${name} must be rejected (${mode})" OWNER STD)
    set(CMAKE_REQUIRED_DEFINITIONS "${_definitions}")
endfunction()

# B-I2A-17 (DATUM) and B-I2A-18 (NO_STOPPED, NO_ERROR): the connect-only
# rejections for each bulk function object and both policy classes. The
# parallel class is ex::par, or the marker policy of the replay; the one-item
# class (_SEQ) is ex::seq, or the replay's serial policy. Neither arm of a pair
# starts the operation, so a rejection comes from connect itself.
function(_forge_q2_i2a_connect_pairs mode route pf)
    foreach(_algo RANGE 0 2)
        _forge_q2_i2a_pair(${mode} DATUM${route}_${_algo} 8 ${_algo} ${pf})
        _forge_q2_i2a_pair(${mode} NO_STOPPED${route}_${_algo} 9 ${_algo} ${pf})
        _forge_q2_i2a_pair(${mode} NO_ERROR${route}_${_algo} 10 ${_algo} ${pf})
        _forge_q2_i2a_pair(${mode} DATUM${route}_SEQ_${_algo} 8 ${_algo} ${pf} -DFORGE_Q2_SEQ=1)
        _forge_q2_i2a_pair(${mode} NO_STOPPED${route}_SEQ_${_algo} 9 ${_algo} ${pf} -DFORGE_Q2_SEQ=1)
        _forge_q2_i2a_pair(${mode} NO_ERROR${route}_SEQ_${_algo} 10 ${_algo} ${pf} -DFORGE_Q2_SEQ=1)
    endforeach()
endfunction()

function(forge_check_stage2_heldout_i2a mode)
    forge_prepare_policy_probe(${mode})
    # B-I2A-08, every mode.
    _forge_q2_i2a_pair(${mode} ERASURE 1 0 0)
    # The policy-free replay of the PF-marked must-fails, every mode.
    _forge_q2_i2a_pair(${mode} RVALUE_INDEX_PF 7 1 1)
    _forge_q2_i2a_connect_pairs(${mode} _PF 1)
    if(NOT FORGE_TEST_${mode}_POLICY_OBJECTS)
        # No public bulk call exists without policy objects (Decision 6).
        return()
    endif()
    _forge_q2_i2a_pair(${mode} TRANSFORM_BULK 2 0 0)
    _forge_q2_i2a_pair(${mode} TRANSFORM_THEN 3 0 0)
    _forge_q2_i2a_pair(${mode} RVALUE_INDEX 7 1 0)
    foreach(_algo RANGE 0 1)
        _forge_q2_i2a_pair(${mode} TRANSFORM_START_${_algo} 4 ${_algo} 0)
        _forge_q2_i2a_pair(${mode} NOSCH_${_algo} 5 ${_algo} 0)
        _forge_q2_i2a_pair(${mode} OTHERSCH_${_algo} 6 ${_algo} 0)
        _forge_q2_i2a_pair(${mode} NOSCH_SEQ_${_algo} 5 ${_algo} 0 -DFORGE_Q2_SEQ=1)
        _forge_q2_i2a_pair(${mode} OTHERSCH_SEQ_${_algo} 6 ${_algo} 0 -DFORGE_Q2_SEQ=1)
    endforeach()
    _forge_q2_i2a_connect_pairs(${mode} "" 0)
endfunction()

forge_add_stage2_heldout_i2a(DEFAULT "")
forge_check_stage2_heldout_i2a(DEFAULT)
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    forge_add_stage2_heldout_i2a(EXPERIMENTAL "_experimental")
    forge_check_stage2_heldout_i2a(EXPERIMENTAL)
endif()
unset(_forge_q2_i2a_dir)
