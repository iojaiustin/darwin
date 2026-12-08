#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// stall_detector.hpp
//
// Monitors edge-coverage growth and fires when the fuzzer is stuck.
//
// "Stuck" means: total_edges_seen() has not increased for STALL_MINUTES
// consecutive minutes.  When that happens, genetic mutation alone cannot
// make progress — a complex conditional (CRC check, magic constant, length
// field) is blocking every code path beyond a certain point.
//
// The detector signals the main loop to invoke the math solver (angr+Z3),
// which will attempt to compute an input that satisfies the blocking
// condition and inject it back into the corpus.
//
// After the solver runs (whether it succeeds or not) reset() is called so
// the detector starts timing from zero again.  This prevents the solver
// from being hammered repeatedly if it fails — it will only be called again
// after another full STALL_MINUTES of no progress.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstddef>
#include <chrono>

class StallDetector {
public:
    // How many consecutive minutes with zero new edges before we call the solver.
    static constexpr int STALL_MINUTES = 15;

    StallDetector()
        : last_edge_count(0)
        , stall_minutes(0)
        , last_check(std::chrono::steady_clock::now())
    {}

    // ── update() ─────────────────────────────────────────────────────────────
    // Call once per minute (checked internally — safe to call more often).
    // Returns true exactly once when the stall threshold is crossed.
    // After returning true it keeps returning true until reset() is called,
    // so the caller should call reset() immediately after invoking the solver.
    bool update(size_t current_edges) {
        using namespace std::chrono;
        auto now     = steady_clock::now();
        auto elapsed = duration_cast<minutes>(now - last_check).count();

        // Only evaluate once per minute regardless of call frequency.
        if (elapsed < 1) return false;
        last_check = now;

        if (current_edges == last_edge_count) {
            // No new edges since last check — increment stall counter.
            stall_minutes++;
        } else {
            // Progress made — reset everything.
            stall_minutes    = 0;
            last_edge_count  = current_edges;
        }

        return stall_minutes >= STALL_MINUTES;
    }

    // ── reset() ──────────────────────────────────────────────────────────────
    // Call after the solver has been invoked.
    void reset() {
        stall_minutes   = 0;
        last_check      = std::chrono::steady_clock::now();
    }

private:
    size_t last_edge_count;
    int    stall_minutes;
    std::chrono::steady_clock::time_point last_check;
};