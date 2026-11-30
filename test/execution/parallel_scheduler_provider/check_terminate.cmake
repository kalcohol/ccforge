execute_process(COMMAND "${TEST_BINARY}" --null-provider RESULT_VARIABLE result)
if(NOT result STREQUAL "83")
    message(FATAL_ERROR "Null provider did not reach the terminate handler (result ${result})")
endif()
