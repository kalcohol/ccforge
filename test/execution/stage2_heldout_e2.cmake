# HELDOUT-B part E2 (stage-2 qualification, Q-01): the erased backend's bulk
# slots and the task-domain transform. Standard-owned controls.
function(forge_add_stage2_heldout_e2 mode suffix)
    set(_target "test_execution_stage2_heldout_e2${suffix}")
    forge_add_execution_runtime_test(${_target}
        test_execution_stage2_heldout_e2.cpp "execution_stage2_heldout_e2${suffix}" OWNER STD)
    target_sources(${_target} PRIVATE
        "${FORGE_EXECUTION_RUNTIME_DIR}/stage2_heldout_e2_public.cpp")
    forge_policy_test_target(${_target} ${mode})
    target_link_libraries(${_target} PRIVATE Threads::Threads)
    if(MSVC)
        target_compile_options(${_target} PRIVATE /bigobj)
    endif()
endfunction()

forge_add_stage2_heldout_e2(DEFAULT "")
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    forge_add_stage2_heldout_e2(EXPERIMENTAL "_experimental")
endif()

# Compile controls: each must-fail is paired with its compiling positive. They
# need a public bulk call, so they run only where policy objects exist.
function(forge_q2_e2_pair mode name what)
    set(_definitions "${CMAKE_REQUIRED_DEFINITIONS}")
    list(APPEND CMAKE_REQUIRED_DEFINITIONS ${ARGN})
    forge_expect_execution_cxx_source_compiles(FORGE_Q2_E2_${mode}_${name}
        test_execution_stage2_heldout_e2_probes.cpp TRUE
        "HELDOUT-B E2 positive control ${what} must compile (${mode})" OWNER STD)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -DFORGE_Q2_REJECT=1)
    forge_expect_execution_cxx_source_compiles(FORGE_Q2_E2_${mode}_${name}_REJECT
        test_execution_stage2_heldout_e2_probes.cpp FALSE
        "HELDOUT-B E2 negative control ${what} must be rejected (${mode})" OWNER STD)
    set(CMAKE_REQUIRED_DEFINITIONS "${_definitions}")
endfunction()

function(forge_check_stage2_heldout_e2 mode)
    forge_prepare_policy_probe(${mode})
    set(_definitions "${CMAKE_REQUIRED_DEFINITIONS}")
    foreach(_case IN ITEMS 1 2 3 4 5 6 7 8 12)
        set(_tags bulk_chunked bulk_unchunked)
        if(_case LESS 4)
            set(_tags bulk_chunked)
        endif()
        foreach(_tag IN LISTS _tags)
            forge_q2_e2_pair(${mode} ${_case}_${_tag} "${_case} (${_tag})"
                -DFORGE_Q2_CASE=${_case} -DFORGE_Q2_TAG=${_tag})
        endforeach()
    endforeach()

    # B-E2-24 (case 9) and B-E2-25 (cases 10 and 11): every adaptor the
    # challenges name and both policies, so that the one-item arm of a
    # non-parallel policy is covered as well. Each unit forms the connect
    # expression only; none starts the operation.
    foreach(_tag IN ITEMS bulk bulk_chunked bulk_unchunked)
        foreach(_policy IN ITEMS par seq)
            set(_route -DFORGE_Q2_TAG=${_tag} -DFORGE_Q2_POLICY=${_policy})
            forge_q2_e2_pair(${mode} 9_${_tag}_${_policy} "9 (${_tag}, ${_policy})"
                ${_route} -DFORGE_Q2_CASE=9)
            # B-E2-25, the stated bulk senders: 0 is V, 1 is VE, 2 is
            # schedule(ts). Cases 10 and 11 share one positive, whose receiver
            # accepts every completion of that child.
            foreach(_child RANGE 0 2)
                set(_what "(${_tag}, ${_policy}, child ${_child})")
                set(CMAKE_REQUIRED_DEFINITIONS ${_definitions} ${_route}
                    -DFORGE_Q2_CHILD=${_child} -DFORGE_Q2_CASE=10)
                forge_expect_execution_cxx_source_compiles(
                    FORGE_Q2_E2_${mode}_10_11_${_tag}_${_policy}_${_child}
                    test_execution_stage2_heldout_e2_probes.cpp TRUE
                    "HELDOUT-B E2 positive control 10/11 ${_what} must compile (${mode})" OWNER STD)
                foreach(_case IN ITEMS 10 11)
                    set(CMAKE_REQUIRED_DEFINITIONS ${_definitions} ${_route}
                        -DFORGE_Q2_CHILD=${_child} -DFORGE_Q2_CASE=${_case} -DFORGE_Q2_REJECT=1)
                    forge_expect_execution_cxx_source_compiles(
                        FORGE_Q2_E2_${mode}_${_case}_${_tag}_${_policy}_${_child}_REJECT
                        test_execution_stage2_heldout_e2_probes.cpp FALSE
                        "HELDOUT-B E2 negative control ${_case} ${_what} must be rejected (${mode})" OWNER STD)
                endforeach()
                set(CMAKE_REQUIRED_DEFINITIONS "${_definitions}")
            endforeach()
        endforeach()
    endforeach()
endfunction()

if(FORGE_TEST_DEFAULT_POLICY_OBJECTS)
    forge_check_stage2_heldout_e2(DEFAULT)
endif()
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    forge_check_stage2_heldout_e2(EXPERIMENTAL)
endif()
