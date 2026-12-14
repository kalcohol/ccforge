# Parallel backend variant outcomes

Each cell counts the rows that did not pass, by class: **A** assertion, **S** sanitizer violation report, **K** sanitizer-runtime internal CHECK failure, **D** sanitizer deadly signal, **C** crash, **T** timeout, **P** trap, **B** build failure; `-` means every row the configuration ran passed. Only A and S are named failures under the kind gate. Raw runtime messages are kept with the replay logs, not here.

## After the step-5 fix pass (the post-fix replay)

Measured against the fixtures with P1-P4, P6 and P8, with P3 and P4 as strengthened in step 5. V18 and V19 are the confirming review's added variants (its A01 and A02); V18 is discharged by the model (N8) and has no designated C++ row.

| Variant | llvm | zig | gcc-exec | tsan | asan | gcc-address | gcc-undefined | msvc | macos-cxx23 | macos-cxx26 |
|---|---|---|---|---|---|---|---|---|---|---|
| V00 | - | - | - | - | - | - | - | - | - | - |
| V01 | - | - | - | - | - | - | - | - | - | - |
| V02 | - | - | - | - | - | - | - | - | - | - |
| V03 | - | - | - | - | - | - | - | - | - | - |
| V04 | - | - | - | - | - | - | - | - | - | - |
| V05 | - | - | - | - | - | - | - | - | - | - |
| V06 | A53 | A53 | A53 | A41 | A53 | A53 | A53 | A53 | A52 | A52 |
| V07 | A29 | A29 | A29 | A24 | A29 | A29 | A29 | A28 | A28 | A28 |
| V08 | A1 | A1 | A1 | - | A1 | A1 | A1 | A1 | A1 | A1 |
| V09 | - | - | - | S2 | - | - | - | - | - | - |
| V10 | T8 | T8 | T8 | T7 | T8 | T8 | T8 | T8 | T8 | T8 |
| V10b | - | - | - | - | - | - | - | - | - | - |
| V11 | A3 | A3 | A3 | - | A3 | A3 | A3 | A3 | A3 | A3 |
| V12 | - | - | - | - | - | - | - | - | - | - |
| V13 | A1 T1 | A1 T1 | A1 T1 | A1 | A1 T1 | A1 T1 | A1 T1 | A1 T1 | A1 T1 | A1 T1 |
| V14 | - | - | - | - | - | - | - | - | - | - |
| V16 | A1 | A1 | A1 | - | A1 | A1 | A1 | A1 | A1 | A1 |
| V17 | A2 | P2 | A2 | A1 | S2 | A2 | S2 | A2 | A2 | A2 |
| V18 | - | - | - | - | - | - | - | - | - | - |
| V19 | A1 | A1 | A1 | - | A1 | A1 | A1 | A1 | A1 | A1 |
| V15 | A41 | A41 | A41 | A31 | A41 | A41 | A41 | A41 | A40 | A40 |
| V99 | C47 | C47 | C47 | C37 | C47 | C47 | C47 | C47 | C46 | C46 |

### Designated rows

