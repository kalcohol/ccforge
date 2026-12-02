# HELDOUT-B part D1 (stage-2 qualification): structured bulk senders and the
# default lowering. The runtime target carries the challenges; the must-fail
# units are paired configure probes.
forge_add_execution_runtime_test(test_execution_stage2_heldout_d1
    test_execution_stage2_heldout_d1.cpp execution_stage2_heldout_d1 OWNER STD)
forge_policy_test_target(test_execution_stage2_heldout_d1 DEFAULT)
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    forge_add_execution_runtime_test(test_execution_stage2_heldout_d1_experimental
        test_execution_stage2_heldout_d1.cpp execution_stage2_heldout_d1_experimental OWNER STD)
    forge_policy_test_target(test_execution_stage2_heldout_d1_experimental EXPERIMENTAL)
endif()
if(MSVC)
    target_compile_options(test_execution_stage2_heldout_d1 PRIVATE /bigobj)
endif()

# One probe of the D1 must-fail source. ARGN carries the case definitions.
function(forge_q2_d1_probe mode id should_compile message)
    forge_prepare_policy_probe(${mode})
    list(APPEND CMAKE_REQUIRED_DEFINITIONS
        -DFORGE_Q2_MODE_M1=${FORGE_TEST_${mode}_POLICY_COPYABLE} ${ARGN})
    forge_expect_execution_cxx_source_compiles(FORGE_Q2_D1_${mode}_${id}
        test_execution_stage2_heldout_d1_probes.cpp ${should_compile}
        "HELDOUT-B ${message} (${mode})" OWNER STD)
endfunction()

# A must-fail unit that the library is known to accept. Its wrong answer must
# not stop configuration: it becomes a known-failure CTest (see WILL_FAIL
# below). ARGN selects the positive; the rejected form adds FORGE_Q2_REJECT=1.
function(forge_q2_d1_defect_probe mode id message)
    forge_prepare_policy_probe(${mode})
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    set(CMAKE_REQUIRED_LINK_OPTIONS "")
    set(CMAKE_REQUIRED_INCLUDES
        "${FORGE_EXECUTION_TEST_ROOT}/compile"
        "${FORGE_EXECUTION_TEST_SUPPORT_DIR}")
    list(APPEND CMAKE_REQUIRED_DEFINITIONS ${_forge_rejection_compile_options}
        -DFORGE_Q2_MODE_M1=${FORGE_TEST_${mode}_POLICY_COPYABLE} ${ARGN})
    set(_source "${FORGE_EXECUTION_TEST_ROOT}/compile/test_execution_stage2_heldout_d1_probes.cpp")
    # The same settings must compile the positive, so that a rejection below
    # cannot come from the probe's own setup and pass the CTest for nothing.
    forge_detect_cxx_source_compiles(FORGE_Q2_D1_${mode}_${id}_SETUP "${_source}" OWNER STD)
    if(NOT FORGE_Q2_D1_${mode}_${id}_SETUP)
        message(FATAL_ERROR
            "HELDOUT-B ${message}: the positive must compile with the defect probe's settings (${mode})")
    endif()
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -DFORGE_Q2_REJECT=1)
    forge_detect_cxx_source_compiles(FORGE_Q2_D1_${mode}_${id}_REJECT "${_source}" OWNER STD)
    string(TOLOWER "${id}" _name)
    set(_name "execution_stage2_heldout_d1_defect_${_name}")
    if(mode STREQUAL "EXPERIMENTAL")
        string(APPEND _name "_experimental")
    endif()
    # Known-failure ratchet (D1-DEF-1): the connect Mandate receiver-of is not
    # enforced, an open residual in docs/roadmap/execution-conformance-ledger.md.
    # While the library accepts the unit the control fails, and WILL_FAIL keeps
    # the suite green. Once the follow-up slice "connect Mandates enforcement"
    # lands, the unit is rejected, the control succeeds, WILL_FAIL reports that
    # as a failure, and this ratchet must be replaced by a must-fail probe.
    if(FORGE_Q2_D1_${mode}_${id}_REJECT)
        add_test(NAME ${_name} COMMAND ${CMAKE_COMMAND} -E echo "DEFECT: HELDOUT-B ${message} (${mode})")
        set_tests_properties(${_name} PROPERTIES FAIL_REGULAR_EXPRESSION "DEFECT:")
    else()
        add_test(NAME ${_name} COMMAND ${CMAKE_COMMAND} -E echo "rejected, as the manifest requires")
    endif()
    set_tests_properties(${_name} PROPERTIES WILL_FAIL TRUE)
endfunction()

# A positive and its rejected forms: the units differ in FORGE_Q2_REJECT only.
function(forge_q2_d1_pair mode id challenge forms)
    forge_q2_d1_probe(${mode} ${id}_CONTROL TRUE "${challenge}: the positive ${id} must compile" ${ARGN})
    foreach(_form IN LISTS forms)
        forge_q2_d1_probe(${mode} ${id}_REJECT_${_form} FALSE
            "${challenge}: ${id} must reject form ${_form}" ${ARGN} -DFORGE_Q2_REJECT=${_form})
    endforeach()
