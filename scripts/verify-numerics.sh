#!/usr/bin/env bash
# Cross-build the standard package, relocate it, then run the numeric checks.
set -euo pipefail
cd "$(dirname "$0")/.."

usage() {
    echo "Usage: $0 {aarch64|sve|riscv64|rvv} [smoke|full]" >&2
    echo "       $0 {sve|rvv} lengths" >&2
    exit 2
}

[[ $# -ge 1 && $# -le 2 ]] || usage
target=$1
suite=${2:-smoke}
case "$target" in aarch64|sve|riscv64|rvv) ;; *) usage ;; esac
case "$suite" in
    smoke|full) ;;
    lengths) [[ "$target" == sve || "$target" == rvv ]] || usage ;;
    *) usage ;;
esac
jobs=${FORGE_BUILD_JOBS:-4}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || usage
if [[ "$suite" != lengths && ! -f 3rdparty/googletest/googletest/src/gtest-all.cc ]]; then
    echo "Initialize the googletest submodule first" >&2
    exit 1
fi

PODMAN=${PODMAN:-podman}
source scripts/lib/verification-run.sh
forge_prepare_run
forge_build_image numerics forge-numerics containers/Containerfile.numerics
forge_run_container --network=none -v "$PWD:/src:Z" -w /src "$forge_image_id" \
    bash test/numerics/run.sh "$target" "$suite" "$jobs"
