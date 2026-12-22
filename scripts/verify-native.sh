#!/usr/bin/env bash
#
# verify-native.sh — exercise Forge's "seamless injection / stand-aside" handshake
# across toolchains, using rootless podman (--userns=keep-id so the bind-mounted
# repo stays writable as the host user).
#
# Usage:
#   scripts/verify-native.sh [target ...]
#
# Targets:
#   gcc16   GCC 16 container, -std=c++26. Verifies partial-native stand-aside
#           for std::simd, padded mdspan layouts, and std::constant_wrapper,
#           plus complete std::submdspan handoff and the std::hive backport.
#           Runs linalg against native padded layouts and submdspan.
#           Also runs the SIMD-only suite
#           at -std=c++23, where a declaration-free <simd> selects the backport.
#   llvm    LLVM/libc++ container, -std=c++26. Backports inject where libc++ lacks
#           native support; full suite must pass (regression on the inject path).
#   zig     Zig container. Backport inject path (native x86_64).
#   local   Host toolchain (no container), -std=c++23 baseline regression.
#   gcc16-slim
#           GCC 16 C++26 probe assertions and the combined native handoff TU.
#   gcc-exec
#           GCC 16 container, -std=c++26. Execution and forge utility tests
#           on libstdc++ without SIMD test probes.
#   gcc-exec23
#           The same GCC execution and Forge suite at the C++23 floor, with
#           optimization enabled and assertions retained (-O2 -UNDEBUG).
#   tsan    LLVM/libc++ container, -std=c++26 + -fsanitize=thread. Runs the
#           execution + forge utility subsets under ThreadSanitizer
#           (data-race / deadlock check).
#   asan    LLVM/libc++ container, -std=c++26 + -fsanitize=address,undefined.
#           Runs the execution + forge utility + Hive subsets and focused SIMD
#           memory/operator/math/bit tests under ASan+UBSan.
#   preflight-llvm, preflight-gcc16, preflight-zig
#           Focused execution adaptor and bulk checks for development.
#   preflight-probes
#           LLVM C++26: compare serial and parallel SIMD and submdspan test configurations.
#   all     gcc16-slim + llvm + zig + local + gcc-exec + gcc-exec23 + tsan + asan (default).
#
# FORGE_FIXTURE_JOBS sets the parallelism for independent nested CMake tests
# in full suites (default: 4). FORGE_BUILD_JOBS optionally limits cmake --build.
# FORGE_TIMING_FILE optionally records phase timings (one file per lane).
#
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO_ROOT}"
source "${REPO_ROOT}/scripts/lib/io-uring-gate-config.sh"
source "${REPO_ROOT}/scripts/lib/verification-run.sh"
forge_prepare_run

PODMAN="${PODMAN:-podman}"
LOG_DIR="${REPO_ROOT}/build/verify-logs"
mkdir -p "${LOG_DIR}"

log()  { printf '\033[1;34m[verify]\033[0m %s\n' "$*"; }
fail() { printf '\033[1;31m[FAIL]\033[0m %s\n' "$*" >&2; exit 1; }
ok()   { printf '\033[1;32m[ok]\033[0m %s\n' "$*"; }

should_run_io_uring_gate() {
    local build_dir="$1"
    local binary="${build_dir}/test/forge/test_forge_io_uring_context"
    if forge_io_uring_config_has "${build_dir}" backend=ON; then
        [[ -x "${binary}" ]] || fail "missing configured io_uring test binary: ${binary}"
    elif ! forge_io_uring_config_has "${build_dir}" backend=OFF; then
        fail "missing or invalid io_uring configuration marker in ${build_dir}"
    fi
    [[ -x "${binary}" ]]
}

build_image() {
    local tag="$1" containerfile="$2"
    log "building image ${tag} from ${containerfile}"
    forge_build_image "${tag#forge-}" "${tag}" "${containerfile}"
}

run_ctest_suite() {
    local builddir="$1" fixture_jobs="$2"
    local fixture_label='^forge_fixture_parallel$'
    forge_timed "${builddir##*/}" test ctest --test-dir "${builddir}" --output-on-failure -LE "${fixture_label}" -j1
    forge_timed "${builddir##*/}" fixtures ctest --test-dir "${builddir}" --output-on-failure -L "${fixture_label}" \
        -j "${fixture_jobs}" --no-tests=ignore
}

