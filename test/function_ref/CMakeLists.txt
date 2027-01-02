forge_add_runtime_test(test_function_ref function_ref_test.cpp function_ref_runtime OWNER STD)
target_sources(test_function_ref PRIVATE apply_pair.cpp)

if(FORGE_HAS_FUNCTION_REF_BACKPORT OR FORGE_FUNCTION_REF_FULL)
    target_compile_definitions(test_function_ref PRIVATE FORGE_TEST_FUNCTION_REF_ASSIGNMENT=1)
endif()

if(FORGE_HAS_FUNCTION_REF_BACKPORT)
    if(FORGE_TEST_PROBE_JOBS GREATER 1)
        include("${CMAKE_CURRENT_SOURCE_DIR}/../probe_batch/Queue.cmake")
    endif()

    function(check_function_ref_mandate name accepted)
        get_property(_forge_independent_probe DIRECTORY PROPERTY FORGE_BATCH_SIZE SET)
        list(APPEND CMAKE_REQUIRED_DEFINITIONS -DFORGE_TEST_${name}=1)
        forge_expect_cxx_source_compiles(
            FORGE_FUNCTION_REF_${name}
            "${CMAKE_CURRENT_SOURCE_DIR}/compile_mandates.cpp" ${accepted}
            "Unexpected function_ref construction result: ${name}" OWNER STD)
    endfunction()
    check_function_ref_mandate(CONTROL ON)
    check_function_ref_mandate(NULL_FUNCTION OFF)
    check_function_ref_mandate(NULL_MEMBER OFF)
    check_function_ref_mandate(NULL_METHOD OFF)
    check_function_ref_mandate(CONSTANT_CALL OFF)
endif()
