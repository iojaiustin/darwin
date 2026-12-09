#include "cmplog.hpp"
#include <cstdio>
#include <cstdlib>
#include <sys/shm.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char** argv) {
    // argv[1] = harvest binary, argv[2] = input file
    int shmid = shmget(IPC_PRIVATE, sizeof(cmp_log), IPC_CREAT | 0600);
    cmp_log* log = (cmp_log*)shmat(shmid, nullptr, 0);
    log->count = 0;

    char idbuf[32]; snprintf(idbuf, sizeof idbuf, "%d", shmid);
    setenv(CMPLOG_SHM_ENV, idbuf, 1);              // child inherits this

    pid_t pid = fork();
    if (pid == 0) { execl(argv[1], argv[1], argv[2], (char*)nullptr); _exit(127); }
    int st; waitpid(pid, &st, 0);

    printf("captured %u comparisons\n", log->count);
    for (uint32_t i = 0; i < log->count && i < 200; i++) {
        cmp_pair& p = log->pairs[i];
        printf("  size=%u  a=0x%llx  b=0x%llx\n",
               p.size, (unsigned long long)p.a, (unsigned long long)p.b);
    }
    shmctl(shmid, IPC_RMID, nullptr);
    return 0;
}