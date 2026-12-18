# Shared by the host scripts and their container shells.
forge_prepare_run() {
    if [[ ! "${FORGE_FIXTURE_JOBS:-4}" =~ ^[1-9][0-9]*$ ]]; then
        printf 'FORGE_FIXTURE_JOBS must be a positive integer\n' >&2
        return 2
    fi
    if [[ ! "${FORGE_PROBE_JOBS:-1}" =~ ^[1-9][0-9]*$ ]]; then
        printf 'FORGE_PROBE_JOBS must be a positive integer\n' >&2
        return 2
    fi
    if [[ -n "${FORGE_BUILD_JOBS:-}" && ! "${FORGE_BUILD_JOBS}" =~ ^[1-9][0-9]*$ ]]; then
        printf 'FORGE_BUILD_JOBS must be a positive integer\n' >&2
        return 2
    fi
    [[ -n "${FORGE_TIMING_FILE:-}" ]] || return 0
    # Resolve before changing into a standard-only staging tree. Each
    # concurrent lane needs its own file outside the build trees it cleans.
    if [[ "${FORGE_TIMING_FILE}" != /* ]]; then
        FORGE_TIMING_FILE="${PWD}/${FORGE_TIMING_FILE}"
    fi
    if [[ -L "${FORGE_TIMING_FILE}" || ( -e "${FORGE_TIMING_FILE}" && ! -f "${FORGE_TIMING_FILE}" ) ]]; then
        printf 'FORGE_TIMING_FILE must name a regular file\n' >&2
        return 2
    fi
    mkdir -p -- "$(dirname -- "${FORGE_TIMING_FILE}")"
    : >> "${FORGE_TIMING_FILE}"
}

# A concurrent verifier may rebuild the same tag in a different checkout.
# Run exactly the image built in this checkout, including the I/O gate.
forge_build_image() {
    local scope="$1" tag="$2" recipe="$3" file="$PWD/build/forge-image.id"
    mkdir -p build || return
    forge_timed "${scope}" image "${PODMAN}" build --iidfile "${file}" \
        -t "${tag}" -f "${recipe}" . || return
    forge_image_id="$(<"${file}")"
    forge_image_id="${forge_image_id#sha256:}"
    [[ "${forge_image_id}" =~ ^[[:xdigit:]]{64}$ ]]
}

forge_run_container() {
    if [[ -n "${FORGE_PROBE_JOBS:-}" ]]; then
        set -- -e "FORGE_PROBE_JOBS=${FORGE_PROBE_JOBS}" "$@"
    fi
    if [[ "${FORGE_PREBUILD_PROBES:-0}" == 1 ]]; then
        set -- -e FORGE_PREBUILD_PROBES=1 "$@"
    fi
    if [[ -n "${FORGE_TIMING_FILE:-}" ]]; then
        set -- -v "${FORGE_TIMING_FILE}:/tmp/forge-timing.tsv:Z" \
            -e FORGE_TIMING_FILE=/tmp/forge-timing.tsv "$@"
    fi
    if [[ -n "${FORGE_BUILD_JOBS:-}" ]]; then
        set -- -e "FORGE_BUILD_JOBS=${FORGE_BUILD_JOBS}" "$@"
    fi
    "${PODMAN}" run --rm --userns=keep-id "$@"
}

# Zig can create a worker pool per compiler process. On a large host the
# product can exceed the container's task limit even with plenty of RAM.
# Leave space for linkers, child processes and the build tools.
forge_zig_limits() {
    local file=/sys/fs/cgroup/pids.max
    [[ -r "$file" ]] || file=/sys/fs/cgroup/pids/pids.max
    [[ -r "$file" ]] || return 0
    forge_zig_job_budget "$(<"$file")" "$(nproc)"
}

forge_zig_job_budget() {
    local limit="$1" cpus="$2" jobs
    forge_zig_jobs=
    [[ "$limit" =~ ^[1-9][0-9]*$ ]] || return 0
    jobs=$((limit / (2 * (cpus + 1))))
    if (( jobs < 1 )); then jobs=1; fi
    if (( ${FORGE_BUILD_JOBS:-cpus+2} > jobs )); then FORGE_BUILD_JOBS=$jobs; fi
    if (( ${FORGE_PROBE_JOBS:-1} > jobs )); then FORGE_PROBE_JOBS=$jobs; fi
    if (( ${FORGE_FIXTURE_JOBS:-1} > jobs )); then FORGE_FIXTURE_JOBS=$jobs; fi
    forge_zig_jobs=${FORGE_BUILD_JOBS:-$jobs}
}

# Pass verification options only to the top-level configure. CTest fixtures
# have their own projects and must keep exercising the installed defaults.
forge_configure() {
    local scope="$1"
    shift
    if [[ "${FORGE_PROBE_JOBS:-1}" != 1 ]]; then
        set -- "$@" "-DFORGE_TEST_PROBE_JOBS=${FORGE_PROBE_JOBS}"
    fi
    if [[ "${FORGE_PREBUILD_PROBES:-0}" == 1 ]]; then
        set -- "$@" -DFORGE_TEST_PREBUILD_PROBES=ON
    fi
    forge_timed "${scope}" configure cmake "$@"
}

forge_epoch_ms() {
    # Bash 5 supplies microseconds. Older hosts can report whole seconds.
    if [[ -n "${EPOCHREALTIME:-}" ]]; then
        local stamp="${EPOCHREALTIME}"
        printf '%s%s\n' "${stamp%[.,]*}" "${stamp: -6:3}"
    else
        date +%s000
    fi
}

forge_timed() {
    local scope="$1" phase="$2"
    shift 2
    # Keep the main build limit out of CTest's parallel nested projects.
    if [[ "${phase}" == build && -n "${FORGE_BUILD_JOBS:-}" ]]; then
        local -x CMAKE_BUILD_PARALLEL_LEVEL="${FORGE_BUILD_JOBS}"
    elif [[ -n "${forge_zig_jobs:-}" && ( "$phase" == test || "$phase" == fixtures ) ]]; then
        # CTest also invokes cmake --build, e.g. for standalone header checks.
        # Divide the budget between fixtures only when they run concurrently.
        local jobs="$forge_zig_jobs"
        if [[ "$phase" == fixtures ]]; then
            jobs=$((jobs / ${FORGE_FIXTURE_JOBS:-1}))
            if (( jobs < 1 )); then jobs=1; fi
        fi
        local -x CMAKE_BUILD_PARALLEL_LEVEL="$jobs"
    fi
    if [[ -z "${FORGE_TIMING_FILE:-}" ]]; then
        "$@"
        return
    fi

    # Append TSV: epoch_ms, scope, phase, event, exit_code, elapsed_ms.
    # Never pipe or parse command output. An unmatched start marks an interruption.
    local start end status=0
    start="$(forge_epoch_ms)"
    printf '%s\t%s\t%s\tstart\t-\t-\n' "${start}" "${scope}" "${phase}" >> "${FORGE_TIMING_FILE}" || return
    "$@" || status=$?
    end="$(forge_epoch_ms)"
    printf '%s\t%s\t%s\tend\t%d\t%d\n' "${end}" "${scope}" "${phase}" \
        "${status}" "$((end - start))" >> "${FORGE_TIMING_FILE}" || (( status != 0 )) || return 1
    return "${status}"
}
