# Backport feature probes for forge.cmake.
#
# This file expects the standard-header target to already exist. Set
# FORGE_BACKPORT_TARGET before including this file. It sets:
#   FORGE_NEEDS_BACKPORT
# and publishes FORGE_HAS_NATIVE_* / FORGE_FORCE_* definitions on that target.

include(CheckCXXSourceCompiles)
include("${CMAKE_CURRENT_LIST_DIR}/ForgeProbeFingerprint.cmake")

set(FORGE_NEEDS_BACKPORT FALSE)

if(NOT DEFINED FORGE_BACKPORT_TARGET)
    message(FATAL_ERROR "CC Forge: set FORGE_BACKPORT_TARGET before including ForgeBackportProbes.cmake")
endif()
if(NOT TARGET ${FORGE_BACKPORT_TARGET})
    message(FATAL_ERROR "CC Forge: FORGE_BACKPORT_TARGET '${FORGE_BACKPORT_TARGET}' does not exist")
endif()

# Probe at the SAME language standard the consumer compiles with. Detecting a
# C++26 feature that is only reachable under -std=c++26 is meaningless if the
# project itself builds at C++23, so native presence must be judged at the build
# standard, not the compiler max.
if(DEFINED CMAKE_CXX_STANDARD)
    set(_forge_std "${CMAKE_CXX_STANDARD}")
else()
    set(_forge_std 23)
endif()

_forge_collect_backport_probe_sources(_forge_modular_probe_sources)
_forge_compute_probe_fingerprint(
    _forge_probe_fingerprint "${_forge_std}" ${_forge_modular_probe_sources})