Classification of each designated row (section 6 of the [kind table](../KIND-TABLE.md#6-frozen-designation-list)) under the variants that the table names for it. `ok` = passed, `skip` = not run on that configuration.

| Variant | Row | llvm | zig | gcc-exec | tsan | asan | gcc-address | gcc-undefined | msvc | macos-cxx23 | macos-cxx26 | Expected |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| V06 | D1 `01_ordinary` | A | A | A | A | A | A | A | A | A | A | P1 assertion on every configuration |
| V06 | D4 `03_progress-first` | A | A | A | A | A | A | A | A | A | A | P1 assertion on every configuration |
| V06 | D5 `04_start-first` | A | A | A | A | A | A | A | A | A | A | P1 assertion on every configuration |
| V07 | D5 `04_start-first` | A | A | A | A | A | A | A | A | A | A | P1 assertion on D5-D8; D9 passes (legal control) |
| V07 | D6 `04_start-middle` | A | A | A | A | A | A | A | A | A | A | P1 assertion on D5-D8; D9 passes (legal control) |
| V07 | D7 `04_start-last` | A | A | A | A | A | A | A | A | A | A | P1 assertion on D5-D8; D9 passes (legal control) |
| V07 | D8 `04_start-persistent` | A | A | A | A | A | A | A | A | A | A | P1 assertion on D5-D8; D9 passes (legal control) |
| V07 | D9 `04_detach-retained` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | P1 assertion on D5-D8; D9 passes (legal control) |
| V08 | D10 `04_start-block` | A | A | A | skip | A | A | A | A | A | A | P3 assertion on D10 where it runs; D11 passes (legal reuse) |
| V08 | D11 `04_start-retry-waiters` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | P3 assertion on D10 where it runs; D11 passes (legal reuse) |
| V19 | D16 `05_spill-one-shot` | A | A | A | skip | A | A | A | A | A | A | P4 assertion on D16 where it runs; D17 passes (legal control) |
| V19 | D17 `05_spill-one-shot-control` | ok | ok | ok | skip | ok | ok | ok | ok | ok | ok | P4 assertion on D16 where it runs; D17 passes (legal control) |
| V09 | D12 `04_start-retry-block-control` | ok | ok | ok | S | ok | ok | ok | ok | ok | ok | P7: data-race reports required under tsan (D12 is an expected-failure row) |
| V09 | D13 `04_start-retry-ungated` | ok | ok | ok | S | ok | ok | ok | ok | ok | ok | P7: data-race reports required under tsan (D12 is an expected-failure row) |
| V11 | D14 `05_destroy-external-spill` | A | A | A | skip | A | A | A | A | A | A | existing assertions on D14 and D15; P4 assertion on D16; D17 passes |
| V11 | D15 `05_destroy-nested-spill` | A | A | A | skip | A | A | A | A | A | A | existing assertions on D14 and D15; P4 assertion on D16; D17 passes |
| V11 | D16 `05_spill-one-shot` | A | A | A | skip | A | A | A | A | A | A | existing assertions on D14 and D15; P4 assertion on D16; D17 passes |
| V11 | D17 `05_spill-one-shot-control` | ok | ok | ok | skip | ok | ok | ok | ok | ok | ok | existing assertions on D14 and D15; P4 assertion on D16; D17 passes |
| V15 | D1 `01_ordinary` | A | A | A | A | A | A | A | A | A | A | positive control: assertion on D1 |
| V16 | D3 `01_ordinary-allocations` | A | A | A | skip | A | A | A | A | A | A | existing assertion on D3 where it runs |
| V17 | D2 `01_ordinary-fit-spill` | A | P | A | A | S | A | S | A | A | A | P8 corroboration; UBSan reports or traps may end the row first |
| V17 | D3 `01_ordinary-allocations` | A | P | A | skip | S | A | S | A | A | A | P8 corroboration; UBSan reports or traps may end the row first |
| V10 | D18 `05_destroy-nested` | T | T | T | T | T | T | T | T | T | T | P5 corroboration only: D18 does not complete |
| V13 | D19 `04_start-core` | A | A | A | A | A | A | A | A | A | A | P6 corroboration only: the deadline assertion on D19 |

### Non-passing rows by configuration

**V06**

- llvm, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- zig, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- gcc-exec, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- tsan, A: `01_ordinary`, `01_ordinary-fit-spill`, `02_identity-concurrent`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-nested`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `06_exit-atexit-cold`, `06_exit-atexit-warm`, `06_exit-destructor-cold`, `06_exit-destructor-warm`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- asan, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- gcc-address, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- gcc-undefined, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- msvc, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-affinity-hc`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- macos-cxx23, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- macos-cxx26, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-reentry`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-system-error`, `04_start-zero`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-native-hc`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`

**V07**

- llvm, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- zig, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- gcc-exec, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- tsan, A: `01_ordinary`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-nested`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- asan, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- gcc-address, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- gcc-undefined, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-real-limit`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- msvc, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- macos-cxx23, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`
- macos-cxx26, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `03_progress-drain-one`, `04_start-bad-alloc`, `04_start-eagain`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-partial-waiters`, `04_start-persistent`, `04_start-retry-block-control`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-system-error`, `05_destroy-external-spill`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-stopped`, `05_destroy-value`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`, `06_exit-running`

**V08**

- llvm, A: `04_start-block`
- zig, A: `04_start-block`
- gcc-exec, A: `04_start-block`
- asan, A: `04_start-block`
- gcc-address, A: `04_start-block`
- gcc-undefined, A: `04_start-block`
- msvc, A: `04_start-block`
- macos-cxx23, A: `04_start-block`
- macos-cxx26, A: `04_start-block`

**V09**

- tsan, S: `04_start-retry-block-control`, `04_start-retry-ungated`

**V10**

- llvm, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- zig, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- gcc-exec, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- tsan, T: `01_ordinary`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- asan, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- gcc-address, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- gcc-undefined, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- msvc, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- macos-cxx23, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`
- macos-cxx26, T: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `05_destroy-nested`, `06_exit-foreign`, `06_exit-immediate`, `06_exit-quick`, `06_exit-return-queued`

**V11**

- llvm, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`
- zig, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`
- gcc-exec, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`
- asan, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`
- gcc-address, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`
- gcc-undefined, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`
- msvc, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`
- macos-cxx23, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`
- macos-cxx26, A: `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`

**V13**

- llvm, A: `04_start-core`
- llvm, T: `04_start-block-unrelated-array-control`
- zig, A: `04_start-core`
- zig, T: `04_start-block-unrelated-array-control`
- gcc-exec, A: `04_start-core`
- gcc-exec, T: `04_start-block-unrelated-array-control`
- tsan, A: `04_start-core`
- asan, A: `04_start-core`
- asan, T: `04_start-block-unrelated-array-control`
- gcc-address, A: `04_start-core`
- gcc-address, T: `04_start-block-unrelated-array-control`
- gcc-undefined, A: `04_start-core`
- gcc-undefined, T: `04_start-block-unrelated-array-control`
- msvc, A: `04_start-core`
- msvc, T: `04_start-block-unrelated-array-control`
- macos-cxx23, A: `04_start-core`
- macos-cxx23, T: `04_start-block-unrelated-array-control`
- macos-cxx26, A: `04_start-core`
- macos-cxx26, T: `04_start-block-unrelated-array-control`

**V16**

- llvm, A: `01_ordinary-allocations`
- zig, A: `01_ordinary-allocations`
- gcc-exec, A: `01_ordinary-allocations`
- asan, A: `01_ordinary-allocations`
- gcc-address, A: `01_ordinary-allocations`
- gcc-undefined, A: `01_ordinary-allocations`
- msvc, A: `01_ordinary-allocations`
- macos-cxx23, A: `01_ordinary-allocations`
- macos-cxx26, A: `01_ordinary-allocations`

**V17**

- llvm, A: `01_ordinary-allocations`, `01_ordinary-fit-spill`
- zig, P: `01_ordinary-allocations`, `01_ordinary-fit-spill`
- gcc-exec, A: `01_ordinary-allocations`, `01_ordinary-fit-spill`
- tsan, A: `01_ordinary-fit-spill`
- asan, S: `01_ordinary-allocations`, `01_ordinary-fit-spill`
- gcc-address, A: `01_ordinary-allocations`, `01_ordinary-fit-spill`
- gcc-undefined, S: `01_ordinary-allocations`, `01_ordinary-fit-spill`
- msvc, A: `01_ordinary-allocations`, `01_ordinary-fit-spill`
- macos-cxx23, A: `01_ordinary-allocations`, `01_ordinary-fit-spill`
- macos-cxx26, A: `01_ordinary-allocations`, `01_ordinary-fit-spill`

**V19**

- llvm, A: `05_spill-one-shot`
- zig, A: `05_spill-one-shot`
- gcc-exec, A: `05_spill-one-shot`
- asan, A: `05_spill-one-shot`
- gcc-address, A: `05_spill-one-shot`
- gcc-undefined, A: `05_spill-one-shot`
- msvc, A: `05_spill-one-shot`
- macos-cxx23, A: `05_spill-one-shot`
- macos-cxx26, A: `05_spill-one-shot`

**V15**

- llvm, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`
- zig, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`
- gcc-exec, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`
- tsan, A: `01_ordinary`, `01_ordinary-fit-spill`, `02_identity-concurrent`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-retry`, `05_destroy-value`, `06_exit-atexit-cold`, `06_exit-atexit-warm`, `06_exit-destructor-cold`, `06_exit-destructor-warm`, `06_exit-empty`, `06_exit-native-hc`
- asan, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`
- gcc-address, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`
- gcc-undefined, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-real-limit`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`
- msvc, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-affinity-hc`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`
- macos-cxx23, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`
- macos-cxx26, A: `01_ordinary`, `01_ordinary-allocations`, `01_ordinary-fit-spill`, `02_identity-cold`, `02_identity-concurrent`, `02_identity-warm`, `03_progress-drain-one`, `03_progress-drain-ungated`, `03_progress-first`, `03_progress-second`, `04_detach-retained`, `04_start-bad-alloc`, `04_start-block`, `04_start-concurrent-ungated`, `04_start-core`, `04_start-first`, `04_start-last`, `04_start-middle`, `04_start-one`, `04_start-partial-waiters`, `04_start-reentry`, `04_start-retry-ungated`, `04_start-retry-waiters`, `04_start-success-waiters`, `04_start-zero`, `05_destroy-nested`, `05_destroy-nested-spill`, `05_destroy-retry`, `05_destroy-value`, `05_spill-one-shot-control`, `06_exit-atexit-cold`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm`, `06_exit-destructor-warm-allocations`, `06_exit-empty`, `06_exit-native-hc`

### Rows run per configuration (V00)

- **llvm**: 57 run, 0 skipped
- **zig**: 59 run, 0 skipped
- **gcc-exec**: 57 run, 0 skipped
- **tsan**: 47 run, 13 skipped: `01_ordinary-allocations`, `02_identity-cold`, `02_identity-warm`, `04_start-block`, `04_start-block-unrelated-array-control`, `05_destroy-external-spill`, `05_destroy-nested-spill`, `05_spill-one-shot`, `05_spill-one-shot-control`, `06_exit-atexit-cold-allocations`, `06_exit-atexit-warm-allocations`, `06_exit-destructor-cold-allocations`, `06_exit-destructor-warm-allocations`
- **asan**: 61 run, 0 skipped
- **gcc-address**: 60 run, 0 skipped
- **gcc-undefined**: 59 run, 0 skipped
- **msvc**: 56 run, 0 skipped
- **macos-cxx23**: 55 run, 0 skipped
- **macos-cxx26**: 55 run, 0 skipped

### V99 (publication canary): rows that passed, so did not reach publication

- **llvm** (10): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-real-limit-restore-control`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`
- **zig** (12): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-real-limit-restore-control`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`, `control_ubsan-trap`, `remove_control_proofs`
- **gcc-exec** (10): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-real-limit-restore-control`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`
- **tsan** (10): `02_identity-exit-foreign`, `02_identity-static`, `04_start-eagain`, `04_start-persistent`, `04_start-real-limit-restore-control`, `04_start-retry-block-control`, `04_start-system-error`, `control_tsan-exit-race`, `control_tsan-thread-leak`, `remove_control_proofs`
- **asan** (14): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-real-limit-restore-control`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`, `control_asan`, `control_lsan`, `control_ubsan`, `remove_control_proofs`
- **gcc-address** (13): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-real-limit-restore-control`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`, `control_asan`, `control_lsan`, `remove_control_proofs`
- **gcc-undefined** (12): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-real-limit-restore-control`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`, `control_ubsan`, `remove_control_proofs`
- **msvc** (9): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`
- **macos-cxx23** (9): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`
- **macos-cxx26** (9): `02_identity-exit-foreign`, `02_identity-static`, `04_start-block-unrelated-array-control`, `04_start-eagain`, `04_start-persistent`, `04_start-retry-block-control`, `04_start-system-error`, `05_destroy-external-spill`, `05_spill-one-shot`

## After step 2 (the step-3 post-replay)

Measured against the step-2 fixtures, before the step-5 changes to P3 and P4. Reclassified with the step-5 replay tool: V10's `01_ordinary-allocations` row is a timeout (the earlier parser read the wrapped CMake status as a crash).

| Variant | llvm | zig | gcc-exec | tsan | asan | gcc-address | gcc-undefined | msvc | macos-cxx23 | macos-cxx26 |
|---|---|---|---|---|---|---|---|---|---|---|
| V00 | - | - | - | - | - | - | - | - | - | - |
| V01 | - | - | - | - | - | - | - | - | - | - |
| V02 | - | - | - | - | - | - | - | - | - | - |
| V03 | - | - | - | - | - | - | - | - | - | - |
| V04 | - | - | - | - | - | - | - | - | - | - |
| V05 | - | - | - | - | - | - | - | - | - | - |
| V06 | A53 | A53 | A53 | A41 | A53 | A53 | A53 | A53 | A52 | A52 |
| V07 | A29 | A29 | A29 | A24 | A29 | A29 | A29 | A28 | A28 | A28 |
| V08 | A1 | A1 | A1 | - | A1 | A1 | A1 | A1 | A1 | A1 |
| V09 | - | - | - | S2 | - | - | - | - | - | - |
| V10 | T8 | T8 | T8 | T7 | T8 | T8 | T8 | T8 | T8 | T8 |
| V10b | - | - | - | - | - | - | - | - | - | - |
| V11 | A3 | A3 | A3 | - | A3 | A3 | A3 | A3 | A3 | A3 |
| V12 | - | - | - | - | - | - | - | - | - | - |
| V13 | A1 | A1 | A1 | A1 | A1 | A1 | A1 | A1 | A1 | A1 |
| V14 | - | - | - | - | - | - | - | - | - | - |
| V16 | A1 | A1 | A1 | - | A1 | A1 | A1 | A1 | A1 | A1 |
| V17 | A2 | P2 | A2 | A1 | S2 | A2 | S2 | A2 | A2 | A2 |
| V15 | A41 | A41 | A41 | A31 | A41 | A41 | A41 | A41 | A40 | A40 |
| V99 | C47 | C47 | C47 | C37 | C47 | C47 | C47 | C47 | C46 | C46 |

## Before step 2 (step 0)

Measured against the frozen candidate-3 fixtures before step 2. V16 and V17 come from the step-0 extension run. The signed kind table cites these cells. Reclassified with the step-5 replay tool, as above.

| Variant | llvm | zig | gcc-exec | tsan | asan | gcc-address | gcc-undefined | msvc | macos-cxx23 | macos-cxx26 |
|---|---|---|---|---|---|---|---|---|---|---|
| V00 | - | - | - | - | - | - | - | - | - | - |
| V01 | - | - | - | - | - | - | - | - | - | - |
| V02 | - | - | - | - | - | - | - | - | - | - |
| V03 | - | - | - | - | - | - | - | - | - | - |
| V04 | - | - | - | - | - | - | - | - | - | - |
| V05 | - | - | - | - | - | - | - | - | - | - |
| V06 | C1 | - | C1 | K5 | D51 | D51 | - | - | - | - |
| V07 | - | - | - | K3 | K1 D26 | K1 D26 | - | - | - | - |
| V08 | C1 | C1 | C1 | - | D1 | D1 | C1 | C1 | C1 | C1 |
| V09 | - | - | - | S2 | - | - | - | - | - | - |
| V10 | T8 | T8 | T8 | T7 | T8 | T8 | T8 | T8 | T8 | T8 |
| V10b | - | - | - | - | - | - | - | - | - | - |
| V11 | A2 | A2 | A2 | - | A2 | A2 | A2 | A2 | A2 | A2 |
| V12 | - | - | - | - | - | - | - | - | - | - |
| V13 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 |
| V14 | - | - | - | - | - | - | - | - | - | - |
| V16 | A1 | A1 | A1 | - | A1 | A1 | A1 | A1 | A1 | A1 |
| V17 | - | P2 | - | - | S2 | - | S2 | - | - | - |
| V15 | A40 | A40 | A40 | A31 | A40 | A40 | A40 | A40 | A39 | A39 |
| V99 | C46 | C46 | C46 | C37 | C46 | C46 | C46 | C46 | C45 | C45 |

## I1b bulk replay

The first replay of the revised recorder used candidate `aef98f1f` and V00
`737ba0d6e508a209f662a502a0fc4bd7131fd51cf492f0d06cad39a98ca6154a`.
The preceding tables are historical. The [current procedure](README.md#i1b-designated-additions)
adds the bulk checks to the original selection. These are counts of non-passing
rows on deliberately modified sources. They include incidental failures.
Only the designated checks below support the C++ verdicts.

| variant | llvm | zig | gcc-exec | tsan | asan | gcc-address | gcc-undefined | msvc | macos-cxx23 | macos-cxx26 |
|---|---|---|---|---|---|---|---|---|---|---|
| V00 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| V01 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| V02 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| V03 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| V04 | 7 | 6 | 9 | 10 | 12 | 12 | 8 | 7 | 7 | 7 |
| V05 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| V06 | 69 | 68 | 69 | 55 | 69 | 69 | 69 | 69 | 68 | 68 |
| V07 | 34 | 33 | 34 | 29 | 34 | 34 | 34 | 33 | 33 | 33 |
| V08 | 1 | 1 | 1 | 0 | 1 | 1 | 1 | 1 | 1 | 1 |
| V09 | 0 | 0 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 0 |
| V10 | 13 | 12 | 13 | 11 | 12 | 12 | 12 | 12 | 12 | 12 |
| V10b | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| V11 | 4 | 4 | 4 | 0 | 4 | 4 | 4 | 4 | 4 | 4 |
| V12 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| V13 | 2 | 2 | 2 | 1 | 2 | 2 | 2 | 2 | 2 | 2 |
| V14 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 |
| V15 | 48 | 48 | 48 | 36 | 48 | 48 | 48 | 48 | 47 | 47 |
| V16 | 4 | 4 | 4 | 1 | 4 | 4 | 4 | 4 | 4 | 4 |
| V17 | 4 | 4 | 4 | 2 | 4 | 4 | 4 | 4 | 4 | 4 |
| V18 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| V19 | 1 | 1 | 1 | 0 | 1 | 1 | 1 | 1 | 1 | 1 |
| V99 | 62 | 61 | 62 | 50 | 62 | 62 | 62 | 62 | 61 | 61 |

All 220 builds succeeded. The row counts per variant in column order are
75, 76, 75, 78, 79, 78, 77, 74, 73 and 73. The 16,676 results include
15 allocation skips per variant on TSan, including both bulk allocation rows.
V00 passed every applicable row. V01, V02, V03 and V12 survived on the same
inputs, as required by the [FORM records](../FORM-RECORDS.md#i1b-form-reassessment).

Of the original designated comparisons, 231 matched and nine retained their TSan skips.
The new pairs produced 30 named assertions, one per row and configuration.

| Variant | Row suffix | Named assertion on the variant | V00 |
|---|---|---|---|
| V04 | `05_protocol-orders` | `non-final credit attempted cleanup` | Passed |
| V14 | `02_protocol-wake` | `multi-record publication must wake all waiters` | Passed |
| V17 | `05_protocol-fit` | `adjusted fit did not return aligned address` | Passed |

P8 on V17 retains the ordinary-fit checks. The first placement is now the
header in the operation block. Its alignment report on the two reporting
UBSan configurations and the trap on Zig remain separate from the new
pre-construction assertion. No trap, timeout or crash was counted as a named
assertion. CTest logs, row classifications and exit status were checked
against the designated outcomes. The other new observations involved V04,
V06, V07, V10, V11, V14, V15, V16, V17 and V99. Their incidental counts may
vary with scheduling.

Each V00 log supplied four paired runs to the [trace comparison](../../../test/execution/parallel_backend_trace.py).
Two claim-first and two cancel-first recordings per configuration matched
the bounded model, as did their replays. The comparison covers these controlled
schedules. It does not establish exhaustive runtime schedule coverage.

## Worker policy replay

The pool at `120d29c7` has V00 digest
`e64803c9cd017755239d79342477b524e10d7ddfa6e16b08a0f58a610b0c46d6`.
The 21 patches retain their edits and context with updated hunk positions.
The parser test for the separate worker policy runs outside the designated
selection. It cannot substitute for a pool check.

The [bulk replay](#i1b-bulk-replay) supplies the historical reference.
The same ten configurations and 22 source forms produced 16,676 cells.
V00 passed the applicable rows. The designated comparisons produced 261
matches and the same nine allocation skips on TSan. V01, V02, V03 and V12
still survived on the corresponding inputs. The named assertions for V04,
V14 and V17 were checked independently of other failures. In each
configuration the four controlled recordings and four replays agreed with
the bounded model.
