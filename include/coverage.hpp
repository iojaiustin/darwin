#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// coverage.hpp
//
// Dual-mode code coverage tracker.
//
// QEMU mode   — wraps the target with afl-qemu-trace (no recompile needed).
//               Works on any ELF binary, closed or open source.
// SanCov mode — runs the target directly, but it must have been compiled with
//               -fsanitize=coverage (open-source targets you can recompile).
//
// Both modes use the same AFL++ shared-memory protocol:
//   1. We allocate a 64 KB shared memory segment (shmget).
//   2. We write its ID into the env var __AFL_SHM_ID.
//   3. The child process (QEMU or SanCov runtime) writes edge hit-counts
//      into that segment during execution.
//   4. After the child exits we scan the segment for edges we have never
//      seen before and update the virgin map.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <string>
#include <sys/ipc.h>
#include <sys/shm.h>

// AFL++ always uses a 64 KB (65536 byte) bitmap — one byte per edge.
// A non-zero byte means that edge was hit during this execution.
#define AFL_MAP_SIZE 65536

enum class CoverageMode {
    NONE,    // plain execution — no coverage tracking, original behavior
    QEMU,    // afl-qemu-trace wraps the binary
    SANCOV   // binary compiled with -fsanitize=coverage
};
// ─────────────────────────────────────────────────────────────────────────────
class CoverageTracker {
public:
    // shared_map  — written by the child process after every execution.
    //               Lives in shared memory so the child can write to it
    //               even though it is a separate process.
    uint8_t* shared_map = nullptr;

    // virgin_map  — one byte per edge, starts 0xFF (all unseen).
    //               When we see an edge for the first time we clear its bit.
    //               "has_new_coverage()" checks virgin_map & shared_map.
    uint8_t  virgin_map[AFL_MAP_SIZE];

    int          shm_id = -1;
    CoverageMode mode;

    // ── Construction ─────────────────────────────────────────────────────────
    explicit CoverageTracker(CoverageMode m) : mode(m) {
        memset(virgin_map, 0xFF, AFL_MAP_SIZE);
    }

    // ── setup() ──────────────────────────────────────────────────────────────
    // Call once from main() before spawning worker threads.
    // Allocates the shared memory segment and sets __AFL_SHM_ID so that
    // both afl-qemu-trace and the SanCov runtime can find it.
    void setup() {
        // IPC_PRIVATE → kernel picks a unique key, visible only to this process
        // and its children (which is exactly what we want).
        shm_id = shmget(IPC_PRIVATE, AFL_MAP_SIZE, IPC_CREAT | 0600);
        if (shm_id < 0) {
            perror("[COV] shmget failed");
            exit(1);
        }

        shared_map = static_cast<uint8_t*>(shmat(shm_id, nullptr, 0));
        if (shared_map == reinterpret_cast<void*>(-1)) {
            perror("[COV] shmat failed");
            exit(1);
        }

        memset(shared_map, 0, AFL_MAP_SIZE);

        // Both QEMU mode and SanCov runtime look for this env var to find
        // the shared memory segment they should write coverage into.
        //setenv("__AFL_SHM_ID", std::to_string(shm_id).c_str(), 1);

        // SanCov also needs the map size to be explicit.
        //setenv("AFL_MAP_SIZE", std::to_string(AFL_MAP_SIZE).c_str(), 1);
    }

    // ── cleanup() ────────────────────────────────────────────────────────────
    // Call on exit (register with atexit or call from main's cleanup path).
    void cleanup() {
        if (shared_map && shared_map != reinterpret_cast<void*>(-1))
            shmdt(shared_map);
        if (shm_id >= 0)
            shmctl(shm_id, IPC_RMID, nullptr);
    }

    // ── clear_map() ──────────────────────────────────────────────────────────
    // Zero the shared map BEFORE each execution so the child starts fresh.
    // Without this, edge hits from the previous run bleed into the current one.
    void clear_map() {
        if (shared_map) memset(shared_map, 0, AFL_MAP_SIZE);
    }

    // ── has_new_coverage() ───────────────────────────────────────────────────
    // Call AFTER each execution.
    // Returns true if the child hit at least one edge we have never seen.
    // Also updates virgin_map so those edges are no longer "new" next time.
    //
    // The bit-AND trick:
    //   virgin_map[i] starts as 0xFF (all bits set = all sub-counts unseen).
    //   shared_map[i] has the hit count for edge i this execution.
    //   (virgin_map[i] & shared_map[i]) is non-zero only if shared_map[i]
    //   has a bit that virgin_map[i] hasn't cleared yet → genuinely new.
    //   We then clear those bits in virgin_map so they won't fire again.
    bool has_new_coverage() {
        if (!shared_map) return false;  // ← add this guard
        bool found = false;
        for (int i = 0; i < AFL_MAP_SIZE; i++) {
            if (shared_map[i] && (virgin_map[i] & shared_map[i])) {
                virgin_map[i] &= static_cast<uint8_t>(~shared_map[i]);
                found = true;
            }
        }
    return found;
}

    // ── total_edges_seen() ───────────────────────────────────────────────────
    // Count how many distinct edges have been hit at least once across all
    // executions so far.  Used for the stats display.
    size_t total_edges_seen() const {
        size_t count = 0;
        for (int i = 0; i < AFL_MAP_SIZE; i++)
            if (virgin_map[i] != 0xFF) count++;
        return count;
    }
};