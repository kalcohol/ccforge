#!/usr/bin/env bash
# Run with a portable CMake 3.20 binary and a C++23 compiler.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cmake_bin="${1:-cmake}"
version="$("$cmake_bin" --version)"
if [[ ! "$version" =~ ^cmake\ version\ 3\.20\.[0-9]+[[:space:]] ]]; then
    printf 'Expected CMake 3.20.x, got %s\n' "${version%%$'\n'*}" >&2
    exit 1
fi
echo "${version%%$'\n'*}"
mkdir -p "$root/build"
work="$(mktemp -d "$root/build/minimum.XXXXXXXX")"
trap 'rm -rf -- "$work"' EXIT
"$cmake_bin" -S "$root" -B "$work/source" -G Ninja -DCMAKE_CXX_STANDARD=23 \
    -DFORGE_BUILD_TESTS=OFF -DFORGE_BUILD_EXAMPLES=OFF -DCMAKE_INSTALL_LIBDIR=lib
"$cmake_bin" --install "$work/source" --prefix "$work/prefix"
"$cmake_bin" -S "$root/test/install_consumer" -B "$work/consumer" -G Ninja \
    -DCMAKE_CXX_STANDARD=23 "-DCCForge_DIR=$work/prefix/lib/cmake/CCForge"
"$cmake_bin" --build "$work/consumer" --target ccforge_install_std_consumer
"$work/consumer/ccforge_install_std_consumer"