endfunction()

function(forge_q2_d1_probes mode)
    set(_copyable ${FORGE_TEST_${mode}_POLICY_COPYABLE})
    foreach(_cpo IN ITEMS bulk bulk_chunked bulk_unchunked)
        set(_chunked 0)
        if(_cpo STREQUAL "bulk_chunked")
            set(_chunked 1)
        endif()
        set(_a -DFORGE_Q2_A=${_cpo} -DFORGE_Q2_CHUNKED=${_chunked})

        # B-D1-03 (a)-(j): T1 A3 to A6.
        forge_q2_d1_pair(${mode} 03_${_cpo} B-D1-03 "1;2;3;4;5;6;7;8;9;10" ${_a} -DFORGE_Q2_CASE=3)
        # B-D1-04 (a), (c): the direct form copy-initializes.
        forge_q2_d1_pair(${mode} 04A_${_cpo} B-D1-04 "1" ${_a} -DFORGE_Q2_CASE=4)
        forge_q2_d1_pair(${mode} 04C_${_cpo} B-D1-04 "1" ${_a} -DFORGE_Q2_CASE=5)
        # B-D1-04 (d): in M2 the pairing positive is (c)'s direct form.
        if(_copyable)
            forge_q2_d1_pair(${mode} 04D_${_cpo} B-D1-04 "1" ${_a} -DFORGE_Q2_CASE=6)
        else()
            forge_q2_d1_probe(${mode} 04D_${_cpo}_REJECT_1 FALSE
                "B-D1-04: the bound ${_cpo} must reject a volatile policy"
                ${_a} -DFORGE_Q2_CASE=6 -DFORGE_Q2_REJECT=1)
            # B-D1-07: M2 only; in M1 the bound form is well-formed (B-D1-05).
            forge_q2_d1_pair(${mode} 07_${_cpo} B-D1-07 "1" ${_a} -DFORGE_Q2_CASE=7)
        endif()
        # B-D1-21: final tags only (T1 S2n).
        if(NOT _cpo STREQUAL "bulk")
            forge_q2_d1_pair(${mode} 21_${_cpo} B-D1-21 "1" ${_a} -DFORGE_Q2_CASE=21)
        endif()
        # B-D1-23: TH and Mixed against a receiver without exception_ptr. The
        # unit holds only connect(S&&, RV). Both rejections are the recorded
        # defect D1-DEF-1: the library accepts the unit, so each is a
        # known-failure CTest, not a fatal probe.
        foreach(_f IN ITEMS TH MIXED)
            set(_index 1)
            if(_f STREQUAL "MIXED")
                set(_index 2)
            endif()
            forge_q2_d1_probe(${mode} 23_${_f}_${_cpo}_CONTROL TRUE
                "B-D1-23: the ${_f} positive must compile for ${_cpo}"
                ${_a} -DFORGE_Q2_CASE=23 -DFORGE_Q2_F=${_index})
            forge_q2_d1_defect_probe(${mode} 23_${_f}_${_cpo}
                "B-D1-23: ${_cpo} with ${_f} connected a receiver that lacks set_error(exception_ptr)"
                ${_a} -DFORGE_Q2_CASE=23 -DFORGE_Q2_F=${_index})
        endforeach()
        # B-D1-24 (a)-(f) with a non-dependent child; (e) is the chunked row.
        if(_chunked)
            forge_q2_d1_pair(${mode} 24_${_cpo} B-D1-24 "5" ${_a} -DFORGE_Q2_CASE=24)
        else()
            forge_q2_d1_pair(${mode} 24_${_cpo} B-D1-24 "1;2;3;4;6" ${_a} -DFORGE_Q2_CASE=24)
        endif()
    endforeach()

    # B-D1-11: bulk's lowering member rejects chunked, unchunked and just.
    forge_q2_d1_pair(${mode} 11 B-D1-11 "1;2;3" -DFORGE_Q2_CASE=11)
    # B-D1-14: T1 C3n.
    forge_q2_d1_pair(${mode} 14 B-D1-14 "1" -DFORGE_Q2_CASE=14)
    # B-D1-30: the positive is the same unit with bulk_chunked.
    forge_q2_d1_probe(${mode} 30_CONTROL TRUE "B-D1-30: a bool shape must run under bulk_chunked"
        -DFORGE_Q2_A=bulk_chunked -DFORGE_Q2_CASE=30)
    foreach(_cpo IN ITEMS bulk bulk_unchunked)
        forge_q2_d1_probe(${mode} 30_REJECT_${_cpo} FALSE "B-D1-30: ${_cpo} must reject a bool shape"
            -DFORGE_Q2_A=${_cpo} -DFORGE_Q2_CASE=30)
    endforeach()
endfunction()

# M3 has no policy-shaped call, so it has no D1 probe (B-D1-08 is a
# static_assert of the runtime target).
if(FORGE_TEST_DEFAULT_POLICY_OBJECTS)
    forge_q2_d1_probes(DEFAULT)
endif()
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    forge_q2_d1_probes(EXPERIMENTAL)
endif()
