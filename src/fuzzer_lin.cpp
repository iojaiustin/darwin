#include <iostream>
#include <vector>
#include <fstream>
#include <ctime>
#include <string>
#include <cstring>
#include <thread>
#include <mutex>
#include <atomic>
#include <iomanip>
<<<<<<< HEAD
#include <unistd.h>
#include <fcntl.h>
=======

// POSIX / Linux headers (replaces windows.h)
#include <unistd.h>
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <signal.h>
<<<<<<< HEAD
#include <limits.h>
=======
#include <limits.h>     // PATH_MAX (replaces MAX_PATH)
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985

#include "mutate.hpp"
#include "seed_scanner.hpp"
#include "seed_gen.hpp"
<<<<<<< HEAD
#include "fuzzer_lin.hpp"
=======
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985

using namespace std;

std::mutex cout_mtx;
std::atomic<long long> global_iterations(0);

<<<<<<< HEAD
const char* METHOD_NAMES[] = {
=======
static const char* METHOD_NAMES[] = {
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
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
<<<<<<< HEAD
const int NUM_METHODS = 13;
=======
static const int NUM_METHODS = 13;
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985

// ─────────────────────────────────────────────────────────────────────────────
// run_target_linux — replaces run_target_windows
//
// Key differences from the Windows version:
//   • No STARTUPINFO / PROCESS_INFORMATION — use fork() + execvp()
//   • No WaitForSingleObject — use waitpid() with WNOHANG + nanosleep loop
//   • No TerminateProcess — use kill(pid, SIGKILL)
//   • No GetExitCodeProcess — use WIFEXITED / WIFSIGNALED macros on status
//   • A process is considered "crashed" if it was killed by a signal
//     (SIGSEGV, SIGABRT, SIGBUS, etc.) — equivalent to exitCode >= 0xC0000000
// ─────────────────────────────────────────────────────────────────────────────
<<<<<<< HEAD

=======
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
bool run_target_linux(const string& target, const string& input_file) {
    pid_t pid = fork();

    if (pid < 0) {
        // fork failed
        return false;
    }

    if (pid == 0) {
        // ── Child process ──────────────────────────────────────────────────
        // Redirect stdout/stderr to /dev/null so target output doesn't pollute
        // the fuzzer console. Remove these lines if you want to see target output.
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }

        // execvp replaces the child image with the target binary.
        // argv: { target, input_file, NULL }
        const char* args[] = { target.c_str(), input_file.c_str(), nullptr };
        execvp(target.c_str(), const_cast<char* const*>(args));

        // If execvp returns, it failed — exit child immediately
        _exit(1);
    }

    // ── Parent process — wait up to 2 seconds (same as WaitForSingleObject 2000ms)
    int status = 0;
    int elapsed_ms = 0;
    const int timeout_ms = 2000;
    const int poll_interval_us = 5000; // 5 ms

    while (elapsed_ms < timeout_ms) {
        pid_t result = waitpid(pid, &status, WNOHANG);

        if (result == pid) {
            // Child finished on its own
            goto done;
        }
        if (result < 0) {
            // waitpid error
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            goto done;
        }

        // Still running — sleep and poll again
        usleep(poll_interval_us);
        elapsed_ms += poll_interval_us / 1000;
    }

    // Timeout: kill the child (replaces TerminateProcess)
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);

done:
    // Crash detection:
    // On Windows: exitCode >= 0xC0000000 meant an exception / crash
    // On Linux:   WIFSIGNALED(status) means the process was killed by a signal
    //             (SIGSEGV=11, SIGABRT=6, SIGBUS=7, SIGFPE=8, SIGILL=4)
    //             We treat any signal termination as a crash.
    if (WIFSIGNALED(status)) {
        return false; // crashed
    }

    // Normal exit — not a crash
    return true;
}

void fuzzer_worker(int id, string target_exe, vector<uint8_t> base_buffer,
                   vector<Chunk> base_zones, string working_dir)
{
    generator gen;
    string thread_input = working_dir + "input_t" + to_string(id) + ".bin";
    srand((unsigned int)(time(NULL) + id * 1337));

    while (true) {
        vector<uint8_t> current = base_buffer;

        vector<Chunk> zones = base_zones;
        for (auto& z : zones) {
            if (z.start + z.length <= current.size())
                z.data = &current[z.start];
            else
                z.data = nullptr;
        }

        int method = rand() % NUM_METHODS;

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

        if (id == 0 && iters % 500 == 0) {
            lock_guard<mutex> lock(cout_mtx);
            cout << "[*] " << iters << " iterations"
                 << " | last: " << METHOD_NAMES[method]
                 << "          \r" << flush;
        }

        if (!run_target_linux(target_exe, thread_input)) {
            lock_guard<mutex> lock(cout_mtx);
            cout << "\n[!!!] CRASH found by Thread " << id
                 << " after " << iters << " total iterations!" << endl;
            cout << "[+] Strategy that found it: " << METHOD_NAMES[method] << endl;
            cout << "[+] Saving crash to crash_DETECTED.bin" << endl;

            // CopyFileA → standard ifstream/ofstream copy on Linux
            ifstream src(thread_input, ios::binary);
            ofstream dst("crash_DETECTED.bin", ios::binary);
            dst << src.rdbuf();
            src.close();
            dst.close();

            // Sleep(100) → usleep(100 * 1000) — units are microseconds on Linux
            usleep(100 * 1000);
            exit(0);
        }
    }
}

int main(int argc, char** argv) {
    if (argc < 3) {
        cout << "Usage: ./fuzzer <target> <seed.bin>" << endl;
        return 1;
    }

    // GetCurrentDirectoryA → getcwd() on Linux
    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) == nullptr) {
        cerr << "[-] Failed to get working directory." << endl;
        return 1;
    }
    string working_dir = string(cwd) + "/";  // backslash → forward slash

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

    int cores = (int)thread::hardware_concurrency();
    if (cores == 0) cores = 2;
    cout << "[+] Threads     : " << cores << endl;
    cout << "[+] Strategies  : all " << NUM_METHODS << " from your seed_gen" << endl;
    cout << "[+] Working dir : " << working_dir << endl;
    cout << "--------------------------------------------" << endl;

    vector<thread> workers;
    for (int i = 0; i < cores; i++) {
        workers.push_back(thread(fuzzer_worker, i, string(argv[1]),
                                 base_buffer, zones, working_dir));
    }

    for (auto& th : workers) {
        th.join();
    }

    return 0;
}