# Configure + build + test inside a container.
container_run() {
    local tag="$1" builddir="$2" std="$3"
    shift 3
    # Reuse the host suite runner inside the container and pass its job limit.
    forge_run_container \
        -v "${REPO_ROOT}:/src:Z" \
        -w /src \
        "${tag}" \
        bash -lc "$(declare -f run_ctest_suite)"'
            set -euo pipefail
            source scripts/lib/verification-run.sh
            builddir="$1"
            std="$2"
            FORGE_FIXTURE_JOBS="$3"
            shift 3
            if [[ "${builddir}" == build/zig ]]; then forge_zig_limits; fi
            rm -rf "${builddir}"
            forge_configure "${builddir##*/}" -S . -B "${builddir}" -G Ninja \
                  -DCMAKE_BUILD_TYPE=Debug \
                  -DCMAKE_CXX_STANDARD="${std}" \
                  -DFORGE_BUILD_TESTS=ON \
                  "$@"
            forge_timed "${builddir##*/}" build cmake --build "${builddir}"
            run_ctest_suite "${builddir}" "${FORGE_FIXTURE_JOBS}"
        ' bash "${builddir}" "${std}" "${FORGE_FIXTURE_JOBS:-4}" "$@"
}

FORGE_EXECUTION_AND_FORGE_TEST_ARGS=(
    -DFORGE_BUILD_EXAMPLES=OFF
    -DFORGE_TEST_ENABLE_INDIRECT=OFF
    -DFORGE_TEST_ENABLE_POLYMORPHIC=OFF
    -DFORGE_TEST_ENABLE_SATURATION_ARITHMETIC=OFF
    -DFORGE_TEST_ENABLE_OPTIONAL_REF=OFF
    -DFORGE_TEST_ENABLE_INPLACE_VECTOR=OFF
    -DFORGE_TEST_ENABLE_RANGES_AS_INPUT=OFF
    -DFORGE_TEST_ENABLE_RANGES_INDICES=OFF
    -DFORGE_TEST_ENABLE_RANGES_CACHE_LATEST=OFF
    -DFORGE_TEST_ENABLE_RANGES_CONCAT=OFF
    -DFORGE_TEST_ENABLE_HIVE=OFF
    -DFORGE_TEST_ENABLE_EXECUTION=ON
    -DFORGE_TEST_ENABLE_SIMD=OFF
    -DFORGE_TEST_ENABLE_CONSTANT_WRAPPER=OFF
    -DFORGE_TEST_ENABLE_FUNCTION_REF=OFF
    -DFORGE_TEST_ENABLE_UNIQUE_RESOURCE=OFF
    -DFORGE_TEST_ENABLE_SUBMDSPAN=OFF
    -DFORGE_TEST_ENABLE_LINALG=OFF
    -DFORGE_TEST_ENABLE_FORGE=ON
    -DFORGE_TEST_ENABLE_NATIVE_HANDOFF=OFF
)

FORGE_NATIVE_HANDOFF_ONLY_TEST_ARGS=(
    -DFORGE_BUILD_EXAMPLES=OFF
    -DFORGE_TEST_ENABLE_INDIRECT=ON
    -DFORGE_TEST_ENABLE_POLYMORPHIC=ON
    -DFORGE_TEST_ENABLE_SATURATION_ARITHMETIC=ON
    -DFORGE_TEST_ENABLE_OPTIONAL_REF=ON
    -DFORGE_TEST_ENABLE_INPLACE_VECTOR=ON
    -DFORGE_TEST_ENABLE_RANGES_AS_INPUT=ON
    -DFORGE_TEST_ENABLE_RANGES_INDICES=ON
    -DFORGE_TEST_ENABLE_RANGES_CACHE_LATEST=ON
    -DFORGE_TEST_ENABLE_RANGES_CONCAT=ON
    -DFORGE_TEST_ENABLE_HIVE=ON
    -DFORGE_TEST_ENABLE_EXECUTION=OFF
    -DFORGE_TEST_ENABLE_SIMD=OFF
    -DFORGE_TEST_ENABLE_CONSTANT_WRAPPER=ON
    -DFORGE_TEST_ENABLE_FUNCTION_REF=ON
    -DFORGE_TEST_ENABLE_UNIQUE_RESOURCE=OFF
    -DFORGE_TEST_ENABLE_SUBMDSPAN=ON
    -DFORGE_TEST_ENABLE_LINALG=ON
    -DFORGE_TEST_ENABLE_FORGE=OFF
    -DFORGE_TEST_ENABLE_NATIVE_HANDOFF=ON
)

