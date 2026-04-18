#include <iostream>
#include <vector>
#include <windows.h>
#include <fstream>
#include <ctime>
#include <string>
#include <cstring>
#include <thread>
#include <mutex>
#include <atomic>
#include "mutate.hpp"
#include "seed_scanner.hpp"
#include "seed_gen.hpp"
<<<<<<< HEAD
#include "fuzzer_win.hpp"
=======
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985

using namespace std;

std::mutex cout_mtx;
std::atomic<long long> global_iterations(0);

// Names matching exactly the functions in seed_gen.cpp — used in stats display
static const char* METHOD_NAMES[] = {
    "surgery",
    "havoc",
    "chaos",
    "boundary",
    "deterministic",
    "dictionary_attack",
    "format_string",
    "null_injection",
    "endianness",
    "block_trimming",
    "block_cloning",
    "interest_value",
    "extension_seed"
};
static const int NUM_METHODS = 13;

bool run_target_windows(const string& target, const string& input_file) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    string cmd = target + " " + input_file;

    if (!CreateProcessA(NULL, (char*)cmd.c_str(), NULL, NULL, FALSE,
                        CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        return false;
    }

    DWORD wait = WaitForSingleObject(pi.hProcess, 2000);
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 0);
    }

    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    return (exitCode < 0xC0000000);
}

void fuzzer_worker(int id, string target_exe, vector<uint8_t> base_buffer, vector<Chunk> base_zones, string working_dir) {
<<<<<<< HEAD
    generator gen;
=======
        generator gen;
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
    string thread_input = working_dir + "input_t" + to_string(id) + ".bin";
    srand((unsigned int)(time(NULL) + id * 1337));

    while (true) {
        vector<uint8_t> current = base_buffer;

        // Rebuild zone pointers into 'current' every iteration
        vector<Chunk> zones = base_zones;
        for (auto& z : zones) {
            if (z.start + z.length <= current.size())
                z.data = &current[z.start];
            else
                z.data = nullptr;
        }

        int method = rand() % NUM_METHODS;

<<<<<<< HEAD
        // Pass 'zones' s(pointing into current) not 'base_zones'
=======
        // Pass 'zones' (pointing into current) not 'base_zones'
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
        switch (method) {
            case 0:  gen.generate_surgery_seed(current, zones);           break;
            case 1:  gen.generate_havoc_seed(current, zones);             break;
            case 2:  gen.generate_chaos_seed(current, zones);             break;
            case 3:  gen.generate_boundary_seed(current, zones);          break;
            case 4:  gen.generate_deterministic_seed(current, zones);     break;
            case 5:  gen.generate_dictionary_attack_seed(current, zones); break;
            case 6:  gen.generate_format_string_seed(current, zones);     break;
            case 7:  gen.generate_null_injection_seed(current, zones);    break;
            case 8:  gen.generate_endianness_seed(current, zones);        break;
            case 9:  gen.generate_block_trimming_seed(current, zones);    break;
            case 10: gen.generate_block_cloning_seed(current, zones);     break;
            case 11: gen.generate_interest_value_seed(current, zones);    break;
            case 12: gen.generate_extension_seed(current, zones);         break;
        }

        // Write mutated buffer to this thread's dedicated input file
        {
            ofstream out(thread_input, ios::binary);
            if (!out.is_open()) continue;
            out.write(reinterpret_cast<char*>(current.data()), current.size());
            out.flush();
        }

        long long iters = ++global_iterations;

        if (id == 0 && iters % 1000 == 0) {
lock_guard<mutex> lock(cout_mtx);
    cout << "\nZones: ";
    for (auto& z : base_zones) {
        char t = '?';
        if (z.type == ZoneType::HEADER)  t = 'H';
        if (z.type == ZoneType::TEXT)    t = 'T';
        if (z.type == ZoneType::NUMERIC) t = 'N';
        if (z.type == ZoneType::DATA)    t = 'D';
        cout << t << "(" << z.start << "," << z.length << ") ";
    }
    cout << endl;
    cout << "Buffer: ";
    for (size_t i = 0; i < current.size() && i < 16; i++)
        cout << hex << setw(2) << setfill('0') << (int)current[i] << " ";
    cout << dec << endl;
}

        // Stats printed by thread 0 every 500 iterations
        if (id == 0 && iters % 500 == 0) {
            lock_guard<mutex> lock(cout_mtx);
            cout << "[*] " << iters << " iterations"
                 << " | last: " << METHOD_NAMES[method]
                 << "          \r" << flush;
        }

        if (!run_target_windows(target_exe, thread_input)) {
            lock_guard<mutex> lock(cout_mtx);
            cout << "\n[!!!] CRASH found by Thread " << id
                 << " after " << iters << " total iterations!" << endl;
            cout << "[+] Strategy that found it: " << METHOD_NAMES[method] << endl;
            cout << "[+] Saving the crash crash_DETECTED.bin" << endl;
            
            CopyFileA(thread_input.c_str(), "crash_DETECTED.bin", FALSE);
            Sleep(100);
            exit(0);
        }
    }
}

int main(int argc, char** argv) {
    if (argc < 3) {
        cout << "Usage:   fuzzer.exe <target.exe> <seed.bin>" << endl;
        return 1;
    }

    // ADD THIS
    char cwd[MAX_PATH];
    GetCurrentDirectoryA(MAX_PATH, cwd);
    string working_dir = string(cwd) + "\\";

    scanner sc;
    vector<uint8_t> base_buffer = sc.load_target(argv[2]);
    if (base_buffer.empty()) {
        cerr << "[-] Failed to load seed file." << endl;
        return 1;
    }

    vector<Chunk> zones = sc.analyze(base_buffer);

    int h = 0, t = 0, n = 0, d = 0;
    for (const auto& z : zones) {
        switch (z.type) {
            case ZoneType::HEADER:  h++; break;
            case ZoneType::TEXT:    t++; break;
            case ZoneType::NUMERIC: n++; break;
            case ZoneType::DATA:    d++; break;
        }
    }

    cout << "[+] Seed loaded : " << base_buffer.size() << " bytes" << endl;
    cout << "[+] Zones found : " << zones.size()
         << "  (H=" << h << " T=" << t << " N=" << n << " D=" << d << ")" << endl;

    int cores = thread::hardware_concurrency();
    if (cores == 0) cores = 2;
    cout << "[+] Threads     : " << cores << endl;
    cout << "[+] Strategies  : all " << NUM_METHODS << " from your seed_gen" << endl;
    cout << "[+] Working dir : " << working_dir << endl;  // ADD THIS to confirm path
    cout << "--------------------------------------------" << endl;

    vector<thread> workers;
    for (int i = 0; i < cores; i++) {
        // ADD working_dir as last argument
        workers.push_back(thread(fuzzer_worker, i, string(argv[1]), base_buffer, zones, working_dir));
    }

    for (auto& t : workers) {
        t.join();
    }

    return 0;
}

