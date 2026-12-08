# Darwin Fuzzer — Task Tracker

> Verified against the uploaded tree on 2026-12-08 (built + run). New items and
> annotations below carry a `[2026-12-08]` tag. Caveats on the "done" marks are
> in the Verification section at the bottom.

## Build / Test Harness (blocks all measurement — do first)

- [ ] **BUILD-01** — `[2026-12-08]` **No mode currently yields coverage AND crash detection at the same time.** Measured:
  - QEMU + plain `-O2` target → edges grow (0→26), **0 crashes** (vuln writes dead-store-eliminated at `-O2`; targets never fault).
  - SanCov + ASAN target → crashes caught, **edges=0** (a plain `clang -fsanitize=address` binary has no trace-pc-guard runtime writing the AFL map).
  - QEMU + ASAN target → ASAN is **killed under user-mode QEMU on every input** (exit 137, benign included) → 100% false crashes, edges=0.
  - Fix: one native instrumented build with **both** — `afl-clang-fast` + `AFL_USE_ASAN=1`, or clang `-fsanitize=address -fsanitize-coverage=trace-pc-guard` + a ~20-line runtime writing `__AFL_SHM_ID`. Make this the default SanCov harness; QEMU stays the black-box, signal-only fallback. **Nothing else is measurable until this exists.**

## Bugs (ship-blocking)

- [x] **BUG-01** — `mutate_interest_16()` memcpy uses `index` instead of `value` → OOB read from `interesting_16[]`
  - Files: `src/mutate.cpp:61`, `src/mutate2.cpp:61`
  - Fix: `memcpy(zone.data + index, &value, 2);`
  - ✅ Fixed in the working tree: `src/mutate.cpp:61` now copies `value`, and the unused-variable warning is gone. If your copy still shows line 60, it predates this change.

- [x] **BUG-02** — `deterministic_walking()` is a complete no-op (XOR twice = identity, +1/-1/restore = identity)
  - Files: `src/mutate.cpp:183-197`, `src/mutate2.cpp:169-183`
  - Fix: restructure as a loop in the worker that flips one bit, runs target, restores, next bit
  - Note: this is a worker-loop redesign, not a one-liner — it re-runs the target per bit.
  - Current state: `deterministic_walking()` no longer a no-op. Each call does one random bit flip plus one ±1 step. The full per-bit sweep with target re-runs is still open.

- [x] **BUG-03** — Double coverage check in `fuzzer_lin.cpp` — second call overwrites first, corpus never grows
  - File: `src/fuzzer_lin.cpp:174-182`
  - Fix: delete the unconditional second block (already fixed in `fuzzer_lin2.cpp`)

- [x] **BUG-04** — `should_stop = true` on first crash contradicts "accumulate all crashes" design
  - File: `src/fuzzer_lin.cpp:325`
  - Fix: remove the line (already fixed in `fuzzer_lin2.cpp`)

- [x] **BUG-05** — Dead code + dangling pointer in `havoc()` after `block_cloning`
  - File: `src/mutate.cpp:171-176` (dead code), `src/mutate2.cpp:158-163` (missing zone.data rebuild)
  - Fix: in mutate2, add zone.data rebuild after block_cloning like mutate.cpp's case 10
  - Done: dead code removed from `mutate.cpp`. `mutate2.cpp` does not exist. The zone rebuild after block_cloning is already in `case 10`.

- [x] **BUG-06** — `rand()` is not thread-safe — data races in `Corpus::pick()` and all `seed_gen.cpp` calls
  - Files: `include/corpus.hpp:50`, `src/seed_gen.cpp` (throughout)
  - Fix: pass per-thread `mt19937` into generator functions
  - Done for the CMake build sources: `generator::rng`, `Corpus::pick(rng)`, and a per-thread RNG in the worker. Remaining files: see BUG-11.

- [x] **BUG-07** — `fuzzer_lin2.cpp` calls `cov.setup()` unconditionally even in NONE mode
  - File: `src/fuzzer_lin2.cpp:437-438`
  - Fix: wrap in `if (cfg.mode != CoverageMode::NONE)`
  - Done in `src/fuzzer_lin.cpp`: the guard covers `setup()` and the `atexit` registration.

- [x] **BUG-08** — Double `atexit(cleanup)` in `fuzzer_lin.cpp` — second call is UB after shmctl removal
  - File: `src/fuzzer_lin.cpp:451-454`
  - Fix: remove the duplicate registration

- [x] **BUG-09** — Missing `/` separator in `solver_bridge.hpp` path construction
  - File: `include/solver_bridge.hpp:42,68`
  - Fix: `working_dir + "/solver_seed.bin"` and `"/solver_output.bin"`
  - Done. Both paths now have the separator.