FORGE_SIMD_ONLY_TEST_ARGS=(
    -DFORGE_BUILD_EXAMPLES=OFF
    -DFORGE_TEST_ENABLE_INDIRECT=OFF
    -DFORGE_TEST_ENABLE_POLYMORPHIC=OFF
    -DFORGE_TEST_ENABLE_SATURATION_ARITHMETIC=OFF
    -DFORGE_TEST_ENABLE_OPTIONAL_REF=OFF
    -DFORGE_TEST_ENABLE_INPLACE_VECTOR=OFF
    -DFORGE_TEST_ENABLE_RANGES_AS_INPUT=OFF
    -DFORGE_TEST_ENABLE_RANGES_INDICES=OFF
    -DFORGE_TEST_ENABLE_RANGES_CACHE_LATEST=OFF
    -DFORGE_TEST_ENABLE_RANGES_CONCAT=OFF
    -DFORGE_TEST_ENABLE_HIVE=OFF
    -DFORGE_TEST_ENABLE_EXECUTION=OFF
    -DFORGE_TEST_ENABLE_SIMD=ON
    -DFORGE_TEST_ENABLE_CONSTANT_WRAPPER=OFF
    -DFORGE_TEST_ENABLE_FUNCTION_REF=OFF
    -DFORGE_TEST_ENABLE_UNIQUE_RESOURCE=OFF
    -DFORGE_TEST_ENABLE_SUBMDSPAN=OFF
    -DFORGE_TEST_ENABLE_LINALG=OFF
    -DFORGE_TEST_ENABLE_FORGE=OFF
    -DFORGE_TEST_ENABLE_NATIVE_HANDOFF=OFF
)

# Assert the cmake configure log shows complete native support.
assert_complete_stands_aside() {
    local logfile="$1" feature="$2" probe="$3"
    if grep -q "CC Forge probe: ${probe}=BACKPORT" "${logfile}"; then
        fail "${feature}: backport was INJECTED — expected complete native support on this toolchain (ODR risk). See ${logfile}"
    fi
    if grep -q "CC Forge probe: ${probe}=PARTIAL" "${logfile}"; then
        fail "${feature}: native support regressed from complete to partial. See ${logfile}"
    fi
    if grep -q "CC Forge probe: ${probe}=COMPLETE" "${logfile}"; then
        ok "${feature}: Forge stood aside for complete native support"
    else
        fail "${feature}: no complete-native stand-aside message found in configure log ${logfile}"
    fi
}

assert_partial_stands_aside() {
    local logfile="$1" feature="$2" probe="$3"
    if grep -q "CC Forge probe: ${probe}=BACKPORT" "${logfile}"; then
        fail "${feature}: backport was INJECTED — expected partial-native stand-aside on this toolchain (ODR risk). See ${logfile}"
    fi
    if grep -q "CC Forge probe: ${probe}=PARTIAL" "${logfile}"; then
        ok "${feature}: Forge stood aside for partial native support"
    else
        fail "${feature}: no partial-native stand-aside message found in configure log ${logfile}"
    fi
}

assert_backport_injects() {
    local logfile="$1" feature="$2" probe="$3"
    if grep -q "CC Forge probe: ${probe}=BACKPORT" "${logfile}"; then
        ok "${feature}: Forge injected the backport"
    else
        fail "${feature}: no backport-injection message found in configure log ${logfile}"
    fi
}

