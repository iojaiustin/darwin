#!/usr/bin/env python3
# ─────────────────────────────────────────────────────────────────────────────
# solver.py
#
# Called by the C++ fuzzer (via solver_bridge.cpp) when the stall detector
# fires.  Uses angr (binary analysis framework) with Z3 as its SMT backend
# to find an input that reaches deeper code paths than the current best seed.
#
# How it works:
#   1. Load the binary into angr.  angr lifts the machine code into VEX IR
#      (an intermediate representation) so it can be executed symbolically.
#   2. Mark the input bytes as symbolic variables (unknowns).
#      Instead of concrete bytes like 0x25 0x50 0x44 0x46, angr treats the
#      input as a set of variables x0, x1, x2 ... where each variable can
#      hold any byte value.
#   3. Constrain the first N bytes to match the seed header.
#      This keeps the file format valid — we don't want Z3 to produce an
#      input whose magic bytes are wrong (mutool would reject it immediately).
#   4. Let angr explore paths symbolically.  At every branch (if/else), angr
#      forks into two states: one where the condition is TRUE, one where it
#      is FALSE.  It builds a tree of all possible execution paths.
#   5. Tell angr to FIND states that have visited more basic blocks than
#      our current best, and AVOID states that have clearly crashed or looped.
#   6. For any found state, ask Z3: "what concrete byte values for x0..xN
#      are consistent with all the branch decisions made to reach this state?"
#      Z3 returns a satisfying assignment — that is our new input.
#   7. Write the concrete bytes to output_file.
#
# Usage:
#   python3 solver.py <binary> <seed_input> <output_file> [timeout_seconds]
#
# Exit code 0 = solution written to output_file
# Exit code 1 = no solution found (fuzzer continues without injecting)
# ─────────────────────────────────────────────────────────────────────────────

import sys
import os
import logging

# ── Silence angr's extremely verbose logging ─────────────────────────────────
logging.getLogger('angr').setLevel(logging.CRITICAL)
logging.getLogger('cle').setLevel(logging.CRITICAL)
logging.getLogger('claripy').setLevel(logging.CRITICAL)
logging.getLogger('pyvex').setLevel(logging.CRITICAL)

import angr
import claripy


