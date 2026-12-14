# Parallel backend source variants

Apply the patches to the [locked pool](../../../src/std/parallel_scheduler/default_pool.cpp).
The [manifest](manifest.json) gives the SHA-256 of V00 and of each complete
patched file. The [worker policy](../../../src/std/parallel_scheduler/default_workers.cpp)
is a separate input to the build and stays fixed across the variants.
Compare the [latest replay](OUTCOMES.md#worker-policy-replay) against V00
from that build. The [earlier bulk replay](OUTCOMES.md#i1b-bulk-replay)
used its own V00. The historical ordinary-only V00 had SHA-256
`02c09ec6671458a5bdf9eb1e200067b5e717f0efcdf68763db38a4d56c9f281f`.
Use the [kind table](../KIND-TABLE.md#6-frozen-designation-list) for the frozen designation list.
The [I1b reassessment](../KIND-TABLE.md#i1b-evidence-kinds) covers the new rows.
A runtime failure by itself cannot discharge a named check. Survival still requires an equivalence argument.

| Variant | Finding | Edit | Role |
|---|---|---|---|
| [V01](V01.patch) | H1 / F1 | Write false to the stopped mark on a no-stop poll. | FORM analogue, R1. |
| [V02](V02.patch) | H12a / F2 | Discard a first `stop_requested()` sample, then take the usual sample. | FORM analogue, R2. |
| [V03](V03.patch) | H13a / F4 | Add a discarded `fetch_sub(0, acq_rel)` before the real decrement. | FORM analogue, R3. |
| [V04](V04.patch) | H13b / F5 | Discard the decrement's result and finish unconditionally. | The I1a R4 argument ends at k = 1. With k = 2 the required OBS row is `05_protocol-orders`. |
| [V05](V05.patch) | H3 / F7 | Use a weak rather than strong exchange for IDLE election. | Unbounded spurious-retry variant, not the bounded edit of argument E7. |
| [V06](V06.patch) | H4a / F8 | Detach before launching the slot. | P1 assertion on D1, D4 and D5. |
| [V07](V07.patch) | H4b / F9 | Try to detach the saved slot after its launcher throws. | P1 assertion on D5–D8, with D9 as the legal control. |
| [V08](V08.patch) | H8 / F15 | Store a non-null placeholder before attempting the slot allocation, leaving it on failure. | P3 assertion on D10. |
| [V09](V09.patch) | H11 / F19 | Publish IDLE with a relaxed rather than release store. | P7 TSan reports on D12 and D13. |
| [V10](V10.patch) | H5 / F10 | Wait after publication until the record disappears from the queue. | Unbounded wait, corroborated by D18 timing out. |
| [V10b](V10b.patch) | H5 / F10 | Bound the publisher's queue rechecks to a 5 ms monotonic deadline, with try-lock. | Bounded counterpart to V10, still a publisher wait. |
| [V11](V11.patch) | H9 / F16 and F17 | Retry the aligned spill allocation after its first throw. | P4 assertion on D16, with D17 as the legal control. D14 and D15 retain their existing kills. |
| [V12](V12.patch) | H10 / F18 | Link the core to its engine's phase before launch and add a discarded acquire load at worker entry. | Restructured FORM analogue, R5. |
| [V13](V13.patch) | H2 / F6 | On a retained slot block with no core, spin until the core exists. | Start-retry progress variant. P6's named deadline assertion on D19 (`start retry did not finish before the row deadline`) fires on all ten configurations: named corroboration. The model's L1 discharges the progress duty. |
| [V14](V14.patch) | H7 / F14 | Notify one worker rather than all on every publication. | The required two-record row is `02_protocol-wake`. E6 concerns a separate guarded edit. |
| [V15](V15.patch) | H12b / F3 | A null-token poll reports stop. | Positive control, `wrong terminal channel` on D1. |
| [V16](V16.patch) | Fit / T10-04 and T10-05 | Reject a span of exactly the unadjusted block size. | Existing allocation assertion on D3. |
| [V17](V17.patch) | Alignment / T10-07 | Return the raw span base instead of calling `std::align`. | Require `05_protocol-fit` before construction on every lane, including Zig. Keep P8 as separate corroboration. |
| [V18](V18.patch) | H5 / F10 | Poll a bounded number of times for a dequeue before the publisher's notify. | The model's new N8 clause discharges it. In I1a it passed the C++ rows and corroborates nothing. |
| [V19](V19.patch) | H9 / F16 and F17 | Retry the spill once after calling a returning new-handler. | P4's `spill allocation attempted more than once` assertion on D16 discharges it. D17 passes. |
| [V99](V99.patch) | Publication reachability | Abort on entry to `__publish`, before locking or linking. | Canary. A row that passes both V00 and V99 did not enter publication on that run. |

## I1b source map

The source check resolves 58 anchors for the 42 shared actions and five
more for the five bulk actions, 63 in total. The [pins](../source_pins.py)
cover 61 token counts and 20 whole lines. The four strong exchanges cover
election, owner-mark clearing, claim and cancellation. The [assessment](../FIDELITY-I1A-L.md#i1b-source-checks)
identifies the shared error handler and credit test. To recount from the root, run

```sh
PYTHONPATH=formal python3 -B -c '
from parallel_backend import model as m, source_pins as pins
for actions in (m.I1A_SOURCE_STEPS, m.I1B_SOURCE_STEPS, m.SOURCE_STEPS):
    print(len(actions), sum(m.PLANNED[a][0].count(" | ") for a in actions))
print(len(pins.COUNTS), len(pins.LINES), pins.COUNTS["compare_exchange_strong"])'
```

## I1b designated additions

The existing rows retain their lane and skip policies. For each new pair the V00 row must
pass and the variant must reach its named assertion in the same row. Timeouts,
traps and generic crashes cannot substitute for these diagnostics.

| Variant | CTest row | Required diagnostic |
|---|---|---|
| V04 | `execution_i1b_05_protocol-orders` | `non-final credit attempted cleanup` |
| V14 | `execution_i1b_02_protocol-wake` | `multi-record publication must wake all waiters` |
| V17 | `execution_i1b_05_protocol-fit` | `adjusted fit did not return aligned address` |

The final-credit control waits for the first activation to park before allowing
the other to retire. The wake row parks both workers and holds the first
activation for the second dequeue. The fit row checks the exact adjusted
address, the short-by-one case, an empty span and an exact unadjusted fit.
P8 still checks placement, now starting with the block header.

After each run, feed its unmodified verbose V00 CTest log to
`python3 -IB test/execution/parallel_backend_trace.py PATH_TO_LOG`.
The comparison requires all four initial recordings and their four replays.
The sanitizer allocation skips extend to the two I1b allocation rows under TSan.

## Replay

Use the merged working tree with the frozen candidate source and an existing googletest checkout.
A bare checkout of `e17f64f` is not that candidate. Run only one replay at a time per source tree
and do not independently edit or build the source tree during replay. The tool restores and
verifies the source after each variant. The next build recompiles the restored source.

From the repository root, with Python 3.9 or newer:

```bash
python3 -B scripts/test_replay_parallel_backend_variants.py
python3 -B scripts/replay-parallel-backend-variants.py prepare
```

`prepare` uses the exact hunk offsets and context bytes with zero fuzz and validates the results
against the tracked manifest. It writes the prepared files to `build/i1a-variants/replay/prepared/`.
Keep source and patch bytes unchanged during transfer. V00 is built before variants unless
already recorded. A CTest skip is recorded as `not_run`; any other baseline failure stops the
replay. Keep `results.json` to resume against the same build, flags, environment and output
directory. Use a fresh output directory to repeat a recorded run. Preserve registration and
the per-test and wrapper timeouts. The command's `--timeout 120` is only the CTest default.
Run CTest with one job for the real thread-limit and sanitizer rows.

After a classifier change, run `python3 -B scripts/replay-parallel-backend-variants.py reclassify DIR...`
with one or more existing replay directories. It reads the saved CTest logs and XML without
running any commands, prints changed cells, and rewrites each `results.json` and `matrix.md`.

Only after an uncatchable interruption, first ensure the old build/test processes are gone.
Restore the source from `formal/parallel_backend/variants/input/default_pool.orig.cpp`, and byte
compare it before resuming. The tool refuses to overwrite an unexpected source.

## Five native containers

Run this from the merged source root on the Linux **host**, with Bash and Python 3.9+ and the five named images already available. The host runs Python in every lane. CMake and CTest run in the corresponding container, so neither the LLVM image nor the GCC or Zig images need Python. Run the lane calls serially.

```bash
root="$(pwd -P)"
review="$root/build/i1a-variants"
replay="$root/scripts/replay-parallel-backend-variants.py"
original="$root/formal/parallel_backend/variants/input/default_pool.orig.cpp"
mkdir -p "$review/logs"
python3 -B "$replay" prepare

# Keep the execution group, including its normal policy probes. Disable the
# unrelated test groups and examples. This does not disable language backports.
narrow=(
    -DFORGE_BUILD_TESTS=ON -DFORGE_BUILD_EXAMPLES=OFF
    -DFORGE_TEST_ENABLE_EXECUTION=ON -DFORGE_TEST_ENABLE_SIMD=OFF
    -DFORGE_TEST_ENABLE_CONSTANT_WRAPPER=OFF -DFORGE_TEST_ENABLE_UNIQUE_RESOURCE=OFF
    -DFORGE_TEST_ENABLE_SUBMDSPAN=OFF -DFORGE_TEST_ENABLE_LINALG=OFF
    -DFORGE_TEST_ENABLE_HIVE=OFF -DFORGE_TEST_ENABLE_FORGE=OFF
    -DFORGE_TEST_ENABLE_NATIVE_HANDOFF=OFF
)
fixtures=(test_execution_parallel_backend test_execution_parallel_backend_static)
control=test_execution_parallel_backend_sanitizer_control
mount=("${PODMAN:-podman}" run --rm --userns=keep-id -v "$root:/src:Z" -w /src -e LC_ALL=C)

replay_lane() {
    local lane="$1" image="$2" std="$3" profile="$4"
    shift 4
    local b="build/i1a-variants/i1a-replay-$lane"
    local -a runner=("${mount[@]}") targets=("${fixtures[@]}") env_args=()
    case "$lane" in llvm|asan|tsan) targets+=(test_execution_parallel_backend_experimental) ;; esac
    local -a config=(-DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD="$std" "${narrow[@]}" "$@")
    case "$profile" in
        tsan)
            runner+=(--cap-add=SYS_PTRACE -e TSAN_OPTIONS)
            targets+=("$control")
            env_args+=(--env 'TSAN_OPTIONS=halt_on_error=1 second_deadlock_stack=1')
            ;;
        asan)
            runner+=(--cap-add=SYS_PTRACE -e ASAN_OPTIONS -e UBSAN_OPTIONS)
            targets+=("$control")
            env_args+=(--env 'ASAN_OPTIONS=detect_container_overflow=0:abort_on_error=1'
                       --env 'UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1')
            ;;
        zig) runner+=(--env ZIG_GLOBAL_CACHE_DIR=/src/build/zig-cache); targets+=("$control") ;;
        plain) ;;
        *) return 2 ;;
    esac
    runner+=("$image")
    if [[ ! -f "$root/$b/CMakeCache.txt" ]]; then
        "${runner[@]}" bash -lc '
            set -eu
            profile=$1
            build=$2
            shift 2
            case "$profile" in
                tsan)
                    set -- "$@" "-DCMAKE_CXX_FLAGS=${CXXFLAGS:-} -fsanitize=thread -g -O1" \
                        "-DCMAKE_EXE_LINKER_FLAGS=${LDFLAGS:-} -fsanitize=thread"
                    ;;
                asan)
                    set -- "$@" "-DCMAKE_CXX_FLAGS=${CXXFLAGS:-} -fsanitize=address,undefined -fno-omit-frame-pointer -g -O1" \
                        "-DCMAKE_EXE_LINKER_FLAGS=${LDFLAGS:-} -fsanitize=address,undefined"
                    ;;
            esac
            cmake -S /src -B "$build" -G Ninja "$@"
        ' bash "$profile" "/src/$b" "${config[@]}" > "$review/logs/$lane-configure.log" 2>&1 || return
    fi
    python3 -B "$replay" run --source-root "$root" --build-dir "$root/$b" \
        --output-dir "$review/logs/$lane" --all --targets "${targets[@]}" \
        --regex '^execution_i1[ab]_' --timeout 120 --parallel 1 --build-jobs 4 \
        "${env_args[@]}" --map-path "$root" /src --prefix "${runner[@]}"
    local rc=$?
    cmp "$original" "$root/src/std/parallel_scheduler/default_pool.cpp" || return
    return "$rc"
}

replay_lane llvm     forge-llvm  26 plain -DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=ON
replay_lane zig      forge-zig   23 zig
replay_lane gcc-exec forge-gcc16 26 plain -DFORGE_TEST_REQUIRE_NATIVE_POLICIES=ON
replay_lane tsan     forge-tsan  26 tsan  -DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=ON
replay_lane asan     forge-asan  26 asan  -DFORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES=ON
```

- LLVM inherits `CC=clang`, `CXX=clang++`, and `CXXFLAGS=LDFLAGS=-stdlib=libc++` from its image. TSan and ASan inherit these too, then append the explicit flags above just as `verify-native.sh` does.
- Zig inherits `CC=zig-cc`, `CXX=zig-c++`, and `CFLAGS=CXXFLAGS="-fsanitize=undefined -fsanitize-trap=undefined"`. Build its UBSan trap control even though there is no reporting runtime. GCC-exec uses the GCC 16 image's default compiler and flags.
- Relative to the broad script, llvm and zig drop the non-execution test groups and examples. GCC-exec and TSan additionally turn off the otherwise enabled Forge test group. GCC-exec's four per-Forge-group `ON` arguments are unnecessary with that parent off. ASan additionally drops both the Forge and Hive groups and the separate SIMD build. No lane changes the I1a provider, test registration, policy requirements, compilation flags, sanitizer controls, or sanitizer environment. The I1a executables link the standard target, not the Forge targets. The narrowed build does not run package, io_uring, or other full-suite qualification checks.
- The sanitizer script conditionally retries a verified startup mapping failure under `setarch -R`. Replay records the first run as-is and stops at a bad baseline. Diagnose startup failures in the raw log before running a new comparison. Do not interpret a bad sanitizer baseline as a killed mutant.

If a configure fails, inspect its log. Configure a clean replay build directory before retrying, rather than reusing a partial cache. New or changed configure arguments should use a fresh build/output pair.

## GCC 16 ASan/LSan and UBSan, separately

Use the same host-shell setup above (`root`, `review`, `replay`, `original`, `narrow`, `fixtures`, `control`, `mount`). These two builds use `scripts/verify-i1a-gcc-sanitizers.sh` settings. Do not set a build type or add Clang's sanitizer environment. Apart from turning off unrelated CMake test groups/examples as above, the configure is the same. Keep ASan/LSan enabled together and UBSan in reporting mode.

```bash
gcc_sanitizer_replay() {
    local sanitizer="$1" b="build/i1a-variants/i1a-replay-gcc-$1"
    local -a runner=("${mount[@]}" forge-gcc16)
    if [[ ! -f "$root/$b/CMakeCache.txt" ]]; then
        "${runner[@]}" cmake -S /src -B "/src/$b" -G Ninja -DCMAKE_CXX_COMPILER=g++ \
            -DCMAKE_CXX_STANDARD=23 -DCMAKE_CXX_EXTENSIONS=OFF "${narrow[@]}" \
            "-DCMAKE_CXX_FLAGS=-O2 -g -fno-omit-frame-pointer -fsanitize=$sanitizer" \
            > "$review/logs/gcc-$sanitizer-configure.log" 2>&1 || return
    fi
    python3 -B "$replay" run --source-root "$root" --build-dir "$root/$b" \
        --output-dir "$review/logs/gcc-$sanitizer" --all --targets "${fixtures[@]}" "$control" \
        --regex '^execution_i1[ab]_' --timeout 120 --parallel 1 --build-jobs 4 \
        --map-path "$root" /src --prefix "${runner[@]}"
    local rc=$?
    cmp "$original" "$root/src/std/parallel_scheduler/default_pool.cpp" || return
    return "$rc"
}

gcc_sanitizer_replay address
gcc_sanitizer_replay undefined
```

The original GCC script assumes no sanitizer-option overrides. Use a clean container environment as above. The GCC script has no ptrace flag. The Clang ASan and TSan invocations above retain the ptrace capability their script requests.

## Set up the retained Windows and macOS trees

Start with the merged source, before replaying any variant. The verification wrappers stage the
working tree, including the new repository tool and variant files. They exclude ignored replay outputs.

```bash
mkdir -p build/i1a-variants/logs
: "${WIN_HOST:?set WIN_HOST}" "${MAC_HOST:?set MAC_HOST}"
FORGE_WINDOWS_USE_LOCAL_SOURCE=1 FORGE_WINDOWS_KEEP=1 FORGE_WINDOWS_BUILD_NAME=r \
    FORGE_WINDOWS_GENERATOR=Ninja FORGE_WINDOWS_CONFIGURATION=Debug \
    bash scripts/verify-windows-msvc-matrix.sh "$WIN_HOST" >build/i1a-variants/logs/windows-verify.log 2>&1
FORGE_MACOS_REF= FORGE_MACOS_KEEP=1 bash scripts/verify-macos-ssh.sh "$MAC_HOST" >build/i1a-variants/logs/macos-verify.log 2>&1
```

Keep the Windows build name short: with a long name the Debug Ninja object paths exceed the MSVC path limit (C1083). Use the exact source, build and `vcvars` paths printed by the Windows wrapper and the exact
kept directory printed by the macOS wrapper. A kept build must contain the signed I1a and I1b test
registrations. Use an installed Visual Studio generator instead of Ninja when needed and keep
`--config Debug` for the multi-config build.

## Windows (cmd.exe, Miniconda Python, MSVC)

In `cmd.exe` on the Windows host, replace the first three paths with the printed equivalents and use the same configuration as the wrapper (Debug here). Adjust the Miniconda path if it is not installed under the user profile.

```bat
set "SRC=C:\path\to\retained-source"
set "BLD=C:\path\to\retained-source\build\r"
set "VCVARS=C:\path\to\VC\Auxiliary\Build\vcvars64.bat"
set "REVIEW=%SRC%\build\i1a-variants"
set "REPLAY=%SRC%\scripts\replay-parallel-backend-variants.py"
set "ORIG=%SRC%\formal\parallel_backend\variants\input\default_pool.orig.cpp"
call "%USERPROFILE%\miniconda3\Scripts\activate.bat" base
call "%VCVARS%"
if not exist "%REVIEW%" mkdir "%REVIEW%"
python -B "%REPLAY%" prepare
fc /b "%SRC%\src\std\parallel_scheduler\default_pool.cpp" "%ORIG%"
python -B "%REPLAY%" run --source-root "%SRC%" --build-dir "%BLD%" --config Debug ^
  --output-dir "%REVIEW%\logs\msvc" --all --regex "^execution_i1[ab]_" --timeout 120 --parallel 1 --build-jobs 4 ^
  --targets test_execution_parallel_backend test_execution_parallel_backend_static
fc /b "%SRC%\src\std\parallel_scheduler\default_pool.cpp" "%ORIG%"
```

Use an output subdirectory per retained Windows build/version. Reuse the kept C++23 cache and MSVC environment. Do not reconfigure or build the entire smoke matrix. The script uses a plain smoke config, so there is no sanitizer control target. With Ninja, `--config Debug` is harmless when the kept build type is Debug. With the VS generator it selects both the build and CTest configuration.

## macOS (AppleClang ARM64)

Run on the Mac with the same CMake/Ninja path prefix used by the script. The retained directory contains `src`, `build-cxx23`, and `build-cxx26`. Replay both retained language modes separately. Both retain the script's AppleClang, Debug, native SDK and libc++ experimental policy settings.

```bash
export PATH="${FORGE_MACOS_PATH_PREFIX:-/opt/homebrew/bin:/usr/local/bin}:$PATH"
kept=/path/from/macos-kept-remote-directory
src="$kept/src"
review="$src/build/i1a-variants"
replay="$src/scripts/replay-parallel-backend-variants.py"
original="$src/formal/parallel_backend/variants/input/default_pool.orig.cpp"
mkdir -p "$review/logs"
python3 -B "$replay" prepare
cmp "$original" "$src/src/std/parallel_scheduler/default_pool.cpp"

mac_replay() {
    local std="$1"
    python3 -B "$replay" run --source-root "$src" --build-dir "$kept/build-cxx$std" \
        --output-dir "$review/logs/macos-cxx$std" --all --regex '^execution_i1[ab]_' \
        --timeout 120 --parallel 1 --build-jobs 4 \
        --targets test_execution_parallel_backend test_execution_parallel_backend_static test_execution_parallel_backend_experimental
    local rc=$?
    cmp "$original" "$src/src/std/parallel_scheduler/default_pool.cpp" || return
    return "$rc"
}
mac_replay 23
mac_replay 26
```

Windows and macOS are narrowed only at replay build/test time. They reuse the original cache, build the ordinary and static images with their transitive dependencies, and select I1a and I1b by name. macOS also builds the experimental policy image. Platform-specific skips and controls remain as configured by the original scripts.
