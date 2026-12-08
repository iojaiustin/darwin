// target_easy.c  — crashes immediately on any input starting with "FUZZ"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main(int argc, char** argv) {
    if (argc < 2) return 1;

    FILE* f = fopen(argv[1], "rb");
    if (!f) return 1;

    unsigned char buf[64];
    int n = fread(buf, 1, sizeof(buf), f);
    fclose(f);

    // Crash 1: buffer overflow via memcpy
    if (n > 4 && buf[0] == 'F' && buf[1] == 'U' &&
                 buf[2] == 'Z' && buf[3] == 'Z') {
        char tmp[8];
        memcpy(tmp, buf, n);   // overflow when n > 8
    }

    return 0;
}