def solve(binary_path: str,
          seed_path: str,
          output_path: str,
          timeout: int = 120) -> bool:
    """
    Find an input that explores deeper code paths than seed_path.
    Returns True and writes to output_path on success, False otherwise.
    """

    # ── Load seed bytes ───────────────────────────────────────────────────────
    with open(seed_path, 'rb') as f:
        seed_bytes = f.read()

    input_len = max(len(seed_bytes), 512)   # at least 512 symbolic bytes

    print(f"[Z3] Binary  : {binary_path}", flush=True)
    print(f"[Z3] Seed    : {len(seed_bytes)} bytes", flush=True)
    print(f"[Z3] Symbolic input length: {input_len} bytes", flush=True)

    # ── Load binary into angr ─────────────────────────────────────────────────
    # auto_load_libs=False means angr will NOT try to symbolically execute
    # libc, libz, etc.  Those libraries are huge and would make the analysis
    # take hours.  We only care about the target binary's own logic.
    try:
        proj = angr.Project(
            binary_path,
            auto_load_libs=False,
            load_options={'rebase_granularity': 0x1000}
        )
    except Exception as e:
        print(f"[Z3] Failed to load binary: {e}", flush=True)
        return False

    print(f"[Z3] Loaded. Entry point: {hex(proj.entry)}", flush=True)

    # ── Create symbolic input ─────────────────────────────────────────────────
    # sym_input is a list of 8-bit symbolic variables — one per byte.
    # claripy.BVS("input_N", 8) means "an unknown 8-bit value named input_N".
    sym_input = [claripy.BVS(f"input_{i}", 8) for i in range(input_len)]

    # Concatenate all symbolic bytes into one symbolic bitvector.
    # angr's file system uses bitvectors, not lists of bytes.
    sym_content = claripy.Concat(*sym_input)

    # ── Constrain header bytes to match the seed ──────────────────────────────
    # We preserve the first 8 bytes (magic bytes + version) from the seed.
    # Without this, Z3 might produce a valid solution whose file type is
    # completely wrong — mutool would reject it before reaching any deep code.
    #
    # Examples of magic bytes we want to preserve:
    #   PDF:  %PDF-1.  → 0x25 0x50 0x44 0x46 0x2D 0x31 0x2E ...
    #   PNG:  \x89PNG  → 0x89 0x50 0x4E 0x47 0x0D 0x0A 0x1A 0x0A
    #   ELF:  \x7FELF  → 0x7F 0x45 0x4C 0x46
    header_len = min(8, len(seed_bytes))
    constraints = []
    for i in range(header_len):
        # Force byte i of the symbolic input to equal byte i of the seed.
        constraints.append(sym_input[i] == seed_bytes[i])

    # ── Build the initial state ───────────────────────────────────────────────
    # We simulate the binary being called as: binary_path <input_file>
    # The symbolic content is placed in a simulated file at /tmp/angr_input.
    # angr's SimFile lets us put symbolic data on the "filesystem".
    sim_file = angr.SimFile(
        name='/tmp/angr_input',
        content=sym_content,
        size=input_len
    )

    state = proj.factory.entry_state(
        args=[binary_path, '/tmp/angr_input'],
        fs={'/tmp/angr_input': sim_file},
        add_options={
            angr.options.LAZY_SOLVES,           # defer constraint solving (faster)
            angr.options.SYMBOLIC_WRITE_ADDRESSES,
        }
    )

    # Add the header constraints to the initial state's solver.
    for c in constraints:
        state.solver.add(c)

    # ── Track how many basic blocks the seed already reaches ─────────────────
    # We want the solver to find something DEEPER, not just any path.
    # Run the seed concretely to count its basic block depth.
    seed_depth = _measure_seed_depth(proj, binary_path, seed_bytes)
    print(f"[Z3] Seed reaches ~{seed_depth} basic blocks", flush=True)

    # ── Explore symbolically ──────────────────────────────────────────────────
    simgr = proj.factory.simulation_manager(state)

    # find: a state that has visited more basic blocks than the seed.
    # avoid: the zero address (null pointer dereference — not useful).
    find_condition  = lambda s: len(list(s.history.bbl_addrs)) > seed_depth + 10
    avoid_condition = lambda s: s.addr == 0

    print(f"[Z3] Exploring (timeout={timeout}s)...", flush=True)

    try:
        simgr.explore(
            find=find_condition,
            avoid=avoid_condition,
            timeout=timeout
        )
    except Exception as e:
        print(f"[Z3] Exploration error: {e}", flush=True)
        return False

    # ── Extract solution ──────────────────────────────────────────────────────
    if not simgr.found:
        print("[Z3] No deeper paths found within timeout", flush=True)
        return False

    print(f"[Z3] Found {len(simgr.found)} candidate states", flush=True)

    # Pick the deepest found state.
    best_state = max(
        simgr.found,
        key=lambda s: len(list(s.history.bbl_addrs))
    )

    depth = len(list(best_state.history.bbl_addrs))
    print(f"[Z3] Best state depth: {depth} basic blocks", flush=True)

    try:
        # Ask Z3 to give us concrete byte values that satisfy all constraints
        # accumulated along the path to this state.
        # best_state.posix.dumps(0) = concrete bytes for stdin (fd 0).
        # Since we used a SimFile (not stdin), we read the symbolic input
        # variable directly.
        concrete_bytes = best_state.solver.eval(sym_content, cast_to=bytes)

        with open(output_path, 'wb') as f:
            f.write(concrete_bytes)

        print(f"[Z3] Solution: {len(concrete_bytes)} bytes → {output_path}", flush=True)
        return True

    except angr.errors.SimUnsatError:
        print("[Z3] Constraints unsatisfiable — no concrete solution", flush=True)
        return False
    except Exception as e:
        print(f"[Z3] Extraction error: {e}", flush=True)
        return False


def _measure_seed_depth(proj, binary_path: str, seed_bytes: bytes) -> int:
    """
    Run the seed through angr concretely (not symbolically) to count how many
    basic blocks it visits.  This gives us the baseline depth we want to exceed.
    """
    try:
        # Write seed to a temp file for the concrete run
        tmp = '/tmp/angr_seed_measure.bin'
        with open(tmp, 'wb') as f:
            f.write(seed_bytes)

        # Concrete execution: input is not symbolic, just the raw bytes.
        state = proj.factory.entry_state(
            args=[binary_path, tmp],
        )
        simgr = proj.factory.simulation_manager(state)

        # Run until the process exits, count how far it gets.
        # Limit to 10000 steps to avoid infinite loops.
        simgr.run(n=10000)

        # Sum up basic blocks across all terminal states
        all_states = simgr.deadended + simgr.errored
        if not all_states: return 20   # fallback

        depths = []
        for s in all_states:
            st = s.state if hasattr(s, 'state') else s
            try:
                depths.append(len(list(st.history.bbl_addrs)))
            except Exception:
                pass

        return max(depths) if depths else 20

    except Exception:
        return 20   # safe fallback


if __name__ == '__main__':
    if len(sys.argv) < 4:
        print("Usage: solver.py <binary> <seed_input> <output_file> [timeout]")
        sys.exit(1)

    binary  = sys.argv[1]
    seed    = sys.argv[2]
    output  = sys.argv[3]
    timeout = int(sys.argv[4]) if len(sys.argv) > 4 else 120

    if not os.path.exists(binary):
        print(f"[Z3] Binary not found: {binary}")
        sys.exit(1)
    if not os.path.exists(seed):
        print(f"[Z3] Seed not found: {seed}")
        sys.exit(1)

    success = solve(binary, seed, output, timeout)
    sys.exit(0 if success else 1)