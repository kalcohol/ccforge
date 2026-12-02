# HELDOUT-B part D2 (B-D2-01 to B-D2-22): domain routing of bulk senders
# through the public CPOs, converted by the independent stage-2 qualifier.
# The fixtures are shared by the runtime target and the configure probes
# (runtime/stage2_heldout_d2_fixtures.hpp).
#
# Every D2 challenge needs a public bulk call, so a mode with native policy
# objects qualifies it and its CTest fails when no case runs. Without the
# objects no public bulk call exists: the default-mode target still builds
# and reports one visible GoogleTest skip.
if(FORGE_TEST_DEFAULT_POLICY_OBJECTS)
    set(FORGE_TEST_REQUIRE_GTEST_CASES ON)
endif()
forge_add_execution_runtime_test(test_execution_stage2_heldout_d2
    test_execution_stage2_heldout_d2.cpp execution_stage2_heldout_d2 OWNER STD)
unset(FORGE_TEST_REQUIRE_GTEST_CASES)
forge_policy_test_target(test_execution_stage2_heldout_d2 DEFAULT)
if(MSVC)
    target_compile_options(test_execution_stage2_heldout_d2 PRIVATE /bigobj)
endif()

# B-D2-21: a bool shape under bulk (1) and bulk_unchunked (2). The must-fail
# (no intercepting handler) is paired with the compiling, linking positive
# (an intercepting recording domain) of the same program.
function(forge_check_stage2_heldout_d2 mode)
    forge_prepare_policy_probe(${mode})
    set(_definitions "${CMAKE_REQUIRED_DEFINITIONS}")
    foreach(_case RANGE 1 2)
        set(CMAKE_REQUIRED_DEFINITIONS ${_definitions} -DFORGE_Q2_CASE=${_case})
        forge_expect_execution_cxx_source_compiles(FORGE_Q2_D2_${mode}_${_case}
            test_execution_stage2_heldout_d2_probes.cpp TRUE
            "HELDOUT-B D2 positive control ${_case} must compile (${mode})" OWNER STD)
        list(APPEND CMAKE_REQUIRED_DEFINITIONS -DFORGE_Q2_REJECT=1)
        forge_expect_execution_cxx_source_compiles(FORGE_Q2_D2_${mode}_${_case}_REJECT
            test_execution_stage2_heldout_d2_probes.cpp FALSE
            "HELDOUT-B D2 negative control ${_case} must be rejected (${mode})" OWNER STD)
    endforeach()
endfunction()
if(FORGE_TEST_DEFAULT_POLICY_OBJECTS)
    forge_check_stage2_heldout_d2(DEFAULT)
endif()
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    set(FORGE_TEST_REQUIRE_GTEST_CASES ON)
    forge_add_execution_runtime_test(test_execution_stage2_heldout_d2_experimental
        test_execution_stage2_heldout_d2.cpp execution_stage2_heldout_d2_experimental OWNER STD)
    unset(FORGE_TEST_REQUIRE_GTEST_CASES)
    forge_policy_test_target(test_execution_stage2_heldout_d2_experimental EXPERIMENTAL)
    forge_check_stage2_heldout_d2(EXPERIMENTAL)
endif()
