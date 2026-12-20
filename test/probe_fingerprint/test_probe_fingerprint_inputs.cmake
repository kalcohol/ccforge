if(NOT DEFINED FORGE_FINGERPRINT_MODULE)
    message(FATAL_ERROR "FORGE_FINGERPRINT_MODULE is required")
endif()
if(NOT DEFINED FORGE_FINGERPRINT_WORK_DIR)
    message(FATAL_ERROR "FORGE_FINGERPRINT_WORK_DIR is required")
endif()
include("${FORGE_FINGERPRINT_MODULE}")

set(CMAKE_CXX23_STANDARD_COMPILE_OPTION "-std=forge-strict")
set(CMAKE_CXX23_EXTENSION_COMPILE_OPTION "-std=forge-extended")
set(CMAKE_CXX_EXTENSIONS OFF)
_forge_select_cxx_standard_compile_option(_forge_strict_option 23)
if(NOT _forge_strict_option STREQUAL "-std=forge-strict")
    message(FATAL_ERROR "Probe did not select CMake's strict standard option")
endif()
set(CMAKE_CXX_EXTENSIONS ON)
_forge_select_cxx_standard_compile_option(_forge_extended_option 23)
if(NOT _forge_extended_option STREQUAL "-std=forge-extended")
    message(FATAL_ERROR "Probe did not select CMake's extension standard option")
endif()

function(_forge_require_fingerprint_change description before after)
    if("${before}" STREQUAL "${after}")
        message(FATAL_ERROR "Probe fingerprint ignored ${description}")
    endif()
endfunction()

# Expanding an unrelated variable can itself trigger a policy diagnostic.
function(_forge_unrelated_access name access)
    if(access STREQUAL "READ_ACCESS")
        message(FATAL_ERROR "Probe fingerprint read unrelated variable ${name}")
    endif()
endfunction()
set(FORGE_UNRELATED_SETTING "unrelated")
variable_watch(FORGE_UNRELATED_SETTING _forge_unrelated_access)

# Isolate each additive input so another setting cannot mask its normalization.
function(_forge_check_empty_input variable_name)
    unset(${variable_name})
    unset(${variable_name} CACHE)
    _forge_compute_probe_fingerprint(_undefined 23)
    set(${variable_name} "")
    _forge_compute_probe_fingerprint(_empty 23)
    if(NOT _undefined STREQUAL _empty)
        message(FATAL_ERROR "Unset and empty ${variable_name} changed the probe fingerprint")
    endif()
    set(${variable_name} "forge-nonempty")
    _forge_compute_probe_fingerprint(_nonempty 23)
    _forge_require_fingerprint_change(
        "nonempty ${variable_name}" "${_empty}" "${_nonempty}")
endfunction()
foreach(_input
        CMAKE_REQUIRED_FLAGS CMAKE_REQUIRED_DEFINITIONS CMAKE_REQUIRED_INCLUDES
        CMAKE_REQUIRED_LIBRARIES CMAKE_REQUIRED_LINK_OPTIONS CMAKE_REQUIRED_LINK_DIRECTORIES
        CMAKE_INCLUDE_PATH CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES
        CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES
        CMAKE_CXX_IMPLICIT_LINK_LIBRARIES CMAKE_CXX_STANDARD_LIBRARIES
        CMAKE_CXX_COMPILER_LAUNCHER CMAKE_CXX_LINKER_LAUNCHER
        CMAKE_CONFIGURATION_TYPES CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
        CMAKE_OSX_ARCHITECTURES CMAKE_CXX23_STANDARD_COMPILE_OPTION
        CMAKE_CXX23_EXTENSION_COMPILE_OPTION CMAKE_CXX_FLAGS
        CMAKE_EXE_LINKER_FLAGS CMAKE_STATIC_LINKER_FLAGS
        CMAKE_CXX_FLAGS_FORGE_CUSTOM)
    _forge_check_empty_input("${_input}")
endforeach()

unset(CMAKE_CXX_EXTENSIONS)
_forge_compute_probe_fingerprint(_forge_extensions_undefined 23)
set(CMAKE_CXX_EXTENSIONS OFF)
_forge_compute_probe_fingerprint(_forge_extensions_off 23)
_forge_require_fingerprint_change("unset vs OFF dialect"
    "${_forge_extensions_undefined}" "${_forge_extensions_off}")

set(CMAKE_REQUIRED_DEFINITIONS "ab;c")
_forge_compute_probe_fingerprint(_forge_boundary_a 23)
set(CMAKE_REQUIRED_DEFINITIONS "a;bc")
_forge_compute_probe_fingerprint(_forge_boundary_b 23)
_forge_require_fingerprint_change(
    "list boundaries" "${_forge_boundary_a}" "${_forge_boundary_b}")