target_gcc16() {
    build_image forge-gcc16 containers/Containerfile.gcc16
    local logfile="${LOG_DIR}/gcc16-configure.log"
    log "gcc16: configuring -std=c++26 (capturing configure log)"
    # Check the same configuration that we build below.
    forge_run_container -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" \
        bash -lc '
            set -euo pipefail
            source scripts/lib/verification-run.sh
            rm -rf build/gcc16
            forge_configure gcc16 -S . -B build/gcc16 -G Ninja \
                  -DCMAKE_BUILD_TYPE=Debug \
                  -DCMAKE_CXX_STANDARD=26 \
                  -DFORGE_BUILD_TESTS=ON \
                  "$@"
        ' bash "${FORGE_NATIVE_HANDOFF_ONLY_TEST_ARGS[@]}" -DFORGE_TEST_REQUIRE_NATIVE_POLICIES=ON \
        2>&1 | tee "${logfile}"
    assert_partial_stands_aside "${logfile}" "std::simd" SIMD
    assert_partial_stands_aside "${logfile}" "std::constant_wrapper" CONSTANT_WRAPPER
    assert_partial_stands_aside "${logfile}" "std::function_ref" FUNCTION_REF
    assert_partial_stands_aside "${logfile}" "std::mdspan padded layouts" MDSPAN_PADDED_LAYOUTS
    assert_complete_stands_aside "${logfile}" "std::dims" DIMS
    assert_complete_stands_aside "${logfile}" "std::aligned_accessor" ALIGNED_ACCESSOR
    assert_complete_stands_aside "${logfile}" "std::is_sufficiently_aligned" IS_SUFFICIENTLY_ALIGNED
    assert_complete_stands_aside "${logfile}" "std::submdspan" SUBMDSPAN
    assert_partial_stands_aside "${logfile}" "std::indirect" INDIRECT
    assert_complete_stands_aside "${logfile}" "std::polymorphic" POLYMORPHIC
    assert_complete_stands_aside "${logfile}" "std::saturating_*" SATURATION_ARITHMETIC
    assert_complete_stands_aside "${logfile}" "std::optional<T&>" OPTIONAL_REF
    assert_complete_stands_aside "${logfile}" "std::inplace_vector" INPLACE_VECTOR
    assert_complete_stands_aside "${logfile}" "std::views::indices" RANGES_INDICES
    assert_partial_stands_aside "${logfile}" "std::views::as_input" RANGES_AS_INPUT
    assert_partial_stands_aside "${logfile}" "std::views::cache_latest" RANGES_CACHE_LATEST
    assert_partial_stands_aside "${logfile}" "std::views::concat" RANGES_CONCAT
    assert_backport_injects "${logfile}" "std::hive" HIVE
    log "gcc16: building + testing (native handoff must compile cleanly)"
    forge_run_container -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" \
        bash -lc "$(declare -f run_ctest_suite)"'
            set -euo pipefail
            source scripts/lib/verification-run.sh
            forge_timed gcc16 build cmake --build build/gcc16
            run_ctest_suite build/gcc16 "$1"
        ' bash "${FORGE_FIXTURE_JOBS:-4}"

    log "gcc16: building examples against partial-native standard surfaces"
    forge_run_container -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" \
        bash -lc '
            set -euo pipefail
            source scripts/lib/verification-run.sh
            rm -rf build/gcc16-examples
            example_test_args=()
            while IFS= read -r option; do
                example_test_args+=("-D${option}=OFF")
            done < <(sed -n "s/^option(\(FORGE_TEST_ENABLE_[A-Z_]*\).*/\1/p" test/CMakeLists.txt)
            forge_configure gcc16-examples -S . -B build/gcc16-examples -G Ninja \
                  -DCMAKE_BUILD_TYPE=Debug \
                  -DCMAKE_CXX_STANDARD=26 \
                  -DFORGE_BUILD_TESTS=ON \
                  -DFORGE_BUILD_EXAMPLES=ON "${example_test_args[@]}"
            forge_timed gcc16-examples build cmake --build build/gcc16-examples
            forge_timed gcc16-examples test ctest --test-dir build/gcc16-examples -R "^example_" --output-on-failure
        '

    local probe
    local floor_logfile="${LOG_DIR}/gcc16-cxx23-configure.log"
    log "gcc16: verifying the C++23 std::simd backport floor"
    forge_run_container -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" \
        bash -lc '
            set -euo pipefail
            source scripts/lib/verification-run.sh
            rm -rf build/gcc16-cxx23
            forge_configure gcc16-cxx23 -S . -B build/gcc16-cxx23 -G Ninja \
                  -DCMAKE_BUILD_TYPE=Debug \
                  -DCMAKE_CXX_STANDARD=23 \
                  -DFORGE_BUILD_TESTS=ON \
                  "$@"
            forge_timed gcc16-cxx23 build cmake --build build/gcc16-cxx23
            forge_timed gcc16-cxx23 test ctest --test-dir build/gcc16-cxx23 --output-on-failure
        ' bash "${FORGE_SIMD_ONLY_TEST_ARGS[@]}" \
        2>&1 | tee "${floor_logfile}"
    assert_backport_injects "${floor_logfile}" "std::simd at the C++23 floor" SIMD
    for probe in DIMS ALIGNED_ACCESSOR IS_SUFFICIENTLY_ALIGNED; do
        assert_backport_injects "${floor_logfile}" "${probe} at the C++23 floor" "${probe}"
    done
    ok "gcc16 verified"
}

