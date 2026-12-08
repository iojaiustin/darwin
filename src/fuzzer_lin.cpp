// ─────────────────────────────────────────────────────────────────────────────
// fuzzer_lin.cpp  —  Linux fuzzer with coverage feedback + math solver
//
// What changed from the original:
//
//   1. CoverageTracker (coverage.hpp)
//      Shared-memory bitmap read after every execution.
//      QEMU mode: wraps target with afl-qemu-trace (no recompile needed).
//      SanCov mode: runs instrumented binary directly.
//
//   2. Corpus (corpus.hpp)
//      Growing set of inputs that found new coverage.
//      Workers mutate from corpus entries instead of always the seed.
//
//   3. StallDetector (stall_detector.hpp)
//      Thread 0 checks edge growth once per minute.
//      After STALL_MINUTES (default 15) with no progress, fires the solver.
//
//   4. SolverBridge (solver_bridge.hpp + solver.py)
//      Calls angr+Z3 to find an input that bypasses blocking conditionals.
//      Solution is injected into the corpus so mutations can build on it.
//
//   5. Fuzzer no longer exits on first crash.
//      Crashes are accumulated in output_dir/crashes/ for the whole job.
//      Clean exit happens on --timeout or SIGINT.
//
//   6. Crash counter is now std::atomic<int> (was plain int — data race).
//
//   7. Exit summary JSON printed to stdout on clean exit.
//      Used by the Python orchestration layer to read job results.
//
// Usage:
//   ./fuzzer --target <binary> --seed <file> --output <dir>
//            [--mode qemu|sancov] [--timeout <seconds>] [--solver-timeout <s>]
// ─────────────────────────────────────────────────────────────────────────────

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
#include <chrono>
#include <sstream>
#include <random>

#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <signal.h>
#include <limits.h>

#include "mutate.hpp"
#include "seed_scanner.hpp"
#include "seed_gen.hpp"
#include "coverage.hpp"
#include "corpus.hpp"
#include "stall_detector.hpp"
#include "solver_bridge.hpp"

using namespace std;

// ── Globals ───────────────────────────────────────────────────────────────────
std::mutex          cout_mtx;
std::atomic<long long> global_iterations(0);
std::atomic<int>    total_crashes(0);       // was plain int — now atomic
std::atomic<bool>   should_stop(false);     // set by timeout thread or SIGINT

// Coverage tracker — single instance shared by all threads.
// Threads lock coverage_mtx before calling has_new_coverage() / total_edges_seen().
CoverageTracker*    g_cov     = nullptr;
std::mutex          coverage_mtx;

// Corpus — thread-safe internally.
Corpus*             g_corpus  = nullptr;

// Paths set in main(), read-only in workers.
std::string         g_output_dir;
std::string         g_target;

const char* METHOD_NAMES[] = {
    "surgery", "havoc", "chaos", "boundary", "deterministic",
    "dictionary_attack", "format_string", "null_injection", "endianness",
    "block_trimming", "block_cloning", "interest_value", "extension_seed"
};
const int NUM_METHODS = 13;

// ── run_target() ──────────────────────────────────────────────────────────────
// Fork and execute the target binary with input_file as its argument.
// Before forking, clears the coverage bitmap.
// After the child exits, checks for new coverage and crash.
//
// Returns a struct with:
//   crashed      — true if the child was killed by a signal
//   new_coverage — true if at least one new edge was hit
//   sig          — the signal number (0 if clean exit)
struct RunResult { bool crashed; bool new_coverage; int sig; };

