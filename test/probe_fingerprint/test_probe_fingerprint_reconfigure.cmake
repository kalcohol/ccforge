foreach(_forge_required
        FORGE_FINGERPRINT_MODULE
        FORGE_FINGERPRINT_FIXTURE
        FORGE_FINGERPRINT_WORK_DIR
        FORGE_TEST_CXX_COMPILER)
    if(NOT DEFINED ${_forge_required})
        message(FATAL_ERROR "${_forge_required} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${FORGE_FINGERPRINT_WORK_DIR}")
set(_forge_source_dir "${FORGE_FINGERPRINT_WORK_DIR}/source")
set(_forge_build_dir "${FORGE_FINGERPRINT_WORK_DIR}/build")
file(MAKE_DIRECTORY "${_forge_source_dir}")
file(COPY "${FORGE_FINGERPRINT_FIXTURE}/" DESTINATION "${_forge_source_dir}")
file(COPY "${FORGE_FINGERPRINT_MODULE}" DESTINATION "${_forge_source_dir}")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../TestOwner.cmake" DESTINATION "${_forge_source_dir}")

set(_generator_args)
if(DEFINED FORGE_TEST_GENERATOR AND NOT FORGE_TEST_GENERATOR STREQUAL "")
    list(APPEND _generator_args -G "${FORGE_TEST_GENERATOR}")
endif()
if(DEFINED FORGE_TEST_GENERATOR_PLATFORM
        AND NOT FORGE_TEST_GENERATOR_PLATFORM STREQUAL "")
    list(APPEND _generator_args -A "${FORGE_TEST_GENERATOR_PLATFORM}")
endif()
if(DEFINED FORGE_TEST_GENERATOR_TOOLSET
        AND NOT FORGE_TEST_GENERATOR_TOOLSET STREQUAL "")
    list(APPEND _generator_args -T "${FORGE_TEST_GENERATOR_TOOLSET}")
endif()

set(_base_command
    "${CMAKE_COMMAND}"
    -S "${_forge_source_dir}"
    ${_generator_args})
set(_forge_configure_command ${_base_command} -B "${_forge_build_dir}"
    "-DCMAKE_CXX_COMPILER=${FORGE_TEST_CXX_COMPILER}")

function(_forge_configure_fixture out_log)
    execute_process(
        COMMAND ${_forge_configure_command}
        RESULT_VARIABLE _forge_result
        OUTPUT_VARIABLE _forge_stdout
        ERROR_VARIABLE _forge_stderr)
    set(_forge_log "${_forge_stdout}\n${_forge_stderr}")
    if(NOT _forge_result EQUAL 0)
        message(FATAL_ERROR "Fingerprint fixture configure failed:\n${_forge_log}")
    endif()
    set(${out_log} "${_forge_log}" PARENT_SCOPE)
endfunction()

