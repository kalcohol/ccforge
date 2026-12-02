# B-I2A-03: a null backend terminates. The child writes a marker from its
# terminate handler and exits with 42; the getter must not return.
execute_process(COMMAND "${TEST_BINARY}" --q2-null-provider
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT result STREQUAL "42")
    message(FATAL_ERROR "Null provider did not reach the terminate handler (result ${result})")
endif()
# The complete marker line: a count of 10 or 12 must not match.
if(NOT output MATCHES "(^|\n)Q2-NULL-TERMINATE provider_calls=1\r?(\n|$)")
    message(FATAL_ERROR "The terminate marker is missing or the provider count is wrong: ${output}")
endif()
if(output MATCHES "Q2-NULL-RETURNED")
    message(FATAL_ERROR "get_parallel_scheduler() returned with a null backend")
endif()