set(CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES "/forge/include/one")
_forge_compute_probe_fingerprint(_forge_include_a 23)
set(CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES "/forge/include/two")
_forge_compute_probe_fingerprint(_forge_include_b 23)
_forge_require_fingerprint_change(
    "standard include directories" "${_forge_include_a}" "${_forge_include_b}")

set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0")
_forge_compute_probe_fingerprint(_forge_osx_target_a 23)
set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0")
_forge_compute_probe_fingerprint(_forge_osx_target_b 23)
_forge_require_fingerprint_change(
    "macOS deployment target"
    "${_forge_osx_target_a}" "${_forge_osx_target_b}")

set(CMAKE_OSX_SYSROOT "/forge/macos-sdk/one")
_forge_compute_probe_fingerprint(_forge_osx_sysroot_a 23)
set(CMAKE_OSX_SYSROOT "/forge/macos-sdk/two")
_forge_compute_probe_fingerprint(_forge_osx_sysroot_b 23)
_forge_require_fingerprint_change(
    "macOS SDK root"
    "${_forge_osx_sysroot_a}" "${_forge_osx_sysroot_b}")

# The compiler may use environment defaults when CMake leaves these empty.
function(_forge_check_darwin_environment name)
    set(CMAKE_SYSTEM_NAME Darwin)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "")
    set(CMAKE_OSX_SYSROOT "")
    set(_original "$ENV{${name}}")
    set(ENV{${name}} "first")
    _forge_compute_probe_fingerprint(_before 23)
    set(ENV{${name}} "second")
    _forge_compute_probe_fingerprint(_after 23)
    set(ENV{${name}} "${_original}")
    _forge_require_fingerprint_change("${name}" "${_before}" "${_after}")
endfunction()
_forge_check_darwin_environment(MACOSX_DEPLOYMENT_TARGET)
_forge_check_darwin_environment(SDKROOT)

set(CMAKE_CXX_COMPILER_LAUNCHER "launcher-a;--flag")
_forge_compute_probe_fingerprint(_forge_launcher_a 23)
set(CMAKE_CXX_COMPILER_LAUNCHER "launcher-b;--flag")
_forge_compute_probe_fingerprint(_forge_launcher_b 23)
_forge_require_fingerprint_change(
    "compiler launcher" "${_forge_launcher_a}" "${_forge_launcher_b}")

set(CMAKE_CONFIGURATION_TYPES "Profile")
set(CMAKE_CXX_FLAGS_PROFILE "-DFORGE_PROFILE=1")
_forge_compute_probe_fingerprint(_forge_config_a 23)
set(CMAKE_CXX_FLAGS_PROFILE "-DFORGE_PROFILE=2")
_forge_compute_probe_fingerprint(_forge_config_b 23)
_forge_require_fingerprint_change(
    "custom configuration flags" "${_forge_config_a}" "${_forge_config_b}")

set(CMAKE_REQUIRED_LINK_DIRECTORIES "/forge/link/one;/forge/link/common")
_forge_compute_probe_fingerprint(_forge_link_a 23)
set(CMAKE_REQUIRED_LINK_DIRECTORIES "/forge/link/two;/forge/link/common")
_forge_compute_probe_fingerprint(_forge_link_b 23)
_forge_require_fingerprint_change(
    "required link directories" "${_forge_link_a}" "${_forge_link_b}")

set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES FORGE_B03_PLATFORM_INPUT)
set(FORGE_B03_PLATFORM_INPUT platform-a)
_forge_compute_probe_fingerprint(_forge_platform_a 23)
set(FORGE_B03_PLATFORM_INPUT platform-b)
_forge_compute_probe_fingerprint(_forge_platform_b 23)
_forge_require_fingerprint_change(
    "try-compile platform variable values"
    "${_forge_platform_a}" "${_forge_platform_b}")

