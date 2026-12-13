#!/usr/bin/env bash
# Serial ELF matrix. Uses the same verification images as verify-native.sh.
# No host toolchain or host headers are mixed into an image.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
source scripts/lib/verification-scratch.sh
podman="${PODMAN:-podman}"
candidate="${FORGE_LINK_CANDIDATE:-$(git rev-parse HEAD)}"
jobs="${CMAKE_BUILD_PARALLEL_LEVEL:-5}"
out=build/parallel-link
mkdir -p "$out" build/review
if [[ $# == 0 || $1 == all ]]; then
    set -- gcc16 clang-gnu clang-lld libcxx-gnu libcxx-lld zig handoff
fi

# The ordinary Zig lane requests traps. Use Zig's native Debug runtime here:
# only this configuration makes the Debug/Release mismatch observable.
for lane in "$@"; do
    case "$lane" in
        gcc16|handoff) image=forge-gcc16 ;;
        clang-gnu|clang-lld|libcxx-gnu|libcxx-lld) image=forge-llvm ;;
        zig) image=forge-zig ;;
        *) echo "Unknown parallel link lane: $lane" >&2; exit 2 ;;
    esac
    forge_prepare_verification_scratch "$PWD/$out/$lane" "$PWD" parallel-link >/dev/null
    log="build/review/parallel-link-$lane.log"
    echo "[parallel-link] $lane $candidate"
    if ! "$podman" run -i --rm --userns=keep-id -v "$PWD:/src:Z" -w /src \
        -e "CMAKE_BUILD_PARALLEL_LEVEL=$jobs" "$image" bash -euo pipefail -s -- \
        "$lane" "$out/$lane" "$candidate" >"$log" 2>&1 <<'LANE'
lane=$1
out="$PWD/$2"
candidate=$3
if [[ $lane == handoff ]]; then
    printf 'candidate\tstandard\tlinker\truntime\torigin\tmode\tcase\tresult\telapsed_us\n' > "$out/manifest.tsv"
    # One container at a time. Independent probes have disjoint scratch
    # trees; write their rows privately and collect them in a fixed order.
    suites=(native cohort fingerprint thread)
    for std in 23 26; do
        pids=()
        for suite in "${suites[@]}"; do
          (
            start=$(date +%s%6N)
            result=PASS
            cmake -DSOURCE_DIR="$PWD/test/native_handoff/parallel_project" \
                -DBINARY_DIR="$out/$suite-$std" -DFORGE_ROOT_DIR="$PWD" \
                -DSUITE="$suite" -DCXX_STANDARD="$std" \
                -P test/native_handoff/verify_parallel.cmake || result=FAIL
            printf '%s\t%s\tbfd\tlibstdc++16\tsource\tprobe\t%s\t%s\t%s\n' \
                "$candidate" "$std" "$suite" "$result" "$(($(date +%s%6N) - start))" > "$out/$suite-$std.tsv"
            [[ $result == PASS ]]
          ) >"$out/$suite-$std.log" 2>&1 &
          pids+=("$!")
        done
        status=0
        for pid in "${pids[@]}"; do wait "$pid" || status=1; done
        for suite in "${suites[@]}"; do cat "$out/$suite-$std.tsv" >> "$out/manifest.tsv"; done
        ((status == 0)) || exit 1
    done
    exit 0
fi
extra=()
case "$lane" in
    gcc16) linker=bfd; runtime=libstdc++16; export LDFLAGS="-fuse-ld=$linker" ;;
    zig)
        linker=zig-lld; runtime=zig-libc++
        unset CFLAGS CXXFLAGS
        extra+=(-DZIG=ON)
        ;;
    *)
        if [[ $lane == *-gnu ]]; then linker=bfd; else linker=lld; fi
        if [[ $lane == clang-* ]]; then
            runtime=libstdc++14
            export CXXFLAGS=-stdlib=libstdc++
        else
            runtime=libc++
            export CXXFLAGS=-stdlib=libc++
        fi
        export LDFLAGS="$CXXFLAGS -fuse-ld=$linker"
        ;;
esac
"${CXX:-c++}" --version
cmake -DOUT="$out" -DSTD=23 -DCANDIDATE="$candidate" -DLINKER="$linker" \
    -DRUNTIME="$runtime" "${extra[@]}" -P test/execution/parallel_scheduler_link/run.cmake
LANE
    then
        echo "[parallel-link] $lane failed, see $log and $out/$lane" >&2
        exit 1
    fi
    [[ -s "$out/$lane/manifest.tsv" ]] || { echo "Missing link manifest" >&2; exit 1; }
    echo "[parallel-link] passed $out/$lane/manifest.tsv"
done