_forge_refresh_probe_cache(
    FORGE_BACKPORT_PROBE_FINGERPRINT "${_forge_probe_fingerprint}"
    FORGE_SIMD_FULL
    FORGE_SIMD_PARTIAL_MACRO
    FORGE_SIMD_PARTIAL_VEC
    FORGE_SIMD_PARTIAL_MASK
    FORGE_SENDERS_FULL
    FORGE_SENDERS_PARTIAL_MACRO
    FORGE_SENDERS_PARTIAL_FACTORY
    FORGE_SENDERS_PARTIAL_SET_VALUE
    FORGE_SENDERS_PARTIAL_SET_ERROR
    FORGE_SENDERS_PARTIAL_SET_STOPPED
    FORGE_SENDERS_PARTIAL_CONNECT
    FORGE_SENDERS_PARTIAL_START
    FORGE_SENDERS_PARTIAL_GET_ENV
    FORGE_SENDERS_PARTIAL_GET_SCHEDULER_ALLOCATOR
    FORGE_SENDERS_PARTIAL_GET_SCHEDULER_ALLOCATOR_TYPE
    FORGE_SENDERS_PARTIAL_AWAIT_ADAPTOR
    FORGE_SENDERS_PARTIAL_AS_AWAITABLE
    FORGE_SENDERS_PARTIAL_SCHEDULE_FROM
    FORGE_SENDERS_PARTIAL_TRANSFORM_SENDER
    FORGE_SENDERS_PARTIAL_APPLY_SENDER
    FORGE_SENDERS_PARTIAL_SENDER_MARKER
    FORGE_SENDERS_PARTIAL_SCHEDULER_MARKER
    FORGE_SENDERS_PARTIAL_RECEIVER_MARKER
    FORGE_SENDERS_PARTIAL_OPERATION_MARKER
    FORGE_SENDERS_PARTIAL
    FORGE_TASK_PARTIAL_MACRO
    FORGE_TASK_PARTIAL_TASK
    FORGE_TASK_PARTIAL_TASK_SCHEDULER
    FORGE_TASK_PARTIAL_WITH_ERROR
    FORGE_TASK_FULL_SURFACE
    FORGE_TASK_FULL_ALLOCATOR_START
    FORGE_PARALLEL_SCHEDULER_PARTIAL_MACRO
    FORGE_PARALLEL_SCHEDULER_PARTIAL_TYPE
    FORGE_PARALLEL_SCHEDULER_PARTIAL_GETTER
    FORGE_PARALLEL_SPI_PARTIAL_RECEIVER_PROXY
    FORGE_PARALLEL_SPI_PARTIAL_BULK_ITEM_RECEIVER_PROXY
    FORGE_PARALLEL_SPI_PARTIAL_BACKEND
    FORGE_PARALLEL_SPI_PARTIAL_QUERY
    FORGE_CONSTANT_WRAPPER_FULL
    FORGE_CONSTANT_WRAPPER_PARTIAL
    FORGE_SATURATION_ARITHMETIC_FULL
    FORGE_SATURATION_ARITHMETIC_ABSENT
    FORGE_FUNCTION_REF_PARTIAL
    FORGE_FUNCTION_REF_COMMON
    FORGE_FUNCTION_REF_ASSIGNMENT
    FORGE_FUNCTION_REF_INVOKE_R
    FORGE_BASE_MDSPAN_AVAILABLE
    FORGE_DIMS_FULL
    FORGE_DIMS_PARTIAL
    FORGE_IS_SUFFICIENTLY_ALIGNED_FULL
    FORGE_IS_SUFFICIENTLY_ALIGNED_PARTIAL
    FORGE_ALIGNED_ACCESSOR_FULL
    FORGE_ALIGNED_ACCESSOR_PARTIAL
    FORGE_MDSPAN_PADDED_LAYOUTS_FULL
    FORGE_MDSPAN_PADDED_LAYOUTS_PARTIAL_LEFT
    FORGE_MDSPAN_PADDED_LAYOUTS_PARTIAL_RIGHT
    FORGE_SUBMDSPAN_FULL
    FORGE_SUBMDSPAN_PARTIAL_MACRO
    FORGE_SUBMDSPAN_PARTIAL_CURRENT
    FORGE_SUBMDSPAN_PARTIAL_LEGACY
    FORGE_SUBMDSPAN_PARTIAL_MAPPING_RESULT
    FORGE_SUBMDSPAN_PARTIAL_FUNCTION
    FORGE_LINALG_FULL
    FORGE_LINALG_PARTIAL_MACRO
    FORGE_LINALG_PARTIAL_SETUP
    FORGE_LINALG_PARTIAL_TAG
    FORGE_LINALG_PARTIAL_LAYOUT
    FORGE_LINALG_PARTIAL_MATRIX_PRODUCT
    FORGE_HIVE_FULL
    FORGE_HIVE_PARTIAL_MACRO
    FORGE_HIVE_PARTIAL_LIMITS
    FORGE_HIVE_PARTIAL_TEMPLATE
    FORGE_HIVE_PARTIAL_PMR
    FORGE_OPTIONAL_REF_FULL
    FORGE_OPTIONAL_REF_PARTIAL_MACRO
    FORGE_OPTIONAL_REF_PARTIAL_TYPE
    FORGE_BASE_OPTIONAL_AVAILABLE
    FORGE_RANGES_AS_INPUT_SURFACE
    FORGE_RANGES_AS_INPUT_FULL
    FORGE_RANGES_AS_INPUT_ABSENT
    FORGE_RANGES_CONCAT_SURFACE
    FORGE_RANGES_CONCAT_FULL
    FORGE_RANGES_CONCAT_ABSENT
    FORGE_RANGES_AS_INPUT_CLOSURE
    FORGE_INPLACE_VECTOR_FULL
    FORGE_INPLACE_VECTOR_PARTIAL_MACRO
    FORGE_INPLACE_VECTOR_PARTIAL_TEMPLATE
    FORGE_INPLACE_VECTOR_NATIVE_OPTIONAL_READY
    FORGE_INPLACE_VECTOR_FROM_RANGE
    FORGE_INDIRECT_SURFACE
    FORGE_INDIRECT_MOVE
    FORGE_INDIRECT_PARTIAL_MACRO
    FORGE_INDIRECT_PARTIAL_TEMPLATE
    FORGE_INDIRECT_PARTIAL_PMR
    FORGE_POLYMORPHIC_FULL
    FORGE_POLYMORPHIC_PARTIAL_MACRO
    FORGE_POLYMORPHIC_PARTIAL_TEMPLATE
    FORGE_POLYMORPHIC_PARTIAL_PMR)

set(_forge_saved_required_flags "${CMAKE_REQUIRED_FLAGS}")
_forge_select_cxx_standard_compile_option(
    _forge_standard_option "${_forge_std}")
if("${_forge_standard_option}" STREQUAL "" AND MSVC)
    if(_forge_std GREATER_EQUAL 23)
        # MSVC versions that provide C++23 through CMake may expose it only
        # through /std:c++latest; /std:c++23 is not a portable MSVC option.
        set(_forge_standard_option "/std:c++latest")
    else()
        set(_forge_standard_option "/std:c++${_forge_std}")
    endif()
endif()
if(NOT "${_forge_standard_option}" STREQUAL "")
    set(CMAKE_REQUIRED_FLAGS
        "${CMAKE_REQUIRED_FLAGS} ${_forge_standard_option}")
endif()
if(MSVC)
    set(CMAKE_REQUIRED_FLAGS "${CMAKE_REQUIRED_FLAGS} /Zc:__cplusplus")
endif()
unset(_forge_standard_option)

