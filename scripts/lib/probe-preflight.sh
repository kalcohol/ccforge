# Called by verify-native.sh inside the LLVM container.
set -euo pipefail
source scripts/lib/verification-run.sh

jobs="$1"
shift
export LC_ALL=C
root="$(mktemp -d "$PWD/build/preflight-probes.XXXXXXXX")"
echo "Probe preflight directory: ${root}"

# Check callers outside the queue before spending time on real compilations.
forge_timed preflight-probes gates cmake "-DFORGE_ROOT_DIR=$PWD" \
    "-DBINARY_ROOT=${root}/gates" -DGENERATOR=Ninja -P test/submdspan/verify_test_gates.cmake

# Run the worker path first. Omit the jobs option entirely for the default
# configuration, even if the caller exported a parallel budget.
for mode in parallel serial; do
    dir="${root}/${mode}"
    if [[ "${mode}" == serial ]]; then jobs=1; fi
    FORGE_PROBE_JOBS="${jobs}" forge_configure "preflight-${mode}" -S . -B "${dir}" -G Ninja \
        -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=26 -DFORGE_BUILD_TESTS=ON "$@"

    # Keep negative answers (empty values) and ignore cache order.
    grep -E '^FORGE_(SIMD_|SUBMDSPAN_|REJECTION_WARNING_CONTROL).*:INTERNAL=' \
        "${dir}/CMakeCache.txt" | sort >"${dir}/answers"
    ctest --test-dir "${dir}" -N | sed -nE 's/^ *Test +#[0-9]+: //p' | sort >"${dir}/tests"
    grep -qx submdspan_test_gate_matrix "${dir}/tests"
    for group in simd/configure_probes submdspan; do
        queue="${dir}/test/${group}/probe-batch"
        if [[ "${mode}" == serial ]]; then
            [[ ! -e "${queue}" ]] || { echo "Unexpected queue: ${queue}" >&2; exit 1; }
            continue
        fi
        # A partial-native handoff or a disabled group cannot establish parity.
        [[ -s "${queue}/0/jobs" && -s "${queue}/1/jobs" ]] || {
            echo "Missing parallel work for ${group}" >&2
            exit 1
        }
        # A missing cache key and a cached rejection must remain distinguishable.
        awk -F ':INTERNAL=' -v group="${group}" '
            NR == FNR { answers[$1] = $2; next }
            !($0 in answers) || seen[$0]++ { print "Missing or duplicate probe: " $0; exit 1 }
            { counts[answers[$0]]++ }
            END {
                if (!counts["1"] || !counts[""]) {
                    print "Expected both accepted and rejected probes in " group
                    exit 1
                }
                print group ": " counts["1"] " accepted, " counts[""] " rejected"
            }
        ' "${dir}/answers" "${queue}"/*/jobs
    done
done
diff -u "${root}/serial/answers" "${root}/parallel/answers"
diff -u "${root}/serial/tests" "${root}/parallel/tests"
echo "Serial and parallel probe answers and test registrations match"
rm -rf -- "${root}"
