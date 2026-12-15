include("${CMAKE_CURRENT_LIST_DIR}/ForgeProbeDependencies.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")
set(CMAKE_CXX_STANDARD 17)

set(_source [=[
    #include <aging_direct.hpp>
    #include <aging_outer.hpp>
    static_assert(AGING_VALUE == 1);
]=])
# With a scanner, hold the outer key constant to test transitive invalidation
# independently. Otherwise expose the fixture's additional input explicitly:
# the outer fingerprint only sees direct includes of the listed files.
_forge_probe_dependencies(_scan "${_source}" FORGE_AGING_HEADER)
if(_scan_outer_only)
    _forge_compute_probe_fingerprint(_outer 17
        "${CMAKE_CURRENT_LIST_DIR}/include/aging_outer.hpp"
        "${CMAKE_CURRENT_LIST_DIR}/include/aging_optional.hpp")
else()
    set(_outer fixed)
endif()
_forge_refresh_probe_cache(FORGE_BACKPORT_PROBE_FINGERPRINT "${_outer}" WITH_DEPENDENCIES
    FORGE_AGING_HEADER FORGE_AGING_LINK FORGE_AGING_UNKNOWN)
_forge_check_cached_native_declaration("${_source}" FORGE_AGING_HEADER)
if(FORGE_AGING_HEADER)
    set(_answer TRUE)
else()
    set(_answer FALSE)
endif()
file(WRITE "${CMAKE_BINARY_DIR}/answer.txt" "${_answer}")

if(NOT AGING_CONTROLS)
    return()
endif()

if(NOT EXISTS "${CMAKE_BINARY_DIR}/expect-hit")
    # Restrict the cache-hit assertion to supported dependency discovery
    # and predictable diagnostic formats. Always test invalidation.
    if(_scan AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        file(WRITE "${CMAKE_BINARY_DIR}/expect-hit" "")
    endif()
endif()

# These are interpreted relative to the compiler's working directory.
# Only the original compile check can decide the outcome in this case.
function(_forge_expect_uncacheable flag)
    string(APPEND CMAKE_REQUIRED_FLAGS " ${flag}")
    _forge_probe_dependencies(_scan "${_source}" FORGE_AGING_HEADER)
    if(_scan OR _scan_missing)
        message(FATAL_ERROR "Unexpected dependency shortcut for ${flag}")
    endif()
endfunction()
_forge_expect_uncacheable("-Irelative")
_forge_expect_uncacheable("-isystem relative")
_forge_expect_uncacheable("-include relative.hpp")

_forge_check_cached_native_program([=[
    extern int aging_undefined();
    int main() { return aging_undefined(); }
]=] FORGE_AGING_LINK)
# A diagnostic originating outside the probe source is ambiguous.
_forge_check_cached_native_declaration("#include <aging_unknown.hpp>" FORGE_AGING_UNKNOWN)
if(FORGE_AGING_LINK OR FORGE_AGING_UNKNOWN)
    message(FATAL_ERROR "A retry control unexpectedly passed")
endif()