set(CMAKE_CXX_STANDARD_REQUIRED OFF)
_forge_compute_probe_fingerprint(_forge_standard_required_a 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
_forge_compute_probe_fingerprint(_forge_standard_required_b 23)
_forge_require_fingerprint_change(
    "required language standard"
    "${_forge_standard_required_a}" "${_forge_standard_required_b}")

set(CMAKE_TRY_COMPILE_NO_PLATFORM_VARIABLES OFF)
_forge_compute_probe_fingerprint(_forge_platform_forwarding_a 23)
set(CMAKE_TRY_COMPILE_NO_PLATFORM_VARIABLES ON)
_forge_compute_probe_fingerprint(_forge_platform_forwarding_b 23)
_forge_require_fingerprint_change(
    "try-compile platform forwarding"
    "${_forge_platform_forwarding_a}" "${_forge_platform_forwarding_b}")

set(CMAKE_LINKER_TYPE DEFAULT)
_forge_compute_probe_fingerprint(_forge_linker_type_a 23)
set(CMAKE_LINKER_TYPE SYSTEM)
_forge_compute_probe_fingerprint(_forge_linker_type_b 23)
_forge_require_fingerprint_change(
    "linker type" "${_forge_linker_type_a}" "${_forge_linker_type_b}")

set(CMAKE_CXX23_STANDARD_COMPILE_OPTION "-std=forge-a")
_forge_compute_probe_fingerprint(_forge_standard_option_a 23)
set(CMAKE_CXX23_STANDARD_COMPILE_OPTION "-std=forge-b")
_forge_compute_probe_fingerprint(_forge_standard_option_b 23)
_forge_require_fingerprint_change(
    "language-standard option"
    "${_forge_standard_option_a}" "${_forge_standard_option_b}")

file(REMOVE_RECURSE "${FORGE_FINGERPRINT_WORK_DIR}")
file(MAKE_DIRECTORY "${FORGE_FINGERPRINT_WORK_DIR}")
set(CMAKE_TOOLCHAIN_FILE
    "${FORGE_FINGERPRINT_WORK_DIR}/forge-b03-toolchain.cmake")
file(WRITE "${CMAKE_TOOLCHAIN_FILE}" "set(FORGE_B03_TOOLCHAIN revision-a)\n")
_forge_compute_probe_fingerprint(_forge_toolchain_a 23)
file(WRITE "${CMAKE_TOOLCHAIN_FILE}" "set(FORGE_B03_TOOLCHAIN revision-b)\n")
_forge_compute_probe_fingerprint(_forge_toolchain_b 23)
_forge_require_fingerprint_change(
    "same-path toolchain content" "${_forge_toolchain_a}" "${_forge_toolchain_b}")

set(_forge_fragment_header_name "forge-fragment-only.hpp")
set(_forge_fragment "${FORGE_FINGERPRINT_WORK_DIR}/probe-fragment.cmake")
set(_forge_fragment_header
    "${FORGE_FINGERPRINT_WORK_DIR}/${_forge_fragment_header_name}")
file(WRITE "${_forge_fragment}" "#include <${_forge_fragment_header_name}>\n")
set(CMAKE_REQUIRED_INCLUDES "${FORGE_FINGERPRINT_WORK_DIR}")
file(WRITE "${_forge_fragment_header}" "#define FORGE_FRAGMENT_REVISION 1\n")
_forge_compute_probe_fingerprint(_forge_fragment_a 23 "${_forge_fragment}")
file(WRITE "${_forge_fragment_header}" "#define FORGE_FRAGMENT_REVISION 2\n")
_forge_compute_probe_fingerprint(_forge_fragment_b 23 "${_forge_fragment}")
_forge_require_fingerprint_change(
    "same-path header included only by a probe fragment"
    "${_forge_fragment_a}" "${_forge_fragment_b}")
_forge_compute_probe_fingerprint(_forge_fragment_stable 23 "${_forge_fragment}")
if(NOT _forge_fragment_stable STREQUAL _forge_fragment_b)
    message(FATAL_ERROR "Unchanged fragment dependencies invalidated the fingerprint")
endif()

# A flag can expose a second candidate for the same header as a required
# include directory. Even the later candidate must invalidate a cached result.
function(_forge_check_flag_candidate flag)
    set(_root "${FORGE_FINGERPRINT_WORK_DIR}/second root")
    file(MAKE_DIRECTORY "${_root}")
    set(CMAKE_CXX_FLAGS_PROFILE "\"${flag}${_root}\"")
    file(WRITE "${_root}/${_forge_fragment_header_name}" "// first revision\n")
    _forge_compute_probe_fingerprint(_first 23 "${_forge_fragment}")
    file(WRITE "${_root}/${_forge_fragment_header_name}" "// second revision\n")
    _forge_compute_probe_fingerprint(_second 23 "${_forge_fragment}")
    _forge_require_fingerprint_change(
        "same-name header from ${flag}" "${_first}" "${_second}")
endfunction()
foreach(_flag IN ITEMS -isystem= -iquote -idirafter= -imsvc)
    _forge_check_flag_candidate("${_flag}")
endforeach()

set(FORGE_B03_FAILED "" CACHE INTERNAL "failed fixture" FORCE)
set(FORGE_B03_PASSED 1 CACHE INTERNAL "passed fixture" FORCE)
set(FORGE_B03_FINGERPRINT stable CACHE INTERNAL "fixture fingerprint" FORCE)
_forge_refresh_probe_cache(
    FORGE_B03_FINGERPRINT stable FORGE_B03_FAILED FORGE_B03_PASSED)
get_property(_forge_failed_cached CACHE FORGE_B03_FAILED PROPERTY TYPE SET)
get_property(_forge_passed_cached CACHE FORGE_B03_PASSED PROPERTY TYPE SET)
if(_forge_failed_cached)
    message(FATAL_ERROR "A failed probe remained cached")
endif()
if(NOT _forge_passed_cached)
    message(FATAL_ERROR "A stable successful probe was unnecessarily invalidated")
endif()

_forge_refresh_probe_cache(
    FORGE_B03_FINGERPRINT changed FORGE_B03_PASSED)
get_property(_forge_passed_cached CACHE FORGE_B03_PASSED PROPERTY TYPE SET)
if(_forge_passed_cached)
    message(FATAL_ERROR "A fingerprint change did not invalidate a successful probe")
endif()

function(_forge_check_configuration_case case)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DCASE=${case}"
            -P "${CMAKE_CURRENT_LIST_DIR}/test_configuration_inputs.cmake"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(ARGN)
        if(NOT _result STREQUAL "1"
                OR NOT _err MATCHES "CC Forge configuration changed after first inclusion:")
            message(FATAL_ERROR "Expected a configuration conflict for ${case}:\n${_out}${_err}")
        endif()
        string(REGEX MATCHALL "\n +[^ \n]+: '[^'\n]*' -> '[^'\n]*'" _changes "${_err}")
        string(REGEX REPLACE "\n +" "" _changes "${_changes}")
        if(NOT "${_changes}" STREQUAL "${ARGN}")
            message(FATAL_ERROR "Wrong configuration changes for ${case}:\n${_err}")
        endif()
    elseif(NOT _result STREQUAL "0")
        message(FATAL_ERROR "Configuration control ${case} failed:\n${_out}${_err}")
    endif()
endfunction()

_forge_check_configuration_case(same_full)
_forge_check_configuration_case(same_standard_only)
_forge_check_configuration_case(different_provider_source
    "_FORGE_PROVIDER_SOURCE_DIR: 'defined:first/src' -> 'defined:second/src'")
_forge_check_configuration_case(different_full
    "FORGE_ENABLE_FORGE_RUNTIME: 'defined:ON' -> 'defined:OFF'"
    "FORGE_FORCE_SIMD_BACKPORT: 'defined:OFF' -> 'defined:ON'")
_forge_check_configuration_case(different_local_io
    "FORGE_ENABLE_FORGE_IO: 'defined:OFF' -> 'defined:AUTO'"
    "FORGE_ENABLE_FORGE_IO_URING: 'defined:OFF' -> 'defined:AUTO'")
_forge_check_configuration_case(different_mode_off
    "FORGE_ENABLE_EXTENSIONS: 'defined:ON' -> 'defined:OFF'")
_forge_check_configuration_case(different_mode_on
    "FORGE_ENABLE_EXTENSIONS: 'defined:OFF' -> 'defined:ON'")

# Only positive evidence of a C++ rejection is reusable. Include diagnostics
# for compilers that are absent on this host.
get_filename_component(_modules "${FORGE_FINGERPRINT_MODULE}" DIRECTORY)
include("${_modules}/probes/ForgeProbeDependencies.cmake")
function(_forge_expect_rejection compiler expected diagnostic)
    set(CMAKE_CXX_COMPILER_ID "${compiler}")
    _forge_language_rejection(_answer "#error feature missing" "${diagnostic}")
    if(NOT _answer STREQUAL expected)
        message(FATAL_ERROR "Unexpected rejection classification for ${diagnostic}")
    endif()
endfunction()
_forge_expect_rejection(GNU TRUE "src.cxx:1:1: error: #error feature missing")
_forge_expect_rejection(Clang TRUE "src.cxx:1:2: error: feature missing")
_forge_expect_rejection(Clang TRUE "src.cxx:9:1: error: no matching function for call to 'wait'")
_forge_expect_rejection(MSVC TRUE "src.cxx(4): error C2039: no such member")
_forge_expect_rejection(GNU FALSE "src.cxx:1:1: fatal error: error writing temporary file")
_forge_expect_rejection(Clang FALSE "src.cxx:1:2: error: cannot open output file")
_forge_expect_rejection(MSVC FALSE "src.cxx(2): fatal error C1083: cannot open file")
_forge_expect_rejection(GNU FALSE "src.cxx:1:1: error: #error another diagnostic")
_forge_expect_rejection(GNU FALSE "other.hpp:7:8: error: static assertion failed")
