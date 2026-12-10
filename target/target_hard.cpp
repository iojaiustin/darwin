// target_hard.cpp
//
// Realistic binary parser with 4 stack-based vulnerability classes.
// Stack overflows are immediately visible in x64dbg — RIP becomes
// attacker-controlled data, demonstrating direct code execution potential.
//
// Compiled WITHOUT stack protector for demonstration purposes:
//   g++ target_hard.cpp -o target_hard.exe -fno-stack-protector -z execstack
//
// File format:
//   [0-3]   HEADER  : magic bytes 0x01 0x02 0x03 0x04
//   [4-7]   NUMERIC : record_count, little-endian uint32
//   [8-15]  TEXT    : record name, 8 ASCII bytes
//   [16-19] NUMERIC : data_length, little-endian uint32
//   [20+]   DATA    : raw data bytes
//
// Vulnerability 1 — Stack buffer overflow via integer overflow
//   record_count >= 0xFFFF
//   memset writes record_count bytes into a 16-byte stack buffer.
//   Overwrites saved RBP and return address.
//   In debugger: RIP = 0x4141414141414141 (attacker controlled)
//
// Vulnerability 2 — Stack buffer overflow via null confusion
//   null byte anywhere in name (bytes 8-15)
//   strlen gives wrong length, stack buffer allocated too small,
//   full 8 bytes copied into buffer sized by strlen result.
//   In debugger: stack corruption, saved registers overwritten.
//
// Vulnerability 3 — Stack buffer overflow via signed/unsigned confusion
//   data_length >= 0x8000
//   uint32 truncated to int16 gives wrong copy size.
//   memcpy writes data_length bytes into int16-sized stack buffer.
//   In debugger: RIP = first bytes of DATA zone (attacker controlled)
//
// Vulnerability 4 — Stack out-of-bounds read
//   DATA[0] == 0xFF
//   Stack pointer walks past local buffer with no bounds check.
//   Reads return address and saved registers off the stack.
//   In debugger: reads past stack frame into caller's frame.

#include <iostream>
#include <fstream>
#include <vector>
#include <cstdint>
#include <cstring>



extern "C" void darwin_forkserver_init(void);



// -----------------------------------------------------------------------
// Vulnerability 1 — called from main
// record_count controls how many bytes get written into a 16-byte buffer
// -----------------------------------------------------------------------
static void __attribute__((noinline)) parse_records(uint32_t record_count) {
    char record_buf[16];                    // 16-byte stack buffer
    memset(record_buf, 0x00, sizeof(record_buf));

    std::cout << "[vuln1] record_count=" << record_count
              << " stack_buf=16 bytes" << std::endl;

    // Overflow: writes record_count bytes into 16-byte stack buffer
    // Overwrites saved RBP, return address, and caller's frame
    memset(record_buf, 0x41, record_count); // 'A' * record_count

    std::cout << "[vuln1] memset done — if you see this, no crash yet" << std::endl;
}

// -----------------------------------------------------------------------
// Vulnerability 2 — called from main
// strlen_result controls the copy size into a fixed stack buffer
// -----------------------------------------------------------------------
static void __attribute__((noinline)) parse_name(const char* name, size_t strlen_result) {
    char name_buf[4];                       // 4-byte stack buffer
    memset(name_buf, 0x00, sizeof(name_buf));

    std::cout << "[vuln2] strlen_result=" << strlen_result
              << " stack_buf=4 bytes"
              << " overflow=" << (8 > strlen_result + 1 ? 8 - (strlen_result + 1) : 0)
              << " bytes" << std::endl;

    // Overflow: copies 8 bytes into 4-byte stack buffer
    // Overwrites saved RBP and return address
    memcpy(name_buf, name, 8);

    std::cout << "[vuln2] memcpy done — if you see this, no crash yet" << std::endl;
}

// -----------------------------------------------------------------------
// Vulnerability 3 — called from main
// signed_len controls allocation, data_length controls copy size
// -----------------------------------------------------------------------
static void __attribute__((noinline)) parse_data(
    const uint8_t* data, uint32_t data_length, int16_t signed_len) {

    char data_buf[8];                       // 8-byte stack buffer
    memset(data_buf, 0x00, sizeof(data_buf));

    std::cout << "[vuln3] data_length=" << data_length
              << " signed_len=" << signed_len
              << " stack_buf=8 bytes" << std::endl;

    // Overflow: copies data_length bytes into 8-byte stack buffer
    // First bytes of DATA zone control the return address
    memcpy(data_buf, data, data_length);

    std::cout << "[vuln3] memcpy done — if you see this, no crash yet" << std::endl;
}

