#!/usr/bin/env bash
# Upload a working tree (default) or a local Git ref and verify on macOS.
# Requires an initialized 3rdparty/googletest checkout on the sending host.
# Usage: bash scripts/verify-macos-ssh.sh [host]
# Environment: FORGE_MACOS_HOST, FORGE_MACOS_REF, FORGE_MACOS_KEEP=1,
#              FORGE_MACOS_PATH_PREFIX (default /opt/homebrew/bin:/usr/local/bin),
#              FORGE_VERIFY_PARALLEL_LINK=1 adds the scheduler link matrix,
#              FORGE_VERIFY_MACOS_KQUEUE=1 requires the kqueue suite in both modes,
#              FORGE_MACOS_PARALLEL_CONFIGURE=1 configures both modes concurrently,
#              FORGE_FIXTURE_JOBS (default 4, independent CTest projects only),
#              FORGE_PROBE_JOBS (default 1, parallel configure probes need Ninja),
#              FORGE_PREBUILD_PROBES=1 builds positive probes during the main build.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
MACOS_SSH_OPTIONS=(-o BatchMode=yes -o ConnectTimeout=15)
MACOS_HOST=''
MACOS_REMOTE=''
MACOS_LOCAL=''
MACOS_TOKEN=''
MACOS_CLEANING=0
MACOS_STATUS=0

macos_quote() {
    local value="$1"
    printf "'%s'" "${value//\'/\'\\\'\'}"
}

macos_cleanup() {
    MACOS_STATUS=$? MACOS_CLEANING=1
    trap '' PIPE INT TERM
    trap - EXIT
    if [[ -n "${MACOS_LOCAL}" ]]; then
        rm -rf -- "${MACOS_LOCAL}" || macos_cleanup_failure "$?"
    fi
    if [[ -n "${MACOS_REMOTE}" ]]; then
        if ! macos_valid_remote "${MACOS_REMOTE}" ||
                [[ ! "${MACOS_TOKEN}" =~ ^[a-f0-9]{32}$ ]]; then
            printf '[macos] refusing cleanup of invalid remote scratch path or token\n' >&2 || :
            macos_cleanup_failure 1
        elif [[ "${FORGE_MACOS_KEEP:-0}" == 1 ]]; then
            printf '[macos] kept remote directory: %s\n' "${MACOS_REMOTE}" || :
        else
            printf '[macos] cleanup: %s\n' "${MACOS_REMOTE}" || :
            ssh "${MACOS_SSH_OPTIONS[@]}" "${MACOS_HOST}" \
                "sh -s -- $(macos_quote "${MACOS_REMOTE}") $(macos_quote "${MACOS_TOKEN}")" <<'CLEANUP' || macos_cleanup_failure "$?"
directory=$1
token=$2
if [ ! -d "$directory" ] || [ -L "$directory" ] ||
        [ ! -f "$directory/.ccforge-owner" ] || [ -L "$directory/.ccforge-owner" ]; then
    printf '[macos] refusing cleanup: ownership marker missing or unsafe\n' >&2 || :
    exit 1
fi
if ! printf '%s\n' "$token" | cmp -s - "$directory/.ccforge-owner"; then
    printf '[macos] refusing cleanup: ownership token mismatch or unreadable marker\n' >&2 || :
    exit 1
fi
rm -rf -- "$directory"
CLEANUP
        fi
    fi
    exit "${MACOS_STATUS}"
}

macos_cleanup_failure() {
    if ((MACOS_STATUS == 0)); then MACOS_STATUS=$1; fi
    return 0
}

macos_signal() {
    # A second signal must not abandon cleanup or overwrite the saved failure.
    if ((MACOS_CLEANING == 0)); then exit "$1"; fi
    return 0
}

macos_valid_remote() {
    [[ "$1" =~ ^/tmp/ccforge-macos\.[a-zA-Z0-9]{8}$ ]]
}

macos_archive() {
    local root="$1" archive="$2" list="$3" path
    [[ "$(git -C "${root}" rev-parse --show-toplevel)" == "${root}" ]] || {
        printf '[macos] expected an initialized Git checkout: %s\n' "${root}" >&2
        return 1
    }
    # Materialize the Git result first so failures cannot disappear in process substitution.
    git -C "${root}" ls-files --cached --others --exclude-standard -z >"${list}.all"
    : >"${list}"
    while IFS= read -r -d '' path; do
        case "${path}" in 3rdparty/googletest|3rdparty/googletest/*) continue ;; esac
        if [[ -e "${root}/${path}" || -L "${root}/${path}" ]]; then
            printf '%s\0' "${path}" >>"${list}"
        fi
    done <"${list}.all"
    tar -C "${root}" --null --no-recursion --exclude='.git' --exclude='*/.git' \
        -czf "${archive}" --files-from "${list}"
}

