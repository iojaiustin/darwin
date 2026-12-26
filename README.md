# Darwin

A coverage-guided, multithreaded fuzzer written from scratch in C++.

The name is the design. Darwin runs an evolutionary loop: it **mutates** inputs, measures their **fitness** by whether they reach new code, and **selects** the survivors - inputs that hit new edges enter the corpus and become parents for the next generation; the rest die off. The corpus is the gene pool, code coverage is the selection pressure, and each generation drifts toward inputs that explore deeper into the target.

It's a study build of the modern greybox-fuzzing stack - AFL-style coverage, RedQueen-style input-to-state, and a hand-rolled forkserver - implemented end to end rather than wired together from existing tools, as a way to understand each piece by building it.

---

## Features

- **Two coverage backends**
  - *SanCov mode* - runs an instrumented binary directly (via `afl-c++` / LLVM-PCGUARD), with AddressSanitizer as the crash oracle. Fast, precise, needs source.
  - *QEMU mode* - wraps an uninstrumented binary in `afl-qemu-trace` for black-box coverage. No source required.
- **Zone-aware mutation** - a seed scanner classifies input bytes into structural zones (header / numeric / text / data), and 13 mutation strategies (havoc, surgery, interest values, dictionary, endianness, block clone/trim, etc.) mutate with respect to that structure instead of blindly.
- **AFL-style shared-memory coverage** - a 64 KB edge bitmap, one per worker thread, so parallel workers never race on the map.
- **Crash deduplication & triage** - crashes are bucketed by an ASAN-derived signature: bug class + access type + the top normalized stack frames (module+offset, stable under PIE with `symbolize=0`). Hundreds of raw crashes collapse to the handful of *distinct* bugs behind them.
- **CMPLOG / input-to-state** - a self-contained `trace-cmp` runtime captures comparison operands at runtime and splices the compared-against constants back into the input at the matching offsets, defeating magic-value and checksum gates that blind mutation cannot guess.
- **Forkserver** - a hand-written fork-per-exec forkserver (own 4-byte protocol) keeps the target warm and forks a fresh child per test case, skipping `execve` + linker + libc/ASAN init on every iteration.
- **Flexible input delivery** - file-argument (default) or stdin (`--stdin`).

---

## Build

The quickstart targets the bundled demo program `target_hard`, which plants several memory-safety bugs behind structured parsing gates.

```bash
mkdir -p build

# 1. coverage + crash-oracle target (ASAN + forkserver stub)
clang++ -O0 -g -I include -c src/darwin_forkserver.cpp -o /tmp/darwin_fs.o
AFL_USE_ASAN=1 afl-c++ -O0 -g -I include target/target_hard.cpp /tmp/darwin_fs.o -o build/target_hard_cov

# 2. CMPLOG target (input-to-state) - trace-pc-guard activates trace-cmp
clang++ -O0 -g -I include -c src/cmplog_rt.cpp -o /tmp/cmplog_rt.o
clang++ -O0 -g -I include -fsanitize-coverage=trace-pc-guard,trace-cmp \
    -c target/target_hard.cpp -o /tmp/th.o
clang++ /tmp/th.o /tmp/cmplog_rt.o -o build/target_hard_cmplog

# 3. the fuzzer
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j
```

Targets are built `-O0`: at `-O1`/`-O2` the compiler dead-store-eliminates writes to unread buffers and the planted bugs vanish. `afl-c++` (from AFL++) and `afl-qemu-trace` must be on `PATH`.

> **Note:** build the fuzzer `RelWithDebInfo`, not `Release`. Plain `-O2` trips a parked multicore heap bug (see [Known limitations](#known-limitations)).

## Run

```bash
./build/gen_seed hard                 # writes a structured 24-byte seed_hard.bin

./build/fuzzer_portable \
    --target build/target_hard_cov \
    --seed   seed_hard.bin \
    --output out \
    --mode   sancov \
    --cmplog build/target_hard_cmplog
```

Distinct bugs are reported as they're found and saved under `out/crashes/`.

### Options

| Flag | Meaning |
|------|---------|
| `--target <bin>` | Target binary |
| `--seed <file>` | Starting seed |
| `--output <dir>` | Output directory (corpus + crashes) |
| `--mode qemu\|sancov` | Coverage backend |
| `--cmplog <bin>` | Enable input-to-state, using the `trace-cmp`-built target |
| `--stdin` | Deliver input on stdin instead of as a file argument |
| `--threads N`, `-j N` | Worker threads (default: all cores) |
| `--timeout <sec>` | Stop after N seconds (0 = run forever) |

---

## Benchmarks

Two results on the `target_hard` demo, 12 threads. Both are deliberately *small* targets - the point is the delta, not the absolute rate.

**Input-to-state opens gates blind mutation cannot.** A vulnerability was planted behind a non-round 4-byte magic (`tag == 0xCAFEBABE`), a ~2⁻³² guess for blind search:

| | Gate reached |
|---|---|
| Blind mutation | never (168,000 iterations, 0 hits) |
| With `--cmplog` | ~10,000 iterations (seconds) |

**The forkserver more than doubles throughput**, same binary, 30 s:

| | Iterations / 30 s |
|---|---|
| Classic fork+exec | 30,421 (~1,010/s) |
| Forkserver | 68,013 (~2,270/s) -> **2.24*** |

The 2.24* is modest here because `target_hard` is cheap - its own per-run work is a large fraction of each exec, so skipping `execve`/linker/init saves proportionally less. The speedup grows with target init weight.

---

## Architecture

```
seed -> zone scanner -> [ worker thread * N ]
                          │
                          ├- pick from corpus -> mutate (zone-aware)
                          ├- run target ----> forkserver / exec
                          │                      └- coverage shm (per-worker)
                          ├- new coverage?  --> add to corpus
                          │                      └- CMPLOG splice -> re-run
                          └- crashed?       --> ASAN signature -> dedup bucket
```

Each worker owns its own coverage bitmap and its own warm forkserver, so threads scale without contention on shared fuzzer state.

---

## Known limitations

- **BUG-18 - `-O2` multicore heap corruption.** A heap heisenbug appears only under `-O2` + ~12 real threads, invisible to ASAN/TSan/valgrind and to single-core runs. Worked around by building `RelWithDebInfo`/`-O1`. The forkserver (which removes nearly all per-exec forking) is expected to resolve it; retest pending.
- **No-source targets need QEMU.** The SanCov path requires instrumentable source. Stripped binaries fall back to QEMU mode, which is slower and black-box.
- **CMPLOG covers instruction-level comparisons.** Integer/word/char compares are captured; comparisons made through `memcmp`/`strncmp` (libc calls, not instructions) are not, and would need a function-hook layer.

## Roadmap

- Persistent / library-call fuzzing (the forkserver child loops *N* times calling a target function, rather than running a whole program once) - turns Darwin into a libFuzzer-style harness driver.
- Desocketing for network servers (feed stdin/shm in place of a socket).
- CMPLOG function-hook layer for `memcmp`/`strncmp`-family gates.

---

## Lineage

Darwin reimplements, from the primitives up, techniques established by prior work:

- **AFL / AFL++** - the shared-memory coverage bitmap, the forkserver concept, QEMU-mode black-box coverage.
- **RedQueen / AFL++ CMPLOG** - input-to-state correspondence.
- Coverage-guided greybox fuzzing generally (AFL, libFuzzer, honggfuzz).
