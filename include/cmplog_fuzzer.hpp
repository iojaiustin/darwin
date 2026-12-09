#pragma once
#include "cmplog.hpp"
#include <string>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <fcntl.h>
#include <csignal>
#include <sys/shm.h>
#include <sys/wait.h>
#include <unistd.h>

class CmpLog {
public:
    cmp_log*    map    = nullptr;
    int         shm_id = -1;
    std::string bin;                 // path to the harvest (cmplog) binary

    explicit CmpLog(std::string harvest_binary) : bin(std::move(harvest_binary)) {}

    void setup() {
        shm_id = shmget(IPC_PRIVATE, sizeof(cmp_log), IPC_CREAT | 0600);
        if (shm_id < 0) { perror("[cmplog] shmget"); return; }
        void* p = shmat(shm_id, nullptr, 0);
        if (p == (void*)-1) { perror("[cmplog] shmat"); shm_id = -1; return; }
        map = static_cast<cmp_log*>(p);
        map->count = 0;
    }
    void cleanup() {
        if (map) shmdt(map);
        if (shm_id >= 0) shmctl(shm_id, IPC_RMID, nullptr);
    }
    bool ready() const { return map != nullptr; }

    // Run the harvest binary on input_file; fills `map` with comparison operands.
    // envp must carry __CMPLOG_SHM_ID=<shm_id> (built once per worker, like __AFL_SHM_ID).
    cmp_log* harvest(const std::string& input_file, char* const* envp) {
        if (!map) return nullptr;
        map->count = 0;                                  // reset before each run
        pid_t pid = fork();
        if (pid < 0) return map;
        if (pid == 0) {
            int devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) { dup2(devnull, STDOUT_FILENO); dup2(devnull, STDERR_FILENO); close(devnull); }
            const char* argv[] = { bin.c_str(), input_file.c_str(), nullptr };
            execve(bin.c_str(), const_cast<char* const*>(argv), envp);
            _exit(127);
        }
        int st = 0, ms = 0;
        while (ms < 2000) { if (waitpid(pid, &st, WNOHANG) == pid) return map; usleep(1000); ms++; }
        kill(pid, SIGKILL); waitpid(pid, &st, 0);
        return map;                                      // whatever was logged before the timeout
    }
};

// ── input-to-state splice ────────────────────────────────────────────────────
static inline void i2s_encode(uint64_t v, uint8_t sz, bool be, uint8_t* out) {
    for (int i = 0; i < sz; i++) out[be ? sz-1-i : i] = (uint8_t)((v >> (8*i)) & 0xff);
}

// For each captured comparison, make the input carry the value the program wanted.
// test(mut) should write + run the COVERAGE binary and handle new-coverage/crash.
template <class TestFn>
void i2s_splice(const std::vector<uint8_t>& input, const cmp_log* log, TestFn&& test) {
    if (!log) return;
    uint32_t n = log->count;
    for (uint32_t i = 0; i < n && i < CMP_MAX; i++) {
        const cmp_pair& p = log->pairs[i];
        if (p.a == p.b || p.size < 2 || p.size > 8) continue;   // skip no-ops and 1-byte noise
        for (int be = 0; be < 2; be++) {
            uint8_t want[8], have[8];
            i2s_encode(p.a, p.size, be, want);      // the constant the gate checks for
            i2s_encode(p.b, p.size, be, have);      // the value currently in the input
            for (size_t off = 0; off + p.size <= input.size(); off++) {
                if (memcmp(&input[off], have, p.size) == 0) {
                    std::vector<uint8_t> mut = input;
                    memcpy(&mut[off], want, p.size);
                    test(mut);
                }
            }
        }
    }
}