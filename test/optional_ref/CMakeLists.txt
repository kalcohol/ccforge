forge_add_runtime_test(test_optional_ref optional_ref_test.cpp optional_ref_runtime OWNER STD)

if(FORGE_HAS_OPTIONAL_REF_BACKPORT)
    forge_expect_cxx_source_compiles(FORGE_OPTIONAL_REF_IMPLICIT_COPY
        "${CMAKE_CURRENT_SOURCE_DIR}/value_or_copy.cpp" ON
        "optional<T&>::value_or must accept an implicit copy" OWNER STD)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -DFORGE_TEST_EXPLICIT_COPY=1)
    forge_expect_cxx_source_compiles(FORGE_OPTIONAL_REF_EXPLICIT_COPY
        "${CMAKE_CURRENT_SOURCE_DIR}/value_or_copy.cpp" OFF
        "optional<T&>::value_or must reject an explicit-only copy" OWNER STD)
endif()
