#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// solver_bridge.hpp
//
// C++ side of the math solver integration.
//
// The solver (angr + Z3) is implemented in Python (solver.py).
// This bridge invokes it via system() / popen(), passing:
//   - the target binary path
//   - the best corpus input as seed
//   - an output path for the solution
//
// If solver.py exits 0, we read the output file and return its bytes to the
// caller.  The caller (fuzzer main loop) adds those bytes to the corpus.
//
// If solver.py exits non-zero (no solution, timeout, load error) we return
// an empty vector and the fuzzer continues without injecting anything.
//
// The solver runs as a blocking subprocess.  This is intentional — we only
// call it when the fuzzer is genuinely stuck (stall detector fired), so
// spending 30–120 seconds in the solver is acceptable.  The worker threads
// keep fuzzing concurrently; only the stall-check path in thread 0 blocks.
// ─────────────────────────────────────────────────────────────────────────────

#include <vector>
#include <string>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <cstdio>
#include <sstream>

// ─────────────────────────────────────────────────────────────────────────────
// write_tmp_seed()
//
// Write 'data' to a temporary file so solver.py can read it.
// Returns the path to the temp file.
// ─────────────────────────────────────────────────────────────────────────────
static std::string write_tmp_seed(const std::vector<uint8_t>& data,
                                  const std::string& working_dir)
{
    std::string path = working_dir + "/solver_seed.bin";
    std::ofstream f(path, std::ios::binary);
    if (f.is_open())
        f.write(reinterpret_cast<const char*>(data.data()), data.size());
    return path;
}

// ─────────────────────────────────────────────────────────────────────────────
// invoke_solver()
//
// Main entry point called by the fuzzer when the stall detector fires.
//
//   binary      — path to the target executable (e.g. /usr/bin/mutool)
//   best_input  — the "most evolved" corpus entry (Corpus::best())
//   working_dir — scratch directory for temp files
//   timeout_sec — how long to let angr explore before giving up
//
// Returns a non-empty vector if a solution was found, empty vector otherwise.
// ─────────────────────────────────────────────────────────────────────────────
static std::vector<uint8_t> invoke_solver(
    const std::string&        binary,
    const std::vector<uint8_t>& best_input,
    const std::string&        working_dir,
    int                       timeout_sec = 120)
{
    std::string seed_path   = write_tmp_seed(best_input, working_dir);
    std::string output_path = working_dir + "/solver_output.bin";

    // Build the command.
    // Redirect solver.py stdout to our stdout so the user can see Z3 progress.
    // solver.py prints "[Z3] ..." lines that are informative but not noisy.
    std::ostringstream cmd;
    cmd << "python3 solver.py"
        << " " << binary
        << " " << seed_path
        << " " << output_path
        << " " << timeout_sec;

    std::cout << "\n[SOLVER] Stall detected — invoking angr+Z3 "
              << "(timeout=" << timeout_sec << "s)..." << std::endl;

    int ret = system(cmd.str().c_str());

    if (ret != 0) {
        std::cout << "[SOLVER] No solution found — resuming blind fuzzing"
                  << std::endl;
        return {};
    }

    // Read the solution file back.
    std::ifstream f(output_path, std::ios::binary);
    if (!f.is_open()) {
        std::cout << "[SOLVER] Solution file missing after exit 0 — bug in solver.py"
                  << std::endl;
        return {};
    }

    std::vector<uint8_t> solution(
        (std::istreambuf_iterator<char>(f)),
        std::istreambuf_iterator<char>()
    );

    if (solution.empty()) {
        std::cout << "[SOLVER] Solution file is empty" << std::endl;
        return {};
    }

    std::cout << "[SOLVER] Injecting " << solution.size()
              << " byte solution into corpus" << std::endl;

    return solution;
}