target_preflight_probes() {
    local jobs="${FORGE_PROBE_JOBS:-2}"
    [[ "${jobs}" != 1 ]] || fail "preflight-probes requires FORGE_PROBE_JOBS >= 2"
    build_image forge-llvm containers/Containerfile.llvm
    forge_run_container -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" \
        bash scripts/lib/probe-preflight.sh "${jobs}" "${FORGE_SIMD_ONLY_TEST_ARGS[@]}" \
        -DFORGE_TEST_ENABLE_SUBMDSPAN=ON -DFORGE_TEST_ENABLE_MDSPAN_ALIGNMENT=OFF \
        -DFORGE_ENABLE_EXTENSIONS=OFF
}

# A separate project keeps the full suite's registration and probes intact.
target_preflight() {
    local lane="$1" std=26 requirement
    case "${lane}" in
        llvm)  requirement=-DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=ON ;;
        gcc16) requirement=-DFORGE_TEST_REQUIRE_NATIVE_POLICIES=ON ;;
        zig)   std=23; requirement=-DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=OFF ;;
    esac
    build_image "forge-${lane}" "containers/Containerfile.${lane}"
    forge_run_container -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" bash -lc '
        set -euo pipefail
        source scripts/lib/verification-run.sh
        if [[ "$1" == zig ]]; then forge_zig_limits; fi
        scope="preflight-$1"
        builddir="build/$scope"
        rm -rf "${builddir}"
        forge_timed "$scope" configure cmake -S test/execution/preflight -B "$builddir" -G Ninja \
            -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD="$2" "$3"
        forge_timed "$scope" build cmake --build "$builddir"
        forge_timed "$scope" test ctest --test-dir "$builddir" --no-tests=error --output-on-failure
    ' bash "${lane}" "${std}" "${requirement}"
}

target_llvm() {
    build_image forge-llvm containers/Containerfile.llvm
    log "llvm/libc++: configuring + testing -std=c++26 (native dims, injected alignment)"
    local logfile="${LOG_DIR}/llvm-configure.log"
    container_run "${forge_image_id}" build/llvm 26 -DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=ON 2>&1 | tee "${logfile}"
    local probe
    assert_complete_stands_aside "${logfile}" "std::dims" DIMS
    for probe in SIMD SENDERS CONSTANT_WRAPPER FUNCTION_REF ALIGNED_ACCESSOR IS_SUFFICIENTLY_ALIGNED MDSPAN_PADDED_LAYOUTS SUBMDSPAN LINALG HIVE RANGES_AS_INPUT RANGES_INDICES RANGES_CACHE_LATEST RANGES_CONCAT OPTIONAL_REF INPLACE_VECTOR INDIRECT POLYMORPHIC SATURATION_ARITHMETIC; do
        assert_backport_injects "${logfile}" "${probe}" "${probe}"
    done
    ok "llvm verified"
}

target_zig() {
    build_image forge-zig containers/Containerfile.zig
    log "zig: configuring + testing (backport inject path)"
    container_run "${forge_image_id}" build/zig 23
    ok "zig verified"
}

target_local() {
    command -v cmake >/dev/null || fail "local: cmake not found on host"
    log "local host toolchain: -std=c++23 baseline regression"
    rm -rf build/local
    forge_configure local -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
    forge_timed local build cmake --build build/local
    run_ctest_suite build/local "${FORGE_FIXTURE_JOBS:-4}"
    ok "local verified"
}

