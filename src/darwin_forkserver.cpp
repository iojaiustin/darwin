#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <cstdint>
#include <cerrno>
#include <cstdlib>

#include "darwin_forkserver.hpp"

// ── darwin_forkserver_init() ──────────────────────────────────────────────────────────────
extern "C" void darwin_forkserver_init(void) {
    // Not under the fuzzer? (198/199 not set up) -> run normally, no forkserver.
    if (fcntl(ST_FD, F_GETFD) == -1 || fcntl(CTL_FD, F_GETFD) == -1) return;

    uint32_t ready = MSG_READY;
    if (wr(ST_FD, &ready, 4) != 1) return;      // can't handshake -> just run once

    while (1) {
        uint32_t cmd;
        if (rd(CTL_FD, &cmd, 4) != 1) _exit(0);  // GO; EOF = fuzzer gone

        pid_t child = fork();
        if (child < 0) _exit(1);
        if (child == 0) {
            close(CTL_FD); close(ST_FD);
            const char* log = getenv("DARWIN_ASAN_LOG");
            if (log && *log) {
                int fd = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (fd >= 0) { dup2(fd, 2); close(fd); }   // fresh report per run
            }
            return;
        }

        // PARENT = the warm forkserver
        uint32_t pid32 = (uint32_t)child;
        if (wr(ST_FD, &pid32, 4) != 1) _exit(0);

        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}

        uint32_t st32 = (uint32_t)status;        // raw waitpid status; fuzzer does WIFSIGNALED
        if (wr(ST_FD, &st32, 4) != 1) _exit(0);
    }
}