RunResult run_target(const string& target,
                     const string& input_file,
                     CoverageMode  mode)
{
    // ── Clear bitmap before run ───────────────────────────────────────────────
    // Essential: without this, edge hits from the previous execution bleed
    // into the current one and has_new_coverage() gives false positives.
    {
        lock_guard<mutex> lk(coverage_mtx);
        g_cov->clear_map();
    }

    pid_t pid = fork();
    if (pid < 0) return {false, false, 0};   // fork failed — skip this iteration

    if (pid == 0) {
        // ── Child process ────────────────────────────────────────────────────
        setpgid(0, 0);   // own process group so kill(-pgid) kills the whole tree

        // Redirect child stdout/stderr to /dev/null — we don't want target
        // output mixed into the fuzzer's stats display.
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }

        // Resource limits — prevent a single misbehaving target from:
        //   RLIMIT_FSIZE: writing huge files (e.g. decompression bomb)
        //   RLIMIT_AS:    exhausting all RAM
        struct rlimit fl = { 10 * 1024 * 1024UL, 10 * 1024 * 1024UL };
        setrlimit(RLIMIT_FSIZE, &fl);
        struct rlimit ml = { 512UL * 1024 * 1024, 512UL * 1024 * 1024 };
        setrlimit(RLIMIT_AS, &ml);

        // Make ASAN raise SIGABRT instead of _exit(1). Otherwise an ASAN crash
        // exits with code 1, which WIFSIGNALED does not catch.
        //setenv("ASAN_OPTIONS", "abort_on_error=1:halt_on_error=1", 1);

        if (mode == CoverageMode::QEMU) {
            // QEMU mode: afl-qemu-trace instruments every branch transition
            // in the target at runtime and writes edge counts to __AFL_SHM_ID.
            // No recompilation of the target needed.
            const char* args[] = {
                "afl-qemu-trace",
                target.c_str(),
                input_file.c_str(),
                nullptr
            };
            execvp("afl-qemu-trace", const_cast<char* const*>(args));
        } else {
            // SanCov mode: the binary was compiled with -fsanitize=coverage.
            // The SanCov runtime reads __AFL_SHM_ID and writes the bitmap.
            const char* args[] = {
                target.c_str(),
                input_file.c_str(),
                nullptr
            };
            execvp(target.c_str(), const_cast<char* const*>(args));
        }
        _exit(1);   // execvp failed
    }

    // ── Parent: wait with 2-second timeout ───────────────────────────────────
    int  status    = 0;
    int  elapsed   = 0;
    bool timed_out = false;
    const int TIMEOUT_MS = 2000;

    while (elapsed < TIMEOUT_MS) {
        if (waitpid(pid, &status, WNOHANG) == pid) goto done;
        usleep(5000);   // poll every 5 ms
        elapsed += 5;
    }
    // Timed out — kill the entire process group (handles child forks too).
    // A hang is not a crash: we record it so it is not saved as one below.
    kill(-pid, SIGKILL);
    waitpid(pid, &status, 0);
    timed_out = true;

done:
    // ── Check coverage ────────────────────────────────────────────────────────
    // Lock because has_new_coverage() mutates virgin_map and multiple threads
    // run targets simultaneously.
    bool new_cov = false;
    {
        lock_guard<mutex> lk(coverage_mtx);
        new_cov = g_cov->has_new_coverage();
    }

    // Only a signal death is a crash. An exit code of 1 is an ordinary exit
    // (or a failed execvp in the child) and must not be counted as a crash.
    int  signum  = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    bool crashed = WIFSIGNALED(status) && !timed_out;

    return {crashed, new_cov, signum};
}

// ── save_crash() ──────────────────────────────────────────────────────────────
// Save the crashing input to output_dir/crashes/ with metadata.
// Uses total_crashes (atomic) as a sequence number.
void save_crash(const string& thread_input,
                int           method,
                long long     iters,
                int           sig)
{
    int num = ++total_crashes;

    string crashes_dir = g_output_dir + "/crashes";
    mkdir(crashes_dir.c_str(), 0755);

    // ── Input file ────────────────────────────────────────────────────────────
    string bin_path = crashes_dir + "/crash_" + to_string(num) + ".bin";
    ifstream src(thread_input, ios::binary);
    ofstream dst(bin_path, ios::binary);
    if (src && dst) dst << src.rdbuf();
    src.close(); dst.close();

    // ── Metadata file ─────────────────────────────────────────────────────────
    // Contains everything a bounty hunter needs to reproduce and submit.
    string meta_path = crashes_dir + "/crash_" + to_string(num) + ".txt";
    ofstream meta(meta_path);
    if (meta) {
        meta << "crash_id:   " << num             << "\n"
             << "iterations: " << iters           << "\n"
             << "method:     " << METHOD_NAMES[method] << "\n"
             << "signal:     " << sig             << "\n"
             << "signal_name:" << strsignal(sig)  << "\n"
             << "input_file: " << bin_path        << "\n"
             << "reproduce:  " << g_target << " " << bin_path << "\n";
    }
}