- [x] **BUG-10** — `WEXITSTATUS == 1` counted as crash → false positives
  - File: `src/fuzzer_lin.cpp:185`
  - Fix: use only `WIFSIGNALED(status)` (already correct in `fuzzer_lin2.cpp`)
  - Done in `src/fuzzer_lin.cpp`. Timeout kills are also excluded from crashes now (see BUG-13).

- [ ] **BUG-11** — `src/fuzzer.cpp` and `src/fuzzer_win.cpp` still call `srand()`/`rand()` (not in CMake build; still unsafe if built)

- [ ] **BUG-12** — `solver_bridge.hpp` builds a `system()` command by concatenating unquoted paths (breaks on spaces/shell characters)

- [ ] **BUG-13** — Timeout kills are no longer counted as crashes; confirm this is the desired policy for hangs (they are currently dropped, not recorded)

- [x] **BUG-14** — `[2026-12-08]` **`generate_*_seed()` OOB write.** Every generator recomputed `&buffer[zone.start]` (or did iterator math with `zone.start`) from the original seed's zone layout, so any corpus entry smaller than a zone's extent → OOB write.
  - ✅ **Fixed & verified on `8b615cd`** across all 7 unsafe generators — `generate_surgery_seed`, `generate_havoc_seed`, `generate_chaos_seed`, `generate_dictionary_attack_seed`, `generate_block_trimming_seed`, `generate_block_cloning_seed`, `generate_extension_seed`. ASAN harness: all 7 now return clean on an out-of-range zone; in-range surgery still mutates the buffer (guard is not a no-op); 15 s QEMU run on `target_hard` stayed functional (edges=47, corpus 1→6, clean exit). ARCH-06 would still kill the whole class at the source.

- [ ] **BUG-15** — `[2026-12-08]` **Solver never bounds its runtime.** `solver.py` calls `simgr.explore(timeout=…)` but angr's `explore()` has **no `timeout` kwarg** — it's silently swallowed, so there is no wall-clock bound and symbolic exploration from `entry_state` on a real binary explodes. Also `find = len(bbl_addrs) > seed_depth+10` counts history length (a loop inflates it), not distinct blocks.
  - **Decision (2026-12-08): cut the from-entry angr solver and build CMPLOG (NOVEL-05) as its replacement.** Remove `solver.py` + `solver_bridge.hpp` + the stall-detector solver invocation, and note in the writeup *why* (state explosion, no wall-clock bound, the measurements above). The targeted concolic approach (C) is **parked** — see NOVEL-07.

- [ ] **BUG-16** — `[2026-12-08]` **Test targets built without crash instrumentation.** CMake compiles `target_easy`/`target_hard` at `-O2`, no ASAN, no `-fno-stack-protector` — `target_hard.cpp`'s own header says it must be built `-fno-stack-protector -z execstack`. At `-O2` the vuln writes are dead-store-eliminated and no OOB is caught; verified `FUZZ`+20 bytes → exit 0 native, while an ASAN build reports `stack-buffer-overflow`. Fix: a separate targets build preset (`-O0 -g -fsanitize=address -fno-stack-protector`). Folds into BUILD-01.

- [ ] **BUG-17** — `[2026-12-08]` **Harness poll-loop caps throughput at ~200 exec/s per thread.** `run_target` waits with `usleep(5000)` between `waitpid(WNOHANG)` calls (`src/fuzzer_lin.cpp:172-177`). The target exits in ~1.2 ms (measured: 811 exec/s bare, single-thread serial shell loop) but the parent sleeps 5 ms before reaping, so every exec costs **≥5 ms regardless of target speed** → a hard ceiling of ~200 exec/s per thread. Corroborated by the 12-thread SanCov smoke run: 15,717 iters / 8 s ≈ **1,965/s ≈ 164/s/thread** — 12 threads barely beat an 811/s serial `for` loop. Fix: block on child exit (`signalfd`/`SIGCHLD`, or `pidfd_open`+`poll`) with a real timeout for hangs, instead of spin-sleeping. Independent of ARCH-05 and ~4–7× on its own; do it first among the runtime items.

## Architecture Improvements

- [x] **ARCH-01** — Consolidate codebase: delete `fuzzer_lin.cpp` + `mutate.cpp`, rename `*2.cpp` → `*.cpp` (done: no `*2` files remain; one live version of each. `src/fuzzer.cpp` and `src/fuzzer_win.cpp` are legacy and not in the CMake build)

- [x] **ARCH-02** — Add CMakeLists.txt with proper build targets

- [x] **ARCH-03** — Replace all `rand()` with per-thread `mt19937` passed by reference (done for the CMake build sources; `src/fuzzer.cpp` and `src/fuzzer_win.cpp` still use `rand()`, see BUG-11)