// -----------------------------------------------------------------------
// Vulnerability 4 — called from main
// walks a stack buffer with no bounds check
// -----------------------------------------------------------------------
static void __attribute__((noinline)) parse_marker(
    const uint8_t* data, size_t size) {

    uint8_t marker_buf[8];
    memcpy(marker_buf, data, std::min(size, (size_t)8));

    std::cout << "[vuln4] OOB read from stack buffer" << std::endl;

    // Walk the stack buffer with no bounds check
    // Reads past marker_buf into saved RBP, return address, etc.
    const uint8_t* ptr = marker_buf;
    uint8_t result = 0;
    while (*ptr != 0x00) {      // no bounds check — walks off the stack buffer
        result ^= *ptr;
        ptr++;
    }

    std::cout << "[vuln4] checksum=0x" << std::hex << (int)result << std::endl;
}

static void __attribute__((noinline)) parse_magic(const uint8_t* data, size_t /*size*/) {
    char tiny[4];
    memset(tiny, 0x00, sizeof(tiny));
    std::cout << "[vuln6] magic matched — overflowing" << std::endl;
    memcpy(tiny, data, 16);   // 16 into 4-byte buffer → stack overflow write
    std::cout << "[vuln6] memcpy done" << std::endl;
}

// -----------------------------------------------------------------------
// main
// -----------------------------------------------------------------------
int main(int argc, char** argv) {
    darwin_forkserver_init();
    if (argc < 2) {
        std::cerr << "Usage: target_hard.exe <input.bin>" << std::endl;
        return 1;
    }

    std::ifstream f(argv[1], std::ios::binary | std::ios::ate);
    if (!f.is_open()) return 1;

    size_t size = (size_t)f.tellg();
    if (size < 20) return 0;

    std::vector<uint8_t> buf(size);
    f.seekg(0);
    f.read(reinterpret_cast<char*>(buf.data()), size);
    f.close();

    // --- Layer 1: validate magic header ---
    if (buf[0] != 0x01 || buf[1] != 0x02 ||
        buf[2] != 0x03 || buf[3] != 0x04) {
        return 0;
    }

    // --- Layer 2: record count (bytes 4-7) ---
    uint32_t record_count = 0;
    memcpy(&record_count, buf.data() + 4, 4);

    if (record_count >= 0x0000FFFF) {
        parse_records(record_count);        // stack overflow inside here
    }

    // --- Layer 3: record name (bytes 8-15) ---
    char name[8];
    memcpy(name, buf.data() + 8, 8);

    for (int i = 0; i < 8; i++) {
        if ((uint8_t)name[i] == 0x00) {
            parse_name(name, (size_t)i);    // stack overflow inside here
            break;
        }
    }

    // --- Layer 4: data length (bytes 16-19) ---
    uint32_t data_length = 0;
    memcpy(&data_length, buf.data() + 16, 4);

    if (data_length >= 0x00008000) {
        int16_t signed_len = (int16_t)data_length;
        if (signed_len > 0 && size > 20) {
            parse_data(buf.data() + 20,     // stack overflow inside here
                       data_length,
                       signed_len);
        }
    }

    // --- Layer 5: DATA zone (bytes 20+) ---
    if (size > 20 && buf[20] == 0xFF) {
        parse_marker(buf.data() + 20, size - 20); // OOB read inside here
    }

    std::cout << "[target_hard] Parsed OK"
              << " records=" << record_count
              << " datalen=" << data_length << std::endl;

    uint32_t tag = 0;
    memcpy(&tag, buf.data() + 24, 4);            // your 28-byte seed has 4 bytes here
    if (tag == 0xCAFEBABE) {
        char tiny[4];
        memcpy(tiny, buf.data(), 32);            // overflow — the cmplog-only bug
    }



    if (size >= 24) {
        uint32_t tag = 0;
        memcpy(&tag, buf.data() + 20, 4);
        if (tag == 0xCAFEBABE) {
            parse_magic(buf.data(), size);
        }
    }
    return 0;
}
