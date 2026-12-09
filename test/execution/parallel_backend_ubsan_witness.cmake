# Look at undefined handlers in the objects being linked, not at flags or
# at the runtime's exports. Mach-O adds one ABI underscore to the ELF name.
execute_process(COMMAND "${NM}" -u ${OBJECTS}
    RESULT_VARIABLE status OUTPUT_VARIABLE references ERROR_VARIABLE diagnostics)
if(NOT status STREQUAL "0" OR diagnostics MATCHES "plugin needed")
    message(FATAL_ERROR "Could not inspect I1a objects for UBSan instrumentation: ${status} ${diagnostics}")
endif()
set(witness false)
if(references MATCHES "(^|[ \t\r\n])___?ubsan_handle_[a-zA-Z0-9_]+")
    set(witness true)
endif()
file(WRITE "${OUTPUT}" "namespace parallel_backend_test { extern const bool has_ubsan = ${witness}; }\n")