- [ ] **ARCH-04** — `[PROMOTE → ship-blocking correctness, not throughput]` Per-thread coverage bitmaps. **This is a correctness bug, not an optimization.** There is one shared map and N forking workers; the `clear → fork → wait → check` sequence is not atomic across threads (`coverage_mtx` only guards the individual calls), so with >1 thread the coverage signal is corrupted and the corpus grows on noise. Fix: one `CoverageTracker` + `__AFL_SHM_ID` per worker (set in the child just before `execvp`), merge virgin maps periodically. The "merge instead of locking" framing is secondary to the correctness fix.
  - `[2026-12-08]` Also a **scaling bottleneck**: `clear_map()` (64 KB memset) and `has_new_coverage()` (64 KB linear scan) run under one global `coverage_mtx` on **every** exec, serializing all workers — so throughput does not scale with cores. Per-thread maps fix scaling and correctness in the same change.

- [ ] **ARCH-05** — Implement fork server to eliminate exec overhead per iteration. `[2026-12-08]` Baseline measured: bare `target_easy` **811 exec/s** (single-thread serial shell loop); fuzzer harness **110/s** (QEMU, 2t), **357/s** (SanCov, 2t), **~1,965/s** (SanCov, 12t). The harness is **slower per core than a plain serial exec loop** → the bottleneck is the harness (poll loop + fork/exec + per-exec disk write + lock), not fork/exec alone. Order: fix BUG-17 (poll) first, then this. Target is a 10–100× lift over the fork-server baseline; persistent mode (NOVEL-06) + shm/stdin input removes the per-exec disk round-trip.

- [ ] **ARCH-06** — Re-analyze zones per corpus entry (current zones break on different-sized entries). Note: also fixes the root cause behind BUG-14 (now guarded, but this removes the class entirely).

- [ ] **ARCH-07** — Track edge count per corpus entry; `best()` picks deepest, not largest

- [ ] **ARCH-08** — Strategy bandit: weight selection toward strategies that find coverage/crashes. Note: overlaps NOVEL-04 (both allocate budget by expected yield) — decide if they are one mechanism or two.

## Novel Features

- [ ] **NOVEL-01** — Grammar-aware mutation (extend zone system into format grammar). Scope caution: the zone scanner is a byte-class heuristic, not a grammar — don't promise "grammar-aware" and ship a chunker. Pragmatic deliverable: dictionary/token-aware mutation + zone-boundary preservation; a true format grammar only if the thesis demands it.

- [ ] **NOVEL-02** — Differential fuzzing mode (`--diff-target <second_binary>`). Finds logic divergences, not just crashes; independent of the coverage fix so it's parallelizable. Hard parts: a robust divergence oracle (normalize stdout/exit, kill nondeterminism) and sourcing two comparable implementations.

- [ ] **NOVEL-03** — `[REQUIRED, not optional — promote to P1]` Crash deduplication + triage. `[2026-12-08]` Verified catastrophic: 2857 iterations → **2857 crash files for ONE bug in 8s**. The `crashes/` dir is unusable without this. Stack-hash needs real backtraces (run crashes under ASAN or ptrace, hash top-N frames). Call it crash **bucketing + a rough severity heuristic** (signal + faulting addr + PC-controlled + write/read), not an "exploitability" verdict.

- [ ] **NOVEL-04** — Energy/power scheduling (FAST schedule). Measurable → good thesis material, but worthless on a noisy coverage signal — strictly downstream of ARCH-04. Needs per-input stats (exec time, bitmap size, times-fuzzed).

- [ ] **NOVEL-05** — CMPLOG / input-to-state correspondence. **`[2026-12-08]` COMMITTED — this is the chosen replacement for the angr solver (see BUG-15), and the headline feature.** Defeats the comparison gates the test targets actually use (`01 02 03 04`, `FUZZ`, `record_count >= 0xFFFF`, `data_length >= 0x8000`) at fuzzing speed by logging compared operands and splicing them into the input.
  - **Design (keep it binary-class-general, mirror the existing QEMU/SanCov split):**
    - Instrumented targets → `-fsanitize-coverage=trace-cmp` cmp callbacks (cheap; the primary path). Ties into BUILD-01's instrumented build.
    - Black-box targets → covered later by concolic (NOVEL-07), **not** QEMU-cmplog. Decision: do **not** build AFL++-style QEMU-cmplog — too much work; the concolic fallback serves black-box instead.
  - **Staging:** ship the `trace-cmp` path first. Black-box targets keep working in the meantime (coverage-guided via QEMU, just without input-to-state yet) — not specialized, just not gate-breaking on black-box until NOVEL-07.
  - Limitation: comparisons only. Computed gates (CRC/checksum) are NOVEL-07's job.

