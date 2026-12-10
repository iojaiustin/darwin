#pragma once
#include <unistd.h>
#include <cerrno>
#include <cstdint>
#include <cstddef>

static const int CTL_FD         = 250;
static const int ST_FD          = 251;
static const uint32_t MSG_READY = 0x44415201;
static const uint32_t MSG_GO    = 0;

// ── rd() ──────────────────────────────────────────────────────────────
// Reads exaclty 4 bytes in pipe messages.
static inline int rd(int fd, void* buf, size_t n) {
    uint8_t* p = (uint8_t*)buf; size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, p + got, n - got);
        if (r > 0) got += (size_t)r;
        else if (r == 0) return 0;
        else if (errno == EINTR) continue;
        else return -1;
    }
    return 1;                 // <-- THIS is what's missing
}

// ── wr() ──────────────────────────────────────────────────────────────
// Writes exaclty 4 bytes in pipe messages.
static int wr(int fd, const void* buf, size_t n) {
    const uint8_t* p = (const uint8_t*)buf; size_t put = 0;
    while (put < n) {
        ssize_t w = write(fd, p + put, n - put);
        if (w > 0) put += (size_t)w;
        else if (w < 0 && errno == EINTR) continue;
        else return -1;
    }
    return 1;
}