macos_main() {
    MACOS_HOST="${1:-${FORGE_MACOS_HOST:-}}"
    local parallel_configure="${FORGE_MACOS_PARALLEL_CONFIGURE:-0}"
    if [[ ! "${parallel_configure}" =~ ^[01]$ ]]; then
        printf 'FORGE_MACOS_PARALLEL_CONFIGURE requires 0 or 1\n' >&2
        return 2
    fi
    local require_kqueue="${FORGE_VERIFY_MACOS_KQUEUE:-0}"
    if [[ ! "${require_kqueue}" =~ ^[01]$ ]]; then
        printf 'FORGE_VERIFY_MACOS_KQUEUE requires 0 or 1\n' >&2
        return 2
    fi
    local fixture_jobs="${FORGE_FIXTURE_JOBS:-4}"
    local probe_jobs="${FORGE_PROBE_JOBS:-1}" prebuild="${FORGE_PREBUILD_PROBES:-0}"
    if [[ ! "${probe_jobs}" =~ ^[1-9][0-9]*$ || ! "${prebuild}" =~ ^[01]$ ]]; then
        printf 'FORGE_PROBE_JOBS requires a positive integer and FORGE_PREBUILD_PROBES requires 0 or 1\n' >&2
        return 2
    fi
    if [[ ! "${fixture_jobs}" =~ ^[1-9][0-9]*$ ]]; then
        printf 'FORGE_FIXTURE_JOBS must be a positive integer\n' >&2
        return 2
    fi
    if [[ -z "${MACOS_HOST}" || "${MACOS_HOST}" == -* || "${MACOS_HOST}" == *[[:space:]]* ]]; then
        printf 'usage: %s [host]; set FORGE_MACOS_HOST to a valid SSH host\n' "$0" >&2
        return 2
    fi
    MACOS_LOCAL=$(mktemp -d "${TMPDIR:-/tmp}/ccforge-macos.XXXXXXXX")
    trap macos_cleanup EXIT
    trap 'macos_signal 130' INT
    trap 'macos_signal 143' TERM
    MACOS_TOKEN=$(od -An -N16 -tx1 /dev/urandom | tr -d '[:space:]')
    [[ "${MACOS_TOKEN}" =~ ^[a-f0-9]{32}$ ]] || return 1
    local gtest_root="${REPO_ROOT}/3rdparty/googletest" commit gtest_commit
    if [[ -n "${FORGE_MACOS_REF:-}" ]]; then
        commit=$(git -C "${REPO_ROOT}" rev-parse --verify --end-of-options "${FORGE_MACOS_REF}^{commit}")
        printf '[macos] archive source commit: %s\n' "${commit}"
        git -C "${REPO_ROOT}" archive --format=tar.gz -o "${MACOS_LOCAL}/src.tgz" "${commit}"
        gtest_commit=$(git -C "${REPO_ROOT}" rev-parse "${commit}:3rdparty/googletest")
        git -C "${gtest_root}" archive --format=tar.gz -o "${MACOS_LOCAL}/gtest.tgz" "${gtest_commit}"
    else
        printf '[macos] archive working tree (tracked + untracked, excluding ignored files)\n'
        [[ -f "${gtest_root}/CMakeLists.txt" ]] || {
            printf '[macos] initialize 3rdparty/googletest before uploading\n' >&2
            return 1
        }
        macos_archive "${REPO_ROOT}" "${MACOS_LOCAL}/src.tgz" "${MACOS_LOCAL}/files"
        macos_archive "${gtest_root}" "${MACOS_LOCAL}/gtest.tgz" "${MACOS_LOCAL}/gtest-files"
    fi
    printf '[macos] create remote scratch directory\n'
    local candidate creation_status
    # Capture all output without trimming newlines; failed creation never owns a target.
    if ssh "${MACOS_SSH_OPTIONS[@]}" "${MACOS_HOST}" \
        "directory=\$(mktemp -d /tmp/ccforge-macos.XXXXXXXX) && printf '%s\\n' $(macos_quote "${MACOS_TOKEN}") > \"\$directory/.ccforge-owner\" && printf '%s\\n' \"\$directory\"" \
        >"${MACOS_LOCAL}/remote-path" 2>&1; then
        :
    else
        creation_status=$?
        printf '[macos] remote scratch creation failed; no cleanup target recorded\n' >&2 || :
        cat "${MACOS_LOCAL}/remote-path" >&2 || :
        return "${creation_status}"
    fi
    if ! IFS= read -r candidate <"${MACOS_LOCAL}/remote-path" ||
            ! macos_valid_remote "${candidate}" ||
            ! printf '%s\n' "${candidate}" | cmp -s - "${MACOS_LOCAL}/remote-path"; then
        printf '[macos] invalid remote scratch path\n' >&2
        return 1
    fi
    MACOS_REMOTE=${candidate}
    local archive remote_arg
    remote_arg=$(macos_quote "${MACOS_REMOTE}")
    for archive in src gtest; do
        printf '[macos] upload %s\n' "${archive}"
        ssh "${MACOS_SSH_OPTIONS[@]}" "${MACOS_HOST}" \
            "cat > ${remote_arg}/${archive}.tgz" <"${MACOS_LOCAL}/${archive}.tgz"
    done
    local path_arg link_candidate=off
    if [[ "${FORGE_VERIFY_PARALLEL_LINK:-0}" == 1 ]]; then
        if [[ "${parallel_configure}" == 1 ]]; then
            printf '[macos] scheduler link verification keeps both modes serial\n'
            parallel_configure=0
        fi
        if [[ -n "${commit:-}" ]]; then
            link_candidate="${commit}"
        else
            local digest
            digest=$(shasum -a 256 <"${MACOS_LOCAL}/src.tgz")
            link_candidate="archive-${digest%% *}"
        fi
    fi
    path_arg=$(macos_quote "${FORGE_MACOS_PATH_PREFIX-/opt/homebrew/bin:/usr/local/bin}")
    ssh "${MACOS_SSH_OPTIONS[@]}" "${MACOS_HOST}" "bash -s -- ${remote_arg} ${path_arg} ${fixture_jobs} ${link_candidate} ${probe_jobs} ${prebuild} ${require_kqueue} ${parallel_configure}" <<'REMOTE'
set -euo pipefail
root="$1"
fixture_jobs="${3:-4}"
probe_jobs="${5:-1}"
prebuild="${6:-0}"
require_kqueue="${7:-0}"
parallel_configure="${8:-0}"
fixture_label='^forge_fixture_parallel$'
export PATH="${2}${2:+:}${PATH}"
printf '[macos] check host tools\n'
[[ "$(uname -s)" == Darwin ]]
[[ "$(uname -m)" == arm64 ]]
for tool in xcrun cmake ctest; do
    if ! tool_path=$(command -v "${tool}"); then
        case "${tool}" in
            cmake|ctest)
                printf '[macos] missing %s: install CMake (for example: brew install cmake), or set FORGE_MACOS_PATH_PREFIX to a portable CMake bin directory\n' "${tool}" >&2 ;;
            *) printf '[macos] missing required host tool: %s\n' "${tool}" >&2 ;;
        esac
        exit 127
    fi
    printf '[macos] %s: %s\n' "${tool}" "${tool_path}"