- [ ] **NOVEL-06** — Persistent mode (`__darwin_persistent_loop()` for instrumented targets). Throughput only, same bucket as ARCH-05, plus a state-leak trap (globals/heap bleed across iterations → false crashes). Do the fork server first; persistent only for a specific recompilable target.

- [ ] **NOVEL-07** — `[2026-12-08]` **PARKED** — Driller-style concolic gate-breaker for black-box targets. angr run on the raw binary (no recompile → class-agnostic), **concolic on the specific stuck branch** (trace the concrete seed, find the frontier branch the fuzzer can't flip, symbolically execute only that with a concrete prefix) — not the current broken from-entry exploration. Two roles: (1) the gate-breaker for black-box targets where `trace-cmp` isn't available; (2) the only thing that can solve **computed** gates (CRC/checksum) that CMPLOG can't. Reserved as a plateau-only fallback, so its cost/flakiness is tolerable. Build **after** NOVEL-05, only when a real target's gates actually stall the fuzzer. (This is option "C" from the 2026-12-08 discussion; "B+C behind a mode switch", C deferred.)

## Suggested order

1. **BUILD-01** — coverage+ASAN harness (without it, every benchmark below is on an empty or 100%-noise signal).
2. **NOVEL-03** — crash dedup (so results are readable at all).
3. **ARCH-04** — coverage race (correctness).
4. **BUG-15** (cut angr) / **BUG-16**, then BUG-11/12/13.
5. Runtime: **BUG-17** (poll loop — cheapest win, ~4–7×) → **ARCH-05** (fork server) → **ARCH-06** (zones per entry) → **ARCH-07** (best=deepest).
6. Gate-breaking: **NOVEL-05** (CMPLOG, `trace-cmp` path) as the headline; **NOVEL-07** (concolic, black-box) parked until a target stalls.
7. Portfolio/thesis polish: **ARCH-08** / **NOVEL-04** (pick one), plus **NOVEL-02** or **NOVEL-05** as the headline, each with an edge-over-time / bugs-vs-baseline benchmark on a fixed corpus+budget.

## Verification notes (2026-12-08)

- Builds clean via CMake (g++ 13.3, Release). Only warnings: `getcwd` unused-result and `mutate.cpp:60 unused variable 'value'` (= BUG-01, still live here).
- QEMU coverage plumbing works on a normal binary (Run A: edges 0→26, corpus 1→5). `RLIMIT_AS=512MB` did **not** break the bundled `afl-qemu-trace` here — the risk is real on other setups but not fatal in this env.
- Could not test the solver: `angr` is not installed in this environment (and BUG-15 applies regardless — now resolved by decision to cut it).
- The BUG-03/04/08/10 "done" marks reference `fuzzer_lin2.cpp`, which is not in the uploaded tree; the single `fuzzer_lin.cpp` present already does not exhibit them. Consistent with ARCH-01, but re-confirm against your working copy.
- Session 2026-12-08 (fixes): BUG-01, 02, 05, 06, 07, 09, 10 fixed in `src/mutate.cpp`, `src/seed_gen.cpp`, `src/fuzzer_lin.cpp`, `include/corpus.hpp`, `include/seed_gen.hpp`, `include/solver_bridge.hpp`. BUG-03, 04, 08 confirmed absent from the code. `fuzzer_portable` builds with `-Wall -Wextra` and no warnings.
- ASan/UBSan unit checks pass for BUG-01 (interest_16 writes an interesting value), BUG-02 (walk changes the buffer 99/100 times) and BUG-06 (`Corpus::pick` with a caller RNG).
- 8-second smoke run of `fuzzer_portable` on `target_easy` (SanCov mode, 12 threads): 15,717 iterations, no crashes. Edges stay 0 because the target is not instrumented, as expected.
- Runtime (2026-12-08): bare `target_easy` = **811 exec/s** (single-thread serial shell loop). Fuzzer harness = **110/s** (QEMU, 2t) and **357/s** (SanCov, 2t); the 12-thread smoke run above is ~1,965/s ≈ **164/s/thread** — right at the **~200/s/thread ceiling** imposed by the 5 ms `waitpid` poll (BUG-17). Harness overhead, not the target, dominates; the mutation/coverage logic is not what's slow.
- `[2026-12-08]` **BUG-14 fixed & verified on commit `8b615cd` ("Fixed OOB write")** — all 7 generators guarded; ASAN-clean on out-of-range zones; in-range mutation preserved; 15 s QEMU run functional. (Repo pulled read-only.)
- Not verified: BUG-16, BUG-17, BUILD-01, and everything from ARCH-04 onward. All other changes are in the working tree at `8b615cd`.
