// gen_seed.cpp
// Generates seed .bin files for each test target.
//
// Compile: g++ gen_seed.cpp -o gen_seed.exe
// Usage:
//   gen_seed.exe easy    -> seed_easy.bin
//   gen_seed.exe medium  -> seed_medium.bin
//   gen_seed.exe hard    -> seed_hard.bin

#include <iostream>
#include <fstream>
#include <cstdint>
#include <vector>

// seed_easy.bin layout:
//   [0-3]  : 4 non-printable bytes  -> HEADER
//   [4-11] : "HelloXXX"             -> TEXT (8 bytes, right at strcpy limit)
void write_easy_seed() {
    std::vector<uint8_t> buf;

    buf.push_back(0x01);
    buf.push_back(0x02);
    buf.push_back(0x03);
    buf.push_back(0x04);

    const char* text = "HelloXXX";
    for (int i = 0; i < 8; i++) buf.push_back((uint8_t)text[i]);

    std::ofstream f("seed_easy.bin", std::ios::binary);
    f.write(reinterpret_cast<char*>(buf.data()), buf.size());
    f.close();
    std::cout << "[+] Written seed_easy.bin (" << buf.size() << " bytes)" << std::endl;
    std::cout << "    Expected zones: H=1 T=1" << std::endl;
}

// seed_medium.bin layout:
//   [0-3]  : 4 non-printable bytes  -> HEADER
//   [4-7]  : 0x01 0x00 0x00 0x00    -> NUMERIC (high 2 bytes = 0x00)
//   [8-15] : "NormalTx"             -> TEXT
void write_medium_seed() {
    std::vector<uint8_t> buf;

    buf.push_back(0x01);
    buf.push_back(0x02);
    buf.push_back(0x03);
    buf.push_back(0x04);

    // NUMERIC: little-endian 0x00000001
    buf.push_back(0x01);
    buf.push_back(0x00);
    buf.push_back(0x00);
    buf.push_back(0x00);

    const char* text = "NormalTx";
    for (int i = 0; i < 8; i++) buf.push_back((uint8_t)text[i]);

    std::ofstream f("seed_medium.bin", std::ios::binary);
    f.write(reinterpret_cast<char*>(buf.data()), buf.size());
    f.close();
    std::cout << "[+] Written seed_medium.bin (" << buf.size() << " bytes)" << std::endl;
    std::cout << "    Expected zones: H=1 N=1 T=1" << std::endl;
}

// seed_hard.bin layout:
//   [0-3]   : 0x01 0x02 0x03 0x04   -> HEADER (magic bytes target validates)
//   [4-7]   : 0x01 0x00 0x00 0x00   -> NUMERIC (record count = 1)
//   [8-15]  : "RecordAA"            -> TEXT (record name, 8 ASCII bytes)
//   [16-19] : 0x04 0x00 0x00 0x00   -> NUMERIC (data length = 4)
//   [20-23] : 0x01 0x02 0x03 0x04   -> DATA (raw data bytes, all non-ASCII)
//
// This gives the scanner all 4 zone types: H=1 N=2 T=1 D=1
// The fuzzer needs to corrupt one of:
//   - NUMERIC[0] to >= 0xFFFF       (boundary/interest_value)
//   - TEXT to contain 0x00          (null_injection/surgery)
//   - NUMERIC[1] to >= 0x8000       (boundary/interest_value)
//   - DATA[0] to 0xFF               (surgery/havoc)
void write_hard_seed() {
    std::vector<uint8_t> buf;

    // HEADER: exact magic bytes the target checks
    buf.push_back(0x01);
    buf.push_back(0x02);
    buf.push_back(0x03);
    buf.push_back(0x04);

    // NUMERIC: record count = 1 (little-endian, high 2 bytes = 0x00)
    buf.push_back(0x01);
    buf.push_back(0x00);
    buf.push_back(0x00);
    buf.push_back(0x00);

    // TEXT: record name — 8 printable ASCII bytes
    const char* name = "RecordAA";
    for (int i = 0; i < 8; i++) buf.push_back((uint8_t)name[i]);

    // NUMERIC: data length = 4 (little-endian, high 2 bytes = 0x00)
    buf.push_back(0x04);
    buf.push_back(0x00);
    buf.push_back(0x00);
    buf.push_back(0x00);

    // DATA: 4 raw bytes, all non-ASCII (below 0x20) so scanner marks as DATA
    buf.push_back(0x01);
    buf.push_back(0x02);
    buf.push_back(0x03);
    buf.push_back(0x04);

    std::ofstream f("seed_hard.bin", std::ios::binary);
    f.write(reinterpret_cast<char*>(buf.data()), buf.size());
    f.close();
    std::cout << "[+] Written seed_hard.bin (" << buf.size() << " bytes)" << std::endl;
    std::cout << "    Expected zones: H=1 N=2 T=1 D=1" << std::endl;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "Usage: gen_seed.exe <easy|medium|hard>" << std::endl;
        return 1;
    }
    std::string mode = argv[1];
    if      (mode == "easy")   write_easy_seed();
    else if (mode == "medium") write_medium_seed();
    else if (mode == "hard")   write_hard_seed();
    else {
        std::cerr << "[-] Unknown mode: " << mode << std::endl;
        return 1;
    }
    return 0;
}
