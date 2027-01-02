# The <memory> query does not depend on the availability of base mdspan.
if(FORGE_IS_SUFFICIENTLY_ALIGNED_FULL OR NOT FORGE_IS_SUFFICIENTLY_ALIGNED_PARTIAL)
    forge_add_runtime_test(test_sufficiently_aligned sufficiently_aligned_test.cpp
        sufficiently_aligned_runtime OWNER STD)
endif()
if(FORGE_BASE_MDSPAN_AVAILABLE)
    if(FORGE_DIMS_FULL OR NOT FORGE_DIMS_PARTIAL)
        forge_add_runtime_test(test_dims dims_test.cpp dims_runtime OWNER STD)
    endif()
    if(FORGE_ALIGNED_ACCESSOR_FULL OR NOT FORGE_ALIGNED_ACCESSOR_PARTIAL)
        forge_add_runtime_test(test_aligned_accessor aligned_accessor_test.cpp
            aligned_accessor_runtime OWNER STD)
        if(FORGE_SUBMDSPAN_FULL OR NOT FORGE_SUBMDSPAN_PARTIAL)
            target_compile_definitions(test_aligned_accessor PRIVATE FORGE_TEST_ALIGNMENT_SUBMDSPAN=1)
        endif()
    endif()
endif()

# These checks exercise the backport's own diagnostics, not vendor wording.
if(FORGE_TEST_PROBE_JOBS GREATER 1)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../probe_batch/Queue.cmake")
endif()

function(check_alignment_contract name alignment accepted)
    get_property(_forge_independent_probe DIRECTORY PROPERTY FORGE_BATCH_SIZE SET)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -DFORGE_TEST_ALIGNMENT=${alignment} ${ARGN})
    forge_expect_cxx_source_compiles(
        FORGE_ALIGNMENT_${name}
        "${CMAKE_CURRENT_SOURCE_DIR}/compile_alignment.cpp" ${accepted}
        "Unexpected alignment contract result: ${name}" OWNER STD)
endfunction()

if(NOT FORGE_IS_SUFFICIENTLY_ALIGNED_FULL AND NOT FORGE_IS_SUFFICIENTLY_ALIGNED_PARTIAL)
    check_alignment_contract(QUERY_CONTROL 1 ON)
    check_alignment_contract(QUERY_ZERO 0 OFF)
    check_alignment_contract(QUERY_NON_POWER 3 OFF)
endif()

if(FORGE_BASE_MDSPAN_AVAILABLE AND
        NOT FORGE_ALIGNED_ACCESSOR_FULL AND NOT FORGE_ALIGNED_ACCESSOR_PARTIAL)
    check_alignment_contract(ACCESSOR_CONTROL 16 ON -DFORGE_TEST_ACCESSOR=1)
    check_alignment_contract(ACCESSOR_NON_POWER 24 OFF -DFORGE_TEST_ACCESSOR=1)
    check_alignment_contract(ACCESSOR_TOO_SMALL 8 OFF -DFORGE_TEST_ACCESSOR=1)
endif()