// ── fuzzer_worker() ───────────────────────────────────────────────────────────
// One thread.  Runs until should_stop is set.
// Picks a base input from the corpus, mutates it, runs the target,
// checks coverage and crashes.
void fuzzer_worker(int           id,
                   vector<uint8_t> seed_buffer,   // kept as fallback
                   vector<Chunk> base_zones,
                   string        working_dir,
                   CoverageMode  mode)
{
    // Per-thread RNG. rand()/srand() are process-global and not thread-safe.
    // generator owns its own RNG (gen.rng) for the seed strategies.
    generator gen;
    mt19937   rng{random_device{}()};
    string thread_input = working_dir + "/input_t" + to_string(id) + ".bin";

    while (!should_stop) {

        // ── Pick base from corpus ─────────────────────────────────────────────
        // corpus->pick() returns a random entry.
        // Early on (corpus has 1 entry) this is always the seed.
        // After coverage finds useful mutations the corpus grows and workers
        // explore from increasingly advanced starting points.
        vector<uint8_t> current = g_corpus->pick(rng);
        if (current.empty()) current = seed_buffer;

        // ── Rebuild zone pointers ─────────────────────────────────────────────
        // Zones store offsets (start, length) into the buffer.
        // After picking from the corpus the buffer may differ in size from
        // the original seed so we remap zone data pointers into 'current'.
        vector<Chunk> zones = base_zones;
        for (auto& z : zones) {
            if (z.start + z.length <= current.size())
                z.data = &current[z.start];
            else
                z.data = nullptr;
        }

        // ── Apply mutation strategy ───────────────────────────────────────────
        int method = static_cast<int>(rng() % NUM_METHODS);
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

        // ── Write mutated input ───────────────────────────────────────────────
        {
            ofstream out(thread_input, ios::binary);
            if (!out.is_open()) continue;
            out.write(reinterpret_cast<char*>(current.data()), current.size());
            out.flush();
        }

        long long iters = ++global_iterations;

        // ── Run target + collect coverage ─────────────────────────────────────
        RunResult r = run_target(g_target, thread_input, mode);

        // ── Add to corpus if new coverage ─────────────────────────────────────
        // Only inputs that genuinely explored new code paths go into the corpus.
        // Inputs that crash are NOT added — we want the corpus to contain
        // valid-enough inputs to reach deep code, not crash dumps.
        if (r.new_coverage && !r.crashed) {
            g_corpus->add(current);
        }

        // ── Handle crash ──────────────────────────────────────────────────────
        // Save and continue — do NOT exit.
        // A cloud job runs for its full duration and finds ALL crashes,
        // not just the first one.
        if (r.crashed) {
            save_crash(thread_input, method, iters, r.sig);

            lock_guard<mutex> lk(cout_mtx);
            cout << "\n[CRASH #" << total_crashes.load() << "]"
                 << " Thread=" << id
                 << " Iter=" << iters
                 << " Method=" << METHOD_NAMES[method]
                 << " Signal=" << r.sig << " (" << strsignal(r.sig) << ")"
                 << endl;
        }

        // ── Stats (thread 0 only) ─────────────────────────────────────────────
        if (id == 0 && iters % 500 == 0) {
            size_t edges   = 0;
            { lock_guard<mutex> lk(coverage_mtx); edges = g_cov->total_edges_seen(); }
            size_t corp_sz = g_corpus->size();

            lock_guard<mutex> lk(cout_mtx);
            cout << "[*] iters=" << iters
                 << " | edges="   << edges
                 << " | corpus="  << corp_sz
                 << " | crashes=" << total_crashes.load()
                 << " | method="  << METHOD_NAMES[method]<<endl
                 << "          \r" << flush;
        }

        // ── Verbose zone/buffer dump every 1000 iterations (thread 0) ────────
        if (id == 0 && iters % 1000 == 0) {
            lock_guard<mutex> lk(cout_mtx);
            cout << "\nZones: ";
            for (auto& z : base_zones) {
                char t = '?';
                if (z.type == ZoneType::HEADER)  t = 'H';
                if (z.type == ZoneType::TEXT)    t = 'T';
                if (z.type == ZoneType::NUMERIC) t = 'N';
                if (z.type == ZoneType::DATA)    t = 'D';
                cout << t << "(" << z.start << "," << z.length << ") ";
            }
            cout << "\nBuffer (first 16 bytes): ";
            for (size_t i = 0; i < current.size() && i < 16; i++)
                cout << hex << setw(2) << setfill('0') << (int)current[i] << " ";
            cout << dec << "\n";
        }
    }
}