done
xcrun --find clang++
cmake --version
ctest --version
unpack_source() {
    local src="$1"
    mkdir -p "${src}/3rdparty/googletest"
    tar -xzf "${root}/src.tgz" -C "${src}"
    tar -xzf "${root}/gtest.tgz" -C "${src}/3rdparty/googletest"
}
unpack_source "${root}/src"
generator='Unix Makefiles'
if command -v ninja >/dev/null 2>&1; then generator=Ninja; fi
if [[ "${generator}" == Ninja ]]; then
    printf '[macos] ninja: %s\n' "$(command -v ninja)"
else
    printf '[macos] make: %s\n' "$(command -v make)"
    command -v make >/dev/null
fi
if [[ "${generator}" != Ninja && "${probe_jobs}" != 1 ]]; then
    printf '[macos] parallel configure probes require Ninja\n' >&2
    exit 2
fi
run_phase() {
    local phase="$1" started=${SECONDS} rc=0
    shift
    "$@" || rc=$?
    printf '[macos] C++%s %s elapsed %ss (exit %s)\n' "${std}" "${phase}" "$((SECONDS - started))" "${rc}"
    return "${rc}"
}
# A successful suite may still omit or skip backend tests. Check the normal
# run once, without rerunning it or inspecting individual test diagnostics.
check_kqueue_cases() {
    local name
    if ! grep -q '^FORGE_PROBE_MACOS_KQUEUE:INTERNAL=1$' "${build}/CMakeCache.txt"; then
        printf '[macos] C++%s kqueue backend unavailable\n' "${std}"
        if [[ "${require_kqueue}" == 1 ]]; then return 1; fi
        return 0
    fi
    for name in forge_io_kqueue forge_io_kqueue_fault forge_io_kqueue_config \
            forge_stop_callback_strict_lifetime_io_kqueue example_forge_io_half_close_smoke; do
        if ! grep -Eq "Test +#[0-9]+: ${name} +[.]+ +Passed " "${build}/macos-tests.log"; then
            printf '[macos] C++%s missing passing result for %s\n' "${std}" "${name}" >&2
            return 1
        fi
    done
    printf '[macos] C++%s kqueue tests and half-close example passed\n' "${std}"
}
configure_mode() {
    local std="$1" src="$2" build="${root}/build-cxx$1"
    printf '[macos] configure C++%s\n' "${std}"
    run_phase configure cmake -S "${src}" -B "${build}" -G "${generator}" \
        -DCMAKE_CXX_COMPILER="$(xcrun --find clang++)" \
        -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD="${std}" \
        -DFORGE_BUILD_TESTS=ON -DFORGE_BUILD_EXAMPLES=ON \
        -DFORGE_TEST_PROBE_JOBS="${probe_jobs}" -DFORGE_TEST_PREBUILD_PROBES="${prebuild}" \
        -DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=ON
}

