#!/usr/bin/env bash
# Optional reference comparison. Never fetch dependencies or force a backport.
set -euo pipefail

if [[ -z "${STDEXEC_ROOT:-}" || -z "${BEMAN_EXECUTION_ROOT:-}" ]]; then
    echo "result=skipped reason=set-both-STDEXEC_ROOT-and-BEMAN_EXECUTION_ROOT"
    exit 77
fi

if [[ ! -f "$STDEXEC_ROOT/include/stdexec/execution.hpp" ||
      ! -f "$BEMAN_EXECUTION_ROOT/include/beman/execution.hpp" ]]; then
    echo "result=unavailable reason=missing-reference-header"
    exit 2
fi
STDEXEC_ROOT="$(cd "$STDEXEC_ROOT" && pwd -P)"
BEMAN_EXECUTION_ROOT="$(cd "$BEMAN_EXECUTION_ROOT" && pwd -P)"
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
src="$repo/test/execution/comparison"
mkdir -p "$repo/build/review"
work="$(mktemp -d "$repo/build/review/execution-comparison.XXXXXXXX")"
echo "logs=$work"
if ! cmake -S "$src" -B "$work" -G Ninja -DFORGE_ENABLE_EXTENSIONS=OFF \
    "-DSTDEXEC_ROOT:PATH=$STDEXEC_ROOT" "-DBEMAN_EXECUTION_ROOT:PATH=$BEMAN_EXECUTION_ROOT" \
    >"$work/configure.log" 2>&1; then
    echo "result=unavailable phase=configure"
    exit 2
fi

for impl in forge stdexec beman; do
    if ! cmake --build "$work" --target "probe_$impl" >"$work/$impl.build" 2>&1; then
        echo "result=unavailable impl=$impl phase=build"
        exit 2
    fi
    status=0
    "$work/probe_$impl" >"$work/$impl.txt" 2>"$work/$impl.stderr" || status=$?
    if [[ "$impl" == forge && "$status" == 77 ]]; then
        echo "result=skipped reason=backport-inactive"
        exit 77
    elif [[ "$status" != 0 ]]; then
        echo "result=unavailable impl=$impl phase=run status=$status"
        exit 2
    fi
done

# Keep the common behavior trace and the known implementation differences
# separate. Check every result, including line order and count.
result=0
for impl in forge stdexec beman; do
    cat "$src/expected.txt" >"$work/$impl.expected"
    awk -v impl="$impl" '
        NR == 1 {
            for (i = 2; i <= NF; ++i) if ($i == impl) column = i
            if (!column) exit 2
            next
        }
        NF != 4 { exit 2 }
        { print $1, $column }
    ' "$src/observations.txt" >>"$work/$impl.expected"
    if diff -u "$work/$impl.expected" "$work/$impl.txt" >"$work/$impl.diff"; then
        echo "impl=$impl result=matched"
    else
        [[ "$?" == 1 ]] || exit 2
        echo "impl=$impl result=differs"
        result=1
    fi
done
exit "$result"