target_gcc16_slim() {
    build_image forge-gcc16 containers/Containerfile.gcc16
    local logfile="${LOG_DIR}/gcc16-slim-configure.log"
    log "gcc16-slim: C++26 probe assertions + combined native handoff TU"
    forge_run_container -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" \
        bash -lc '
            set -euo pipefail
            source scripts/lib/verification-run.sh
            rm -rf build/gcc16-slim
            forge_configure gcc16-slim -S . -B build/gcc16-slim -G Ninja \
                -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=26 \
                -DFORGE_BUILD_TESTS=ON "$@"
        ' bash "${FORGE_NATIVE_HANDOFF_ONLY_TEST_ARGS[@]}" 2>&1 | tee "${logfile}"
    assert_partial_stands_aside "${logfile}" "std::simd" SIMD
    assert_partial_stands_aside "${logfile}" "std::constant_wrapper" CONSTANT_WRAPPER
    assert_partial_stands_aside "${logfile}" "std::function_ref" FUNCTION_REF
    assert_partial_stands_aside "${logfile}" "std::mdspan padded layouts" MDSPAN_PADDED_LAYOUTS
    assert_complete_stands_aside "${logfile}" "std::dims" DIMS
    assert_complete_stands_aside "${logfile}" "std::aligned_accessor" ALIGNED_ACCESSOR
    assert_complete_stands_aside "${logfile}" "std::is_sufficiently_aligned" IS_SUFFICIENTLY_ALIGNED
    assert_complete_stands_aside "${logfile}" "std::submdspan" SUBMDSPAN
    assert_partial_stands_aside "${logfile}" "std::indirect" INDIRECT
    assert_complete_stands_aside "${logfile}" "std::polymorphic" POLYMORPHIC
    assert_complete_stands_aside "${logfile}" "std::saturating_*" SATURATION_ARITHMETIC
    assert_complete_stands_aside "${logfile}" "std::optional<T&>" OPTIONAL_REF
    assert_complete_stands_aside "${logfile}" "std::inplace_vector" INPLACE_VECTOR
    assert_complete_stands_aside "${logfile}" "std::views::indices" RANGES_INDICES
    assert_partial_stands_aside "${logfile}" "std::views::as_input" RANGES_AS_INPUT
    assert_partial_stands_aside "${logfile}" "std::views::cache_latest" RANGES_CACHE_LATEST
    assert_partial_stands_aside "${logfile}" "std::views::concat" RANGES_CONCAT
    assert_backport_injects "${logfile}" "std::hive" HIVE
    forge_run_container -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" \
        bash -lc '
            set -euo pipefail
            source scripts/lib/verification-run.sh
            forge_timed gcc16-slim build cmake --build build/gcc16-slim --target native_handoff_test
            forge_timed gcc16-slim test ctest --test-dir build/gcc16-slim -R "^NativeHandoff$" --no-tests=error --output-on-failure
        '
    ok "gcc16-slim verified"
}

target_gcc_exec() {
    local lane="$1" std=26
    local -a flags=()
    if [[ "$lane" == gcc-exec23 ]]; then
        std=23
        # Replace the Debug flags for this build alone. Release normally
        # defines NDEBUG and would discard assertions in the tests.
        flags+=("-DCMAKE_CXX_FLAGS_DEBUG=-O2 -UNDEBUG")
    fi
    build_image forge-gcc16 containers/Containerfile.gcc16
    log "${lane}: execution + Forge on GCC/libstdc++ at C++${std}"
    container_run "${forge_image_id}" "build/${lane}" "${std}" "${flags[@]}" "${FORGE_EXECUTION_AND_FORGE_TEST_ARGS[@]}" \
        -DFORGE_TEST_ENABLE_FORGE_RUNTIME=ON \
        -DFORGE_TEST_ENABLE_FORGE_RESOURCE=ON \
        -DFORGE_TEST_ENABLE_FORGE_IO=ON \
        -DFORGE_TEST_ENABLE_FORGE_ERASURE=ON \
        -DFORGE_TEST_REQUIRE_NATIVE_POLICIES=ON
    ok "${lane} verified (execution + Forge on libstdc++ at C++${std})"
}

target_tsan() {
    build_image forge-tsan containers/Containerfile.tsan
    log "tsan: building execution + forge utility tests with -fsanitize=thread (libc++)"
    forge_run_container --cap-add=SYS_PTRACE \
        -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" bash -lc '
            set -euo pipefail
            source scripts/lib/verification-run.sh
            rm -rf build/tsan
            forge_configure tsan -S . -B build/tsan -G Ninja \
                  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=26 \
                  -DFORGE_BUILD_TESTS=ON \
                  -DCMAKE_CXX_FLAGS="${CXXFLAGS:-} -fsanitize=thread -g -O1" \
                  -DCMAKE_EXE_LINKER_FLAGS="${LDFLAGS:-} -fsanitize=thread" \
                  "$@"
            forge_timed tsan build cmake --build build/tsan
            command -v llvm-symbolizer >/dev/null
            ldd build/tsan/test/forge/test_forge_strand | grep -Fq "libc++.so"
            export TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1"
            selected_tests=$(ctest --test-dir build/tsan -N -R "execution|forge" | sed -n "s/^Total Tests: //p")
            if [ -z "${selected_tests}" ] || [ "${selected_tests}" -le 0 ]; then
                echo "[tsan] selected zero tests for regex: execution|forge" >&2
                exit 1
            fi
            echo "[tsan] ctest-count=${selected_tests}"
            forge_timed tsan test scripts/run-sanitizer-ctest.sh \
                tsan \
                build/tsan \
                "execution|forge" \
                build/tsan/ctest-first-run.log
        ' bash "${FORGE_EXECUTION_AND_FORGE_TEST_ARGS[@]}" -DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=ON
    if should_run_io_uring_gate build/tsan; then
        log "tsan: running io_uring runtime tests in the allow-io_uring container"
        TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1" \
            FORGE_IO_URING_ALLOW_PTRACE=1 \
            FORGE_IO_URING_PROBE_IMAGE="${forge_image_id}" \
            FORGE_IO_URING_TEST_BUILD_DIRS=build/tsan \
            forge_timed tsan io_uring scripts/probe-io-uring-container.sh
    fi
    ok "tsan verified (execution + forge utility subsets, no data races)"
}