# Three-state decision helper for each backportable feature.
#
#   full    = the COMPLETE required API surface compiles natively
#   partial = ANY trace of a native implementation is present
#
#   full             -> native is complete: stand aside, signal the wrapper.
#   !full && partial -> native is incomplete: stand aside anyway to avoid
#                       injecting the backport on top of partial native
#                       declarations in namespace std (ODR violation), and warn.
#   !full && !partial -> no native at all: inject the backport.
#
# For a feature that supports it, FORGE_FORCE_<F>_BACKPORT overrides the
# decision and forces injection (UB-prone on a partial-native toolchain;
# used only for testing/diagnosis). Pass NO_FORCE for the other features.
macro(_forge_decide _disp _suffix _full _partial)
    if(NOT "${ARGN}" STREQUAL "NO_FORCE" AND FORGE_FORCE_${_suffix}_BACKPORT)
        set(FORGE_NEEDS_BACKPORT TRUE)
        target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE FORGE_FORCE_${_suffix}_BACKPORT=1)
        message(STATUS "CC Forge probe: ${_suffix}=FORCED")
        message(WARNING "CC Forge: ${_disp} backport FORCED on (FORGE_FORCE_${_suffix}_BACKPORT=ON); injecting on top of any native implementation risks ODR violations")
    elseif(${_full})
        target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE FORGE_HAS_NATIVE_${_suffix}=1)
        message(STATUS "CC Forge probe: ${_suffix}=COMPLETE")
        message(STATUS "CC Forge: ${_disp} native support detected - backport disabled")
    elseif(${_partial})
        target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE FORGE_HAS_NATIVE_${_suffix}=1)
        message(STATUS "CC Forge probe: ${_suffix}=PARTIAL")
        set(_forge_force_warning "")
        if(NOT "${ARGN}" STREQUAL "NO_FORCE")
            set(_forge_force_warning " FORGE_FORCE_${_suffix}_BACKPORT remains a diagnostic-only switch and may fail to compile or violate the ODR on this toolchain.")
        endif()
        message(WARNING "CC Forge: ${_disp} native support is present but INCOMPLETE in C++${_forge_std} mode; Forge stands aside to avoid ODR conflicts. Wait for the toolchain to finish it or select a language mode where these declarations are absent.${_forge_force_warning}")
        unset(_forge_force_warning)
    else()
        set(FORGE_NEEDS_BACKPORT TRUE)
        message(STATUS "CC Forge probe: ${_suffix}=BACKPORT")
        message(STATUS "CC Forge: ${_disp} backport enabled")
    endif()
endmacro()

option(FORGE_FORCE_SIMD_BACKPORT "Force the std::simd backport even if (partial) native support exists" OFF)
option(FORGE_FORCE_SENDERS_BACKPORT "Force the std::execution backport even if (partial) native support exists" OFF)
option(FORGE_FORCE_CONSTANT_WRAPPER_BACKPORT "Force the std::constant_wrapper backport even if (partial) native support exists" OFF)
option(FORGE_FORCE_MDSPAN_PADDED_LAYOUTS_BACKPORT "Force the std::mdspan padded-layout backport even if (partial) native support exists" OFF)
option(FORGE_FORCE_SUBMDSPAN_BACKPORT "Force the std::submdspan backport even if (partial) native support exists" OFF)
option(FORGE_FORCE_LINALG_BACKPORT "Force the std::linalg backport even if (partial) native support exists" OFF)
option(FORGE_FORCE_HIVE_BACKPORT "Force the std::hive backport even if (partial) native support exists" OFF)

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeSimd.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeExecution.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeConstantWrapper.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeFunctionRef.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeSaturationArithmetic.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeHive.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeOptionalRef.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeRangesAsInput.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeRangesConcat.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeInplaceVector.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeMemory.cmake")

# The mdspan-dependent backports extend a toolchain-provided base <mdspan>;
# CC Forge does not ship the C++23 mdspan foundation itself.
check_cxx_source_compiles("
    #include <mdspan>
    int main() {
        int data[1]{};
        std::mdspan<int, std::extents<int, 1>> view(data);
        return view[0];
    }
" FORGE_BASE_MDSPAN_AVAILABLE)

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeAlignment.cmake")

if(FORGE_BASE_MDSPAN_AVAILABLE)
    include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeMdspanPadded.cmake")

    include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeSubmdspan.cmake")

    include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeLinalg.cmake")
else()
    target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE
        FORGE_NO_BASE_MDSPAN=1)
    message(STATUS "CC Forge probe: MDSPAN_BASE=UNAVAILABLE")
    message(STATUS "CC Forge probe: MDSPAN_PADDED_LAYOUTS=UNAVAILABLE")
    message(STATUS "CC Forge probe: SUBMDSPAN=UNAVAILABLE")
    message(STATUS "CC Forge probe: LINALG=UNAVAILABLE")
    message(WARNING "CC Forge: the configured standard library has no usable base <mdspan>; padded layouts, submdspan, and linalg backports are unavailable")
endif()

set(CMAKE_REQUIRED_FLAGS "${_forge_saved_required_flags}")