function(_forge_read_fixture_result out_result out_fingerprint)
    file(STRINGS "${_forge_build_dir}/probe-result.txt" _forge_lines)
    foreach(_forge_line IN LISTS _forge_lines)
        if(_forge_line MATCHES "^result=(.*)$")
            set(_forge_result "${CMAKE_MATCH_1}")
        elseif(_forge_line MATCHES "^fingerprint=(.*)$")
            set(_forge_fingerprint "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    if(NOT DEFINED _forge_result OR NOT DEFINED _forge_fingerprint)
        message(FATAL_ERROR "Fingerprint fixture did not write a complete result")
    endif()
    set(${out_result} "${_forge_result}" PARENT_SCOPE)
    set(${out_fingerprint} "${_forge_fingerprint}" PARENT_SCOPE)
endfunction()

function(_forge_require_probe_ran description log)
    if(NOT "${log}" MATCHES "Performing Test FORGE_B03_PROBE")
        message(FATAL_ERROR "Probe did not run after ${description}")
    endif()
endfunction()

_forge_configure_fixture(_forge_log)
_forge_read_fixture_result(_forge_result _forge_fingerprint_a)
if(NOT _forge_result STREQUAL "FALSE")
    message(FATAL_ERROR "Initial fixture probe unexpectedly passed")
endif()

# No input changes: a failed check must still be retried rather than becoming
# an indefinite cache entry.
_forge_configure_fixture(_forge_log)
_forge_require_probe_ran("an unchanged failure" "${_forge_log}")

# Change a directly included header at the same path. The probe must rerun and
# observe the new declaration.
file(WRITE "${_forge_source_dir}/include/forge_b03_header.hpp"
    "#define FORGE_B03_HEADER_VALUE 1\n")
_forge_configure_fixture(_forge_log)
_forge_require_probe_ran("same-path header mutation" "${_forge_log}")
_forge_read_fixture_result(_forge_result _forge_fingerprint_b)
if(NOT _forge_result STREQUAL "TRUE")
    message(FATAL_ERROR "Same-path header mutation left the failed result cached")
endif()
if(_forge_fingerprint_a STREQUAL _forge_fingerprint_b)
    message(FATAL_ERROR "Same-path header content did not change the fingerprint")
endif()

# A successful check remains cached while its fingerprint is stable.
_forge_configure_fixture(_forge_log)
if("${_forge_log}" MATCHES "Performing Test FORGE_B03_PROBE")
    message(FATAL_ERROR "Stable successful probe was rerun")
endif()

# Modular probe sources supplied separately from the callsite must invalidate
# a cached success when their contents change.
file(APPEND "${_forge_source_dir}/probe-fragment.cmake"
    "\n# supplemental probe revision\n")
_forge_configure_fixture(_forge_log)
_forge_require_probe_ran("supplemental probe mutation" "${_forge_log}")
_forge_read_fixture_result(_forge_result _forge_fingerprint_fragment)
if(NOT _forge_result STREQUAL "TRUE")
    message(FATAL_ERROR "Supplemental probe mutation changed a valid result")
endif()
if(_forge_fingerprint_b STREQUAL _forge_fingerprint_fragment)
    message(FATAL_ERROR "Supplemental probe content did not change the fingerprint")
endif()

# Direct headers reached only through a stable compiler -I or /I flag still
# participate by content, not just by the unchanged flag spelling.
file(APPEND
    "${_forge_source_dir}/flag-include/version"
    "\n// same-path flag include revision\n")
_forge_configure_fixture(_forge_log)
_forge_require_probe_ran("same-path flag include mutation" "${_forge_log}")
_forge_read_fixture_result(_forge_result _forge_fingerprint_c)
if(NOT _forge_result STREQUAL "TRUE")
    message(FATAL_ERROR "Flag include mutation changed a valid probe result")
endif()
if(_forge_fingerprint_fragment STREQUAL _forge_fingerprint_c)
    message(FATAL_ERROR "Flag include content did not change the fingerprint")
endif()

# Removing and restoring a dependency at the same path must not leave either
# a successful or a failed answer pinned in the cache.
file(REMOVE "${_forge_source_dir}/flag-include/version")
_forge_configure_fixture(_forge_log)
_forge_require_probe_ran("direct header removal" "${_forge_log}")
_forge_read_fixture_result(_forge_result _forge_fingerprint_d)
if(NOT _forge_result STREQUAL "FALSE")
    message(FATAL_ERROR "Removed direct header left a successful probe cached")
endif()
if(_forge_fingerprint_c STREQUAL _forge_fingerprint_d)
    message(FATAL_ERROR "Direct header removal did not change the fingerprint")
endif()

file(WRITE "${_forge_source_dir}/flag-include/version"
    "#define FORGE_B03_SHADOWED_VERSION 1\n")
_forge_configure_fixture(_forge_log)
_forge_require_probe_ran("direct header restoration" "${_forge_log}")
_forge_read_fixture_result(_forge_result _forge_fingerprint_e)
if(NOT _forge_result STREQUAL "TRUE")
    message(FATAL_ERROR "Restored direct header left a failed probe cached")
endif()
if(_forge_fingerprint_d STREQUAL _forge_fingerprint_e)
    message(FATAL_ERROR "Direct header restoration did not change the fingerprint")
endif()

# The callsite owns the embedded C++ probe source, so changing that module at
# the same path must invalidate the result.
file(APPEND "${_forge_source_dir}/probe.cmake" "\n# probe source revision\n")
_forge_configure_fixture(_forge_log)
_forge_require_probe_ran("probe module mutation" "${_forge_log}")
_forge_read_fixture_result(_forge_result _forge_fingerprint_f)
if(_forge_fingerprint_e STREQUAL _forge_fingerprint_f)
    message(FATAL_ERROR "Probe module content did not change the fingerprint")
endif()

# Changes to the fingerprint implementation itself also invalidate prior
# results, even when its path is unchanged.
file(APPEND "${_forge_source_dir}/ForgeProbeFingerprint.cmake"
    "\n# fingerprint module revision\n")
_forge_configure_fixture(_forge_log)
_forge_require_probe_ran("fingerprint module mutation" "${_forge_log}")
_forge_read_fixture_result(_forge_result _forge_fingerprint_g)
if(_forge_fingerprint_f STREQUAL _forge_fingerprint_g)
    message(FATAL_ERROR "Fingerprint module content did not change the fingerprint")
endif()

# Reuse the fixture with distinct variables for the managed checks.
# Keep compiler diagnostics predictable for source-rejection recognition.
set(ENV{LC_ALL} C)
get_filename_component(_modules "${FORGE_FINGERPRINT_MODULE}" DIRECTORY)
file(COPY "${_modules}/probes/ForgeProbeDependencies.cmake"
          "${_modules}/probes/ForgeNativeChecks.cmake" DESTINATION "${_forge_source_dir}")
configure_file("${_forge_source_dir}/dependencies.cmake" "${_forge_source_dir}/probe.cmake" COPYONLY)

function(_forge_expect_aging description expected)
    _forge_configure_fixture(_log)
    file(READ "${_forge_build_dir}/answer.txt" _actual)
    if(NOT _actual STREQUAL expected)
        message(FATAL_ERROR "${description}: expected ${expected}, got ${_actual}")
    endif()
    if(ARGV2 STREQUAL "STABLE")
        if(EXISTS "${_forge_build_dir}/expect-hit")
            if(_log MATCHES "Performing Test FORGE_AGING_HEADER")
                message(FATAL_ERROR "${description}: stable dependency result was rerun")
            endif()
            message(STATUS "${description}: cache hit")
        endif()
        if(expected)
            return()
        endif()
        foreach(_control LINK UNKNOWN)
            if(NOT _log MATCHES "Performing Test FORGE_AGING_${_control}")
                message(FATAL_ERROR "Unexpected cache hit for ${_control}")
            endif()
        endforeach()
    elseif(NOT _log MATCHES "Performing Test FORGE_AGING_HEADER")
        message(FATAL_ERROR "${description}: expected a fresh check")
    endif()
endfunction()

set(_headers "${_forge_source_dir}/include")
set(_direct "${_headers}/aging_direct.hpp")
set(_leaf "${_headers}/aging_leaf.hpp")
set(_optional "${_headers}/aging_optional.hpp")
file(WRITE "${_headers}/aging_unknown.hpp" "static_assert(false);\n")
file(WRITE "${_headers}/aging_outer.hpp" [=[
#include <aging_leaf.hpp>
#if !__has_include(<aging_optional.hpp>)
#undef AGING_VALUE
#define AGING_VALUE 0
#endif
]=])
file(WRITE "${_direct}" "")
file(WRITE "${_optional}" "")
file(WRITE "${_leaf}" "#define AGING_VALUE 0\n")
list(APPEND _forge_configure_command -DAGING_CONTROLS=ON)
_forge_expect_aging("initial rejection" FALSE)
_forge_expect_aging("stable rejection" FALSE STABLE)
list(POP_BACK _forge_configure_command)
list(APPEND _forge_configure_command -DAGING_CONTROLS=OFF)
file(APPEND "${_leaf}" "// revised\n")
_forge_expect_aging("comment-only transitive edit" FALSE)
file(WRITE "${_leaf}" "#define AGING_VALUE 1\n")
_forge_expect_aging("same-path transitive edit" TRUE)
_forge_expect_aging("stable acceptance" TRUE STABLE)
foreach(_header _direct _leaf _optional)
    file(READ "${${_header}}" _contents)
    file(REMOVE "${${_header}}")
    _forge_expect_aging("remove ${_header}" FALSE)
    file(WRITE "${${_header}}" "${_contents}")
    _forge_expect_aging("restore ${_header}" TRUE)
endforeach()

# The include directory supplied through CMAKE_REQUIRED_INCLUDES precedes
# the flag's -I on the generators for which a scan is available. Keep both
# leaves present, then change only the one selected by the actual compile.
if(EXISTS "${_forge_build_dir}/expect-hit")
    file(WRITE "${_forge_source_dir}/flag-include/aging_leaf.hpp" "#define AGING_VALUE 1\n")
    file(WRITE "${_leaf}" "#define AGING_VALUE 0\n")
    _forge_expect_aging("shadowed leaf rejection" FALSE)
    file(WRITE "${_leaf}" "#define AGING_VALUE 1\n")
    _forge_expect_aging("shadowed leaf acceptance" TRUE)
    file(WRITE "${_leaf}" "#define AGING_VALUE 0\n")
    _forge_expect_aging("shadowed leaf second rejection" FALSE)
endif()

# Reuse the generator and platform parameters with an independent source
# for retry and toolchain checks. Neither case changes the outer fingerprint.
configure_file("${_forge_source_dir}/retry.cmake" "${_forge_source_dir}/probe.cmake" COPYONLY)
function(_forge_expect_retry tree expected)
    set(_forge_configure_command ${_base_command} -B "${tree}" ${ARGN})
    _forge_configure_fixture(_log)
    file(READ "${tree}/answer.txt" _answer)
    if(NOT _answer STREQUAL expected OR NOT _log MATCHES "Performing Test FORGE_RETRY")
        message(FATAL_ERROR "Expected a fresh ${expected} result in ${tree}:\n${_log}")
    endif()
endfunction()

set(_hidden "${_forge_source_dir}/toolchain-headers")
file(MAKE_DIRECTORY "${_hidden}")
file(WRITE "${_hidden}/hive" "#define FIXTURE_HIVE 1\n")
set(_toolchain "${_forge_source_dir}/toolchain.cmake")
file(WRITE "${_toolchain}" "include_directories(BEFORE SYSTEM \"${_hidden}\")\n")
set(_toolchain_args "-DCMAKE_TOOLCHAIN_FILE=${_toolchain}" -DTEST_TOOLCHAIN=ON
    "-DCMAKE_CXX_COMPILER=${FORGE_TEST_CXX_COMPILER}")
_forge_expect_retry("${_forge_build_dir}-toolchain" TRUE ${_toolchain_args})
file(WRITE "${_hidden}/hive" "#define FIXTURE_HIVE 0\n")
_forge_expect_retry("${_forge_build_dir}-toolchain" FALSE ${_toolchain_args})

if(UNIX)
    # Fail one compile, never the dependency pass or compiler detection.
    # This simulates a storage error without exhausting a real filesystem.
    set(_compiler "${_forge_source_dir}/compiler")
    configure_file("${_forge_source_dir}/compiler.in" "${_compiler}" @ONLY NEWLINE_STYLE UNIX)
    file(CHMOD "${_compiler}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    set(_compiler_arg "-DCMAKE_CXX_COMPILER=${_compiler}")
    set(_retry "${_forge_build_dir}-retry")
    file(WRITE "${_compiler}.fail" "")
    _forge_expect_retry("${_retry}" FALSE "${_compiler_arg}")
    file(REMOVE "${_compiler}.fail")
    _forge_expect_retry("${_retry}" TRUE "${_compiler_arg}")
    _forge_expect_retry("${_retry}-clean" TRUE "${_compiler_arg}")

    # A scanner that actually ran and failed must not create a fallback
    # cache entry, even when the subsequent compilation succeeds.
    if(EXISTS "${_forge_build_dir}/expect-hit")
        file(WRITE "${_compiler}.fail-scan" "")
        foreach(_pass RANGE 1 2)
            file(REMOVE "${_compiler}.scanned")
            _forge_expect_retry("${_retry}-scan" TRUE "${_compiler_arg}")
            if(NOT EXISTS "${_compiler}.scanned")
                message(FATAL_ERROR "The dependency scan did not run on pass ${_pass}")
            endif()
        endforeach()
        file(STRINGS "${_retry}-scan/CMakeCache.txt" _keys REGEX "^_FORGE_PROBE_DEPS_.*:INTERNAL=.+")
        if(_keys)
            message(FATAL_ERROR "Cached a positive result after a failed scan: ${_keys}")
        endif()
    endif()
endif()

# Match the child binary directory length of a relocated MSVC consumer.
# A probe must still link when a parent assigns a deep build directory.
set(_nested_tree "${_forge_build_dir}-nested")
set(_child "nested build")
string(LENGTH "${_nested_tree}/${_child}" _length)
if(_length LESS 164)
    math(EXPR _padding "164 - ${_length}")
    string(REPEAT x ${_padding} _suffix)
    string(APPEND _child "${_suffix}")
endif()
file(WRITE "${_forge_source_dir}/probe.cmake" "add_subdirectory(nested \"${_child}\")\n")
set(_forge_configure_command ${_base_command} -B "${_nested_tree}"
    "-DCMAKE_CXX_COMPILER=${FORGE_TEST_CXX_COMPILER}")
_forge_configure_fixture(_log)
if(NOT _log MATCHES "Performing Test FORGE_NESTED_PROGRAM - Success")
    message(FATAL_ERROR "Missing successful nested program probe:\n${_log}")
endif()

# Without a dependency scan, only a positive result with a stable outer
# fingerprint can survive. Link checks still clear their own result.
configure_file("${_forge_source_dir}/fallback.cmake" "${_forge_source_dir}/probe.cmake" COPYONLY)
set(_tree "${_forge_build_dir}-fallback")
set(_forge_configure_command ${_base_command} -B "${_tree}"
    "-DCMAKE_CXX_COMPILER=${FORGE_TEST_CXX_COMPILER}")
function(_forge_expect_fallback value expected check)
    file(WRITE "${_headers}/fallback.hpp" "#define FALLBACK ${value}\n")
    _forge_configure_fixture(_log)
    file(READ "${_tree}/answer.txt" _actual)
    set(_ran FALSE)
    if(_log MATCHES "Performing Test FORGE_FALLBACK_OK")
        set(_ran TRUE)
    endif()
    if(NOT _actual STREQUAL expected OR NOT _ran STREQUAL check
            OR NOT _log MATCHES "Performing Test FORGE_FALLBACK_NO"
            OR NOT _log MATCHES "Performing Test FORGE_FALLBACK_LINK")
        message(FATAL_ERROR "Unexpected fallback reconfigure for ${value}:\n${_log}")
    endif()
endfunction()
_forge_expect_fallback(1 TRUE TRUE)
_forge_expect_fallback(1 TRUE FALSE)
_forge_expect_fallback(0 FALSE TRUE)
_forge_expect_fallback(0 FALSE TRUE)
_forge_expect_fallback(1 TRUE TRUE)

# Change one MSVC option variable at a time. The PIC fixture stays on
# the fallback path even with compilers that ignore both variables.
set(_saved_cl "$ENV{CL}")
set(_saved_cl_suffix "$ENV{_CL_}")
set(ENV{CL} "${_saved_cl} /DFORGE_FIXTURE_PREFIX")
_forge_expect_fallback(1 TRUE TRUE)
set(ENV{_CL_} "${_saved_cl_suffix} /DFORGE_FIXTURE_SUFFIX")
_forge_expect_fallback(1 TRUE TRUE)
_forge_expect_fallback(1 TRUE FALSE)
set(ENV{CL} "${_saved_cl}")
set(ENV{_CL_} "${_saved_cl_suffix}")

# Exercise the short and detailed execution checks with the same cache.
file(COPY "${_modules}/probes/ForgeProbeExecutionMarkers.cmake"
     DESTINATION "${_forge_source_dir}")
configure_file("${_forge_source_dir}/markers.cmake" "${_forge_source_dir}/probe.cmake" COPYONLY)
file(WRITE "${_forge_source_dir}/include/version" "// no feature macros\n")
function(_forge_expect_markers expected declarations)
    set(_guard "")
    if(_imported)
        set(_guard "#ifndef FORGE_MARKER_FROM_TARGET\n#error missing target requirement\n#endif\n")
    endif()
    file(WRITE "${_forge_source_dir}/include/execution"
        "${_guard}namespace std { namespace execution { ${declarations} } }\n")
    _forge_configure_fixture(_log)
    file(READ "${_tree}/answer.txt" _actual)
    if(NOT _actual STREQUAL expected)
        message(FATAL_ERROR "Execution markers: expected ${expected}, got ${_actual}")
    endif()
endfunction()

foreach(_imported IN ITEMS OFF ON)
    set(_tree "${FORGE_FINGERPRINT_WORK_DIR}/markers-${_imported}")
    set(_forge_configure_command ${_base_command} -B "${_tree}"
        "-DCMAKE_CXX_COMPILER=${FORGE_TEST_CXX_COMPILER}" "-DMARKER_IMPORTED=${_imported}")
    _forge_expect_markers(absent "")
    _forge_expect_markers(core "struct set_value_t;")
    _forge_expect_markers(absent "")
    _forge_expect_markers(spi "namespace parallel_scheduler_replacement { struct receiver_proxy; }")
    _forge_expect_markers(absent "")
endforeach()