# The two projects use independent source and build trees. Reap both
# configures before building anything and replay their logs in mode order.
if [[ "${parallel_configure}" == 1 ]]; then
    unpack_source "${root}/src-26"
    configure_mode 23 "${root}/src" </dev/null >"${root}/configure-23.log" 2>&1 &
    pid23=$!
    configure_mode 26 "${root}/src-26" </dev/null >"${root}/configure-26.log" 2>&1 &
    pid26=$!
    rc23=0 rc26=0
    wait "${pid23}" || rc23=$?
    wait "${pid26}" || rc26=$?
fi

prepare_build() {
    if [[ "${parallel_configure}" == 0 ]]; then
        configure_mode "${std}" "${root}/src"
    else
        cat "${root}/configure-${std}.log" || return $?
        if [[ "${std}" == 23 ]]; then return "${rc23}"; fi
        return "${rc26}"
    fi
}
status=0
for std in 23 26; do
    if [[ "${4:-off}" != off ]]; then
        out="${root}/link-${std}"
        CXX="$(xcrun --find clang++)" cmake "-DOUT=${out}" "-DSTD=${std}" "-DCANDIDATE=$4" \
            -P "${root}/src/test/execution/parallel_scheduler_link/run.cmake"
        cat "${out}/manifest.tsv" "${out}/exports.tsv" "${out}/logs/installed-Debug-missing.log"
        printf '[parallel-link] begin evidence %s %s\n' "$4" "$std"
        base64 -b 76 <"${out}/evidence.tgz"
        printf '\n[parallel-link] end evidence\n'
    fi
    mode_status=0
    build="${root}/build-cxx${std}"
    if prepare_build; then
        printf '[macos] build C++%s\n' "${std}"
        if run_phase build cmake --build "${build}"; then
            printf '[macos] test C++%s\n' "${std}"
            # Only nested projects with private build and install paths may overlap.
            run_phase test ctest --test-dir "${build}" --no-tests=error --output-on-failure \
                --output-log "${build}/macos-tests.log" -LE "${fixture_label}" -j 1 || mode_status=$?
            if ((mode_status == 0)); then check_kqueue_cases || mode_status=$?; fi
            fixture_status=0
            run_phase fixtures ctest --test-dir "${build}" --no-tests=ignore --output-on-failure \
                -L "${fixture_label}" -j "${fixture_jobs}" || fixture_status=$?
            if ((mode_status == 0)); then mode_status=${fixture_status}; fi
        else
            mode_status=$?
        fi
    else
        mode_status=$?
    fi
    printf '[macos] C++%s summary: exit %s\n' "${std}" "${mode_status}"
    if ((status == 0)); then status=${mode_status}; fi
done
if ((status != 0)); then exit "${status}"; fi
printf '[macos] verification passed\n'
REMOTE
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    macos_main "$@"
fi