// ── print_summary() ───────────────────────────────────────────────────────────
// Machine-readable JSON printed to stdout on clean exit.
// The Python orchestration layer parses this to populate the database.
void print_summary(long long runtime_sec) {
    cout << "\n{\"iterations\":"  << global_iterations.load()
         << ",\"crashes\":"       << total_crashes.load()
         << ",\"edges\":"         << g_cov->total_edges_seen()
         << ",\"corpus_size\":"   << g_corpus->size()
         << ",\"runtime_seconds\":" << runtime_sec
         << "}" << endl;
}

// ── parse_args() ──────────────────────────────────────────────────────────────
struct Config {
    string       target;
    string       seed;
    string       output_dir;
    CoverageMode mode          = CoverageMode::QEMU;
    int          timeout_sec   = 0;      // 0 = run forever
    int          solver_timeout= 120;
};

Config parse_args(int argc, char** argv) {
    Config cfg;
    for (int i = 1; i < argc; i++) {
        string arg = argv[i];
        if (arg == "--target"         && i+1 < argc) cfg.target         = argv[++i];
        else if (arg == "--seed"      && i+1 < argc) cfg.seed           = argv[++i];
        else if (arg == "--output"    && i+1 < argc) cfg.output_dir     = argv[++i];
        else if (arg == "--timeout"   && i+1 < argc) cfg.timeout_sec    = stoi(argv[++i]);
        else if (arg == "--solver-timeout" && i+1 < argc) cfg.solver_timeout = stoi(argv[++i]);
        else if (arg == "--mode"      && i+1 < argc) {
            string m = argv[++i];
            cfg.mode = (m == "sancov") ? CoverageMode::SANCOV : CoverageMode::QEMU;
        }
    }
    if (cfg.target.empty() || cfg.seed.empty() || cfg.output_dir.empty()) {
        cerr << "Usage: ./fuzzer --target <bin> --seed <file> --output <dir>\n"
             << "               [--mode qemu|sancov] [--timeout <sec>]\n"
             << "               [--solver-timeout <sec>]\n";
        exit(1);
    }
    return cfg;
}

