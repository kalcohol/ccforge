# Native checks for the standard-header probes, by purpose. Both see native
# headers only: they run before the shadow include root is added.
#
# A declaration check compiles and does not link an executable, so that a
# declaration whose runtime only the final application supplies is still seen.
# A missed declaration would let Forge inject over a vendor's name. The check
# sees what a consumer's translation unit sees: the caller's libraries stay,
# because an imported target among them can carry include directories,
# definitions and compile options, and the thread library that forge::std
# gives every consumer is added for the same reason. A static library
# applies those usage requirements and links none of them. Link options are
# the one input CMake hands to the archiver, where an executable-only option
# is an error, so they do not reach this check.
function(_forge_check_native_declaration source result_var)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    set(CMAKE_REQUIRED_LINK_OPTIONS "")
    if(TARGET Threads::Threads)
        list(APPEND CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    endif()
    check_cxx_source_compiles("${source}" ${result_var})
endfunction()

# A program check answers whether a facility is usable. It links an
# executable whatever the toolchain file selected for try-compiles, with the
# caller's link inputs and the thread library that forge::std supplies to
# every consumer. Its result is never taken from the cache: a positive answer
# depends on every header and library the program reached, and the probe
# fingerprint follows only the headers a probe names directly.
function(_forge_check_native_program source result_var)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    if(TARGET Threads::Threads)
        list(APPEND CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    endif()
    unset(${result_var} CACHE)
    check_cxx_source_compiles("${source}" ${result_var})
endfunction()
