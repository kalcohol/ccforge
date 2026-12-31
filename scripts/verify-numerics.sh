#!/usr/bin/env bash
# Cross-build the standard package, relocate it, then run the numeric checks.
set -euo pipefail
cd "$(dirname "$0")/.."

usage() {
    echo "Usage: $0 {aarch64|sve|riscv64|rvv} [smoke|full] [clang|gcc16]" >&2
    echo "       $0 {sve|rvv} lengths [clang|gcc16]" >&2
    echo "Set FORGE_NUMERICS_NO_RELAX=1 only with rvv and gcc16." >&2
    exit 2
}

[[ $# -ge 1 && $# -le 3 ]] || usage
target=$1
compiler=${3:-clang}
no_relax=${FORGE_NUMERICS_NO_RELAX:-0}
suite=${2:-smoke}
case "$target" in aarch64|sve|riscv64|rvv) ;; *) usage ;; esac
case "$compiler" in clang|gcc16) ;; *) usage ;; esac
case "$no_relax" in
    0) ;;
    1) [[ "$compiler" == gcc16 && "$target" == rvv ]] || usage ;;
    *) usage ;;
esac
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
if [[ "$compiler" == gcc16 ]]; then
    forge_build_image numerics forge-numerics-gcc16 containers/Containerfile.numerics-gcc16
else
    forge_build_image numerics forge-numerics containers/Containerfile.numerics
fi
forge_run_container --network=none -v "$PWD:/src:Z" -w /src "$forge_image_id" \
    bash test/numerics/run.sh "$target" "$suite" "$jobs" "$compiler" "$no_relax"
