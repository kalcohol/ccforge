#!/usr/bin/env bash
# Qualify ASan/LSan and UBSan separately with GCC.
set -eu
source_dir="$(cd -- "$(dirname -- "$0")/.." && pwd)"
for sanitizer in address undefined; do
    build="build/i1a-gcc-${sanitizer}"
    cmake -S "$source_dir" -B "$build" -G Ninja -DCMAKE_CXX_COMPILER=g++ \
        -DCMAKE_CXX_STANDARD=23 -DCMAKE_CXX_EXTENSIONS=OFF -DFORGE_BUILD_TESTS=ON \
        "-DCMAKE_CXX_FLAGS=-O2 -g -fno-omit-frame-pointer -fsanitize=${sanitizer}"
    cmake --build "$build" --target test_execution_parallel_backend \
        test_execution_parallel_backend_static test_execution_parallel_backend_sanitizer_control
    ctest --test-dir "$build" -R '^execution_i1[ab]_' --no-tests=error --output-on-failure
done
