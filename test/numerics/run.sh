# Invoked inside the cross-compilation image by scripts/verify-numerics.sh.
set -euo pipefail
target=$1
suite=$2
jobs=$3
compiler=${4:-clang}
no_relax=${5:-0}
case "$target" in
    aarch64) isa=aarch64; cpu=cortex-a72; march=armv8-a ;;
    sve) isa=aarch64; cpu=max; march=armv8-a+sve ;;
    riscv64) isa=riscv64; cpu=rv64,v=false; march=rv64gc ;;
    rvv) isa=riscv64; cpu=rv64,v=true,vlen=256,elen=64,vext_spec=v1.0; march=rv64gcv ;;
    *) exit 2 ;;
esac
case "$compiler" in
    clang)
        cxx=clang++-19
        sysroot=/opt/targets/${isa/aarch64/arm64}
        toolchain=(-DCMAKE_CXX_COMPILER_TARGET="$isa-linux-gnu"
            -DCMAKE_CXX_FLAGS="-stdlib=libc++ -march=$march"
            -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld-19)
        debug="-O0 -gline-tables-only"
        ;;
    gcc16)
        cxx="$isa-linux-gnu-g++-16"
        # Debian's cross compilers use a root-relative target tree.
        sysroot=$("$cxx" -print-sysroot)
        linker=-static
        if [[ "$no_relax" == 1 ]]; then
            linker+=" -Wl,--no-relax"
        fi
        toolchain=(-DCMAKE_CXX_FLAGS="-march=$march" -DCMAKE_EXE_LINKER_FLAGS="$linker")
        debug="-O0 -g0"
        ;;
    *) exit 2 ;;
esac
emulator=("qemu-$isa" -cpu "$cpu" -L "$sysroot")
emulator_list=$(IFS=';'; echo "${emulator[*]}")
mkdir -p build
work=$(mktemp -d "/src/build/numerics-$target.XXXXXXXX")
echo "Numeric checks: $target $suite $compiler in $work"
"$cxx" --version
"qemu-$isa" --version
common=(-G Ninja -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR="$isa"
    -DCMAKE_SYSROOT="$sysroot" -DCMAKE_CXX_COMPILER="$cxx" "${toolchain[@]}"
    -DCMAKE_CXX_STANDARD=23 -DCMAKE_CXX_STANDARD_REQUIRED=ON -DCMAKE_CXX_EXTENSIONS=OFF
    -DCMAKE_CROSSCOMPILING_EMULATOR="$emulator_list"
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DFORGE_ENABLE_EXTENSIONS=OFF)

cmake -S . -B "$work/package" "${common[@]}" -DCMAKE_BUILD_TYPE=Release -DFORGE_BUILD_TESTS=OFF \
    -DFORGE_BUILD_EXAMPLES=ON -DFORGE_ENABLE_INSTALL=ON -DCMAKE_INSTALL_LIBDIR=lib
cmake --build "$work/package" --parallel "$jobs" --target linalg_residual
"${emulator[@]}" "$work/package/example/linalg_residual"
cmake --install "$work/package" --prefix "$work/prefix"
mv "$work/prefix" "$work/relocated"

build="$work/consumer"
cmake -S test/numerics -B "$build" "${common[@]}" \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS_DEBUG="$debug" \
    -DNUMERIC_SUITE="$suite" -DCCForge_DIR="$work/relocated/lib/cmake/CCForge"
workloads=(projected_covariance sliding_window)
args=()
tests=()
case "$suite" in
    lengths)
        # Four CPU settings, two compiler modes and two application cases.
        expected=16
        ;;
    smoke)
        names=("${workloads[@]}" test_simd_operators test_simd_memory_load_store
            test_simd_math_primitives test_simd_math_special test_linalg_level1
            test_linalg_level3)
        expected=${#names[@]}
        args=(--target "${names[@]}")
        tests=(-R "^($(IFS='|'; echo "${names[*]}"))$")
        ;;
    full)
        programs=("${workloads[@]}" test/simd/runtime/test_*.cpp)
        for source in test/linalg/runtime/test_*.cpp; do
            [[ "$source" == */test_linalg_execution_policy.cpp ]] || programs+=("$source")
        done
        expected=${#programs[@]}
        ;;
    *) exit 2 ;;
esac
cmake --build "$build" --parallel "$jobs" "${args[@]}"
ctest --test-dir "$build" -j "$jobs" --no-tests=error --timeout 600 \
    --output-junit "$work/results.xml" --output-on-failure "${tests[@]}"

# A nonempty CTest selection can still omit tests or report skipped cases.
ran=$(grep -c '^[[:space:]]*<testcase .*status="run"' "$work/results.xml" || true)
if [[ "$ran" != "$expected" ]]; then
    echo "Expected $expected numeric programs to run, got $ran" >&2
    exit 1
fi