target_asan() {
    build_image forge-asan containers/Containerfile.asan
    log "asan: building execution + forge utility + Hive tests with -fsanitize=address,undefined (libc++)"
    forge_run_container --cap-add=SYS_PTRACE \
        -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" bash -lc '
            set -euo pipefail
            source scripts/lib/verification-run.sh
            rm -rf build/asan
            forge_configure asan -S . -B build/asan -G Ninja \
                  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=26 \
                  -DFORGE_BUILD_TESTS=ON \
                  -DCMAKE_CXX_FLAGS="${CXXFLAGS:-} -fsanitize=address,undefined -fno-omit-frame-pointer -g -O1" \
                  -DCMAKE_EXE_LINKER_FLAGS="${LDFLAGS:-} -fsanitize=address,undefined" \
                  "$@"
            forge_timed asan build cmake --build build/asan
            command -v llvm-symbolizer >/dev/null
            ldd build/asan/test/forge/test_forge_async_scope | grep -Fq "libc++.so"
            # detect_container_overflow=0 avoids false positives against a
            # non-ASan-instrumented system libc++; UBSan halts on first error.
            export ASAN_OPTIONS="detect_container_overflow=0:abort_on_error=1"
            export UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1"
            hive_controls=$(ctest --test-dir build/asan -N -R "^hive_(runtime|multi_tu|model_positive|model_mutation)$" | sed -n "s/^Total Tests: //p")
            if [ "${hive_controls:-0}" -ne 4 ]; then
                echo "[asan] expected four Hive runtime/model controls, got ${hive_controls:-0}" >&2
                exit 1
            fi
            selected_tests=$(ctest --test-dir build/asan -N -R "execution|forge|hive" | sed -n "s/^Total Tests: //p")
            if [ -z "${selected_tests}" ] || [ "${selected_tests}" -le 0 ]; then
                echo "[asan] selected zero tests for regex: execution|forge|hive" >&2
                exit 1
            fi
            echo "[asan] ctest-count=${selected_tests}"
            forge_timed asan test scripts/run-sanitizer-ctest.sh \
                asan \
                build/asan \
                "execution|forge|hive" \
                build/asan/ctest-first-run.log
        ' bash "${FORGE_EXECUTION_AND_FORGE_TEST_ARGS[@]}" -DFORGE_TEST_ENABLE_HIVE=ON \
            -DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=ON
    if should_run_io_uring_gate build/asan; then
        log "asan: running io_uring runtime tests in the allow-io_uring container"
        ASAN_OPTIONS="detect_container_overflow=0:abort_on_error=1" \
            UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
            FORGE_IO_URING_ALLOW_PTRACE=1 \
            FORGE_IO_URING_PROBE_IMAGE="${forge_image_id}" \
            FORGE_IO_URING_TEST_BUILD_DIRS=build/asan \
            forge_timed asan io_uring scripts/probe-io-uring-container.sh
    fi
    log "asan: building focused SIMD tests with -fsanitize=address,undefined"
    forge_run_container --cap-add=SYS_PTRACE \
        -v "${REPO_ROOT}:/src:Z" -w /src "${forge_image_id}" bash -lc '
            set -euo pipefail
            source scripts/lib/verification-run.sh
            rm -rf build/asan-simd
            forge_configure asan-simd -S . -B build/asan-simd -G Ninja \
                  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=26 \
                  -DFORGE_BUILD_TESTS=ON \
                  -DFORGE_BUILD_EXAMPLES=OFF \
                  -DFORGE_TEST_ENABLE_EXECUTION=OFF \
                  -DFORGE_TEST_ENABLE_SIMD=ON \
                  -DFORGE_TEST_ENABLE_INDIRECT=OFF -DFORGE_TEST_ENABLE_POLYMORPHIC=OFF \
                  -DFORGE_TEST_ENABLE_SATURATION_ARITHMETIC=OFF \
                  -DFORGE_TEST_ENABLE_OPTIONAL_REF=OFF -DFORGE_TEST_ENABLE_INPLACE_VECTOR=OFF \
                  -DFORGE_TEST_ENABLE_RANGES_AS_INPUT=OFF \
                  -DFORGE_TEST_ENABLE_RANGES_INDICES=OFF \
                  -DFORGE_TEST_ENABLE_RANGES_CACHE_LATEST=OFF \
                  -DFORGE_TEST_ENABLE_RANGES_CONCAT=OFF \
                  -DFORGE_TEST_ENABLE_HIVE=OFF \
                  -DFORGE_TEST_ENABLE_CONSTANT_WRAPPER=OFF -DFORGE_TEST_ENABLE_FUNCTION_REF=OFF \
                  -DFORGE_TEST_ENABLE_UNIQUE_RESOURCE=OFF \
                  -DFORGE_TEST_ENABLE_SUBMDSPAN=OFF \
                  -DFORGE_TEST_ENABLE_LINALG=OFF \
                  -DFORGE_TEST_ENABLE_FORGE=OFF \
                  -DFORGE_TEST_ENABLE_NATIVE_HANDOFF=OFF \
                  -DCMAKE_CXX_FLAGS="${CXXFLAGS:-} -fsanitize=address,undefined -fno-omit-frame-pointer -g -O1" \
                  -DCMAKE_EXE_LINKER_FLAGS="${LDFLAGS:-} -fsanitize=address,undefined"
            forge_timed asan-simd build cmake --build build/asan-simd --target \
                  test_simd_memory_load_store \
                  test_simd_memory_gather_scatter \
                  test_simd_memory_supported_types \
                  test_simd_operators \
                  test_simd_math \
                  test_simd_math_special \
                  test_simd_bit
            command -v llvm-symbolizer >/dev/null
            ldd build/asan-simd/test/simd/runtime/test_simd_math_special | grep -Fq "libc++.so"
            export ASAN_OPTIONS="detect_container_overflow=0:abort_on_error=1"
            export UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1"
            regex="^(test_simd_memory_(load_store|gather_scatter|supported_types)|test_simd_(operators|math|math_special|bit))$"
            selected_tests=$(ctest --test-dir build/asan-simd -N -R "${regex}" | sed -n "s/^Total Tests: //p")
            if [ "${selected_tests:-0}" -ne 7 ]; then
                echo "[asan-simd] expected 7 focused tests, got ${selected_tests:-0}" >&2
                exit 1
            fi
            echo "[asan-simd] ctest-count=${selected_tests}"
            forge_timed asan-simd test scripts/run-sanitizer-ctest.sh \
                asan \
                build/asan-simd \
                "${regex}" \
                build/asan-simd/ctest-first-run.log
        '
    ok "asan verified (execution + forge utility + Hive subsets plus focused SIMD tests, no UAF/leak/UB)"
}

targets=("$@")
if [[ ${#targets[@]} -eq 0 ]]; then
    targets=(gcc16-slim llvm zig local gcc-exec gcc-exec23 tsan asan)
fi

for t in "${targets[@]}"; do
    case "${t}" in
        preflight-probes) target_preflight_probes ;;
        preflight-llvm|preflight-gcc16|preflight-zig) target_preflight "${t#preflight-}" ;;
        gcc16) target_gcc16 ;;
        gcc16-slim) target_gcc16_slim ;;
        llvm)  target_llvm ;;
        zig)   target_zig ;;
        local) target_local ;;
        gcc-exec|gcc-exec23) target_gcc_exec "$t" ;;
        tsan)  target_tsan ;;
        asan)  target_asan ;;
        all)   target_gcc16_slim; target_llvm; target_zig; target_local; target_gcc_exec gcc-exec; target_gcc_exec gcc-exec23; target_tsan; target_asan ;;
        *)     fail "unknown target: ${t}" ;;
    esac
done

ok "all requested targets verified"
