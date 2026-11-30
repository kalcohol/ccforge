# Separate caller/provider link image in each policy mode. The provider is
# compiled once per image, never supplied by the Forge target.
function(forge_add_parallel_scheduler_image mode suffix)
    set(_ordinary "test_execution_parallel_scheduler${suffix}")
    set(_bulk "test_execution_parallel_scheduler_bulk${suffix}")
    forge_add_runtime_test(${_ordinary} "${CMAKE_CURRENT_SOURCE_DIR}/caller.cpp"
        "execution_parallel_scheduler${suffix}" OWNER STD)
    target_sources(${_ordinary} PRIVATE other_caller.cpp provider.cpp)

    forge_add_execution_runtime_test(${_bulk} test_execution_parallel_scheduler_bulk.cpp
        "execution_parallel_scheduler_bulk${suffix}" OWNER STD)
    target_sources(${_bulk} PRIVATE provider.cpp)

    foreach(_target IN ITEMS ${_ordinary} ${_bulk})
        target_include_directories(${_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        forge_policy_test_target(${_target} ${mode})
        if(FORGE_TEST_TBB_LIBRARY)
            target_link_libraries(${_target} PRIVATE ${FORGE_TEST_TBB_LIBRARY})
        endif()
        if(MSVC)
            target_compile_options(${_target} PRIVATE /bigobj /Zc:__cplusplus)
        endif()
    endforeach()

    add_test(NAME "execution_parallel_scheduler_null${suffix}"
        COMMAND ${CMAKE_COMMAND} "-DTEST_BINARY=$<TARGET_FILE:${_ordinary}>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/check_terminate.cmake")
    set_tests_properties("execution_parallel_scheduler_null${suffix}"
        PROPERTIES TIMEOUT ${FORGE_TEST_TIMEOUT_SECONDS})
endfunction()

forge_add_parallel_scheduler_image(DEFAULT "")
if(FORGE_TEST_EXPERIMENTAL_POLICIES)
    forge_add_parallel_scheduler_image(EXPERIMENTAL "_experimental")
endif()
