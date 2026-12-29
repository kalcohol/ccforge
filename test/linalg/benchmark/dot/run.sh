#!/usr/bin/env bash
# Linux x86-64 with AVX2, GCC or Clang.
set -euo pipefail
export LC_ALL=C
dir=test/linalg/benchmark/dot

usage() {
    echo "usage: bash $dir/run.sh prepare CPU | sample RUN_DIR [ROUNDS]" >&2
    exit 2
}

case ${1-} in
prepare)
    [[ $# == 2 ]] || usage
    cpu=$2
    [[ $cpu =~ ^[0-9]+$ ]] || usage
    taskset -c "$cpu" true
    command -v objdump > /dev/null
    grep -qw avx2 /proc/cpuinfo
    mkdir -p build/dot
    out=$(mktemp -d build/dot/run.XXXXXXXX)
    echo "$out"
    echo "$cpu" > "$out/cpu"
    mkdir -p "$out/src/test/linalg/benchmark"
    cp -RL backport cmake forge.cmake src "$out/src/"
    cp -RL "$dir" "$out/src/test/linalg/benchmark/"
    (
        cd "$out"
        find src -type f -print0 | sort -z | xargs -0 sha256sum > inputs.sha256
        date -u
        "${CXX:-c++}" --version
        export CXXFLAGS="${CXXFLAGS-} -mavx2"
        cmake -S "src/$dir" -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
        cmake --build build --parallel 2
        for variant in normal control; do
            taskset -c "$cpu" "build/$variant" verify
            objdump -Cd --no-show-raw-insn "build/$variant" > "$variant.asm"
        done
        sha256sum build/{normal,control} > binaries.sha256
    ) > "$out/prepare.log" 2>&1
    ;;
sample)
    [[ $# == 2 || $# == 3 ]] || usage
    cmp "$0" "$2/src/$dir/run.sh"
    cd "$2"
    rounds=${3:-12}
    [[ $rounds =~ ^[1-9][0-9]*$ ]] || usage
    cpu=$(cat cpu)
    sha256sum -c --quiet binaries.sha256 inputs.sha256
    result=$(mktemp -d samples.XXXXXXXX)
    echo "$result"
    log=$result/metadata.txt
    { date -u; uname -srm; lscpu; echo "cpu=$cpu rounds=$rounds"; } > "$log"
    csv=$result/raw.csv
    echo round,variant,order,kernel,n,iterations,ns > "$csv"
    for ((i=0; i<rounds; ++i)); do
        modes=(normal control)
        order=forward
        if (( i%2 )); then modes=(control normal); fi
        if (( i%4 >= 2 )); then order=reverse; fi
        for variant in "${modes[@]}"; do
            cat /proc/loadavg >> "$log"
            freq=/sys/devices/system/cpu/cpu$cpu/cpufreq
            if [[ -r $freq/scaling_cur_freq ]]; then
                cat "$freq/scaling_cur_freq" >> "$log"
            fi
            taskset -c "$cpu" "build/$variant" "$order" |
                sed "s/^/$i,$variant,$order,/" >> "$csv"
        done
    done
    date -u >> "$log"
    touch "$result/complete"
    ;;
*) usage ;;
esac
