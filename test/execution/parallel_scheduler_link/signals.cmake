# Run once per relocated package. Each fixture configures and builds in
# isolation, so bounded parallel CTest jobs can share the read-only prefix.
function(check_installed_signals prefix)
    set(origin installed)
    set(mode probe)
    begin_case(signals)
    require_success("${CMAKE_COMMAND}" -G Ninja -S "${root}/test/native_handoff/parallel_project/signals"
        -B "${OUT}/signals" "-DCCFORGE_PREFIX=${prefix}" "-DSTD=${STD}" "-DCOMPILER_ID=${compiler_id}")
    require_success("${CMAKE_CTEST_COMMAND}" --test-dir "${OUT}/signals" --no-tests=error -j 4 -V)
    record(PASS)
endfunction()