// ── main() ────────────────────────────────────────────────────────────────────
int main(int argc, char** argv) {
    Config cfg = parse_args(argc, argv);

    g_target     = cfg.target;
    g_output_dir = cfg.output_dir;

    // Create output directories.
    mkdir(cfg.output_dir.c_str(), 0755);
    mkdir((cfg.output_dir + "/crashes").c_str(), 0755);
    mkdir((cfg.output_dir + "/corpus").c_str(),  0755);

    // Working directory for temp files (thread input files, solver temps).
    char cwd_buf[PATH_MAX];
    getcwd(cwd_buf, sizeof(cwd_buf));
    string working_dir = string(cwd_buf);

    // ── Load seed ──────────────────────────────────────────────────────────────
    scanner sc;
    vector<uint8_t> seed_buffer = sc.load_target(cfg.seed);
    if (seed_buffer.empty()) {
        cerr << "[-] Failed to load seed: " << cfg.seed << endl;
        return 1;
    }

    vector<Chunk> zones = sc.analyze(seed_buffer);
    int h=0, t=0, n=0, d=0;
    for (const auto& z : zones) {
        if (z.type == ZoneType::HEADER)  h++;
        if (z.type == ZoneType::TEXT)    t++;
        if (z.type == ZoneType::NUMERIC) n++;
        if (z.type == ZoneType::DATA)    d++;
    }

    // ── Setup coverage tracker ─────────────────────────────────────────────────
    CoverageTracker cov(cfg.mode);
    if (cfg.mode != CoverageMode::NONE) {
        cov.setup();
        atexit([]{ if (g_cov) g_cov->cleanup(); });
    }
    g_cov = &cov;

    // ── Setup corpus ───────────────────────────────────────────────────────────
    Corpus corpus(cfg.output_dir + "/corpus", seed_buffer);
    g_corpus = &corpus;

    // ── Banner ─────────────────────────────────────────────────────────────────
    cout << "[+] Target      : " << cfg.target << endl;
    cout << "[+] Seed        : " << cfg.seed   << " (" << seed_buffer.size() << " bytes)" << endl;
    cout << "[+] Zones       : " << zones.size()
         << "  (H=" << h << " T=" << t << " N=" << n << " D=" << d << ")" << endl;
    cout << "[+] Output      : " << cfg.output_dir << endl;
    cout << "[+] Mode        : " << (cfg.mode == CoverageMode::QEMU ? "QEMU (black-box)" : "SanCov (instrumented)") << endl;
    cout << "[+] Timeout     : " << (cfg.timeout_sec ? to_string(cfg.timeout_sec) + "s" : "unlimited") << endl;

    int cores = (int)thread::hardware_concurrency();
    if (cores == 0) cores = 2;
    cout << "[+] Threads     : " << cores << endl;
    cout << "[+] Strategies  : " << NUM_METHODS << endl;
    cout << "--------------------------------------------" << endl;

    // ── Timeout thread ─────────────────────────────────────────────────────────
    // Sets should_stop after cfg.timeout_sec seconds.
    // Workers check should_stop at the top of every iteration.
    auto start_time = chrono::steady_clock::now();
    thread timer_thread;
    if (cfg.timeout_sec > 0) {
        timer_thread = thread([&](){
            this_thread::sleep_for(chrono::seconds(cfg.timeout_sec));
            should_stop = true;
            cout << "\n[*] Timeout reached — stopping workers" << endl;
        });
    }

    // ── Stall detector (runs in main thread, checked every 1000 iterations) ───
    // Lives outside workers to have access to invoke_solver without passing
    // lots of state through thread arguments.
    StallDetector stall;

    // ── Worker threads ─────────────────────────────────────────────────────────
    vector<thread> workers;
    workers.reserve(cores);
    for (int i = 0; i < cores; i++) {
        workers.emplace_back(fuzzer_worker,
                             i,
                             seed_buffer,
                             zones,
                             working_dir,
                             cfg.mode);
    }

    // ── Main loop: stall detection (runs in the main thread) ──────────────────
    // Check once per second whether the stall detector should fire.
    // This is lightweight — just reading two atomic counters.
    while (!should_stop) {
        this_thread::sleep_for(chrono::seconds(1));

        size_t edges = 0;
        { lock_guard<mutex> lk(coverage_mtx); edges = cov.total_edges_seen(); }

        if (stall.update(edges)) {
            // Fuzzer is stuck. Invoke the math solver.
            // Workers keep running during the solver call (they are in their
            // own threads).  Only this main thread blocks.
            vector<uint8_t> best = corpus.best();
            if (!best.empty()) {
                vector<uint8_t> solution = invoke_solver(
                    cfg.target,
                    best,
                    working_dir,
                    cfg.solver_timeout
                );
                if (!solution.empty()) {
                    corpus.add(solution);
                }
            }
            stall.reset();
        }
    }

    // ── Shutdown ───────────────────────────────────────────────────────────────
    should_stop = true;
    for (auto& w : workers) w.join();
    if (timer_thread.joinable()) timer_thread.join();

    auto end_time    = chrono::steady_clock::now();
    long long runtime = chrono::duration_cast<chrono::seconds>(end_time - start_time).count();

    print_summary(runtime);

    return 0;
}