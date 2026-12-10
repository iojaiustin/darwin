// ─────────────────────────────────────────────────────────────────────────────
// fuzzer_lin.cpp — Linux coverage-guided fuzzer
//
// Components:
//   CoverageTracker (coverage.hpp)  Shared-memory coverage bitmap, read after
//                                   each run. QEMU mode wraps the target in
//                                   afl-qemu-trace; SanCov mode runs an
//                                   instrumented binary directly.
//   Corpus (corpus.hpp)             Inputs that reached new coverage. Workers
//                                   mutate from it.
//   Mutation (mutate.*, seed_gen.*) 13 strategies, one picked per iteration.
//   Crash buckets                   Crashes are bucketed by an ASAN-derived
//                                   signature; the first input of each bucket
//                                   is saved to <output>/crashes/.
//   StallDetector + solver          Fires the angr solver when the edge count
//                                   stops growing. Edge count is not wired into
//                                   the loop yet, so it fires on a timer
//                                   (see docs/TODO.md, BUG-15).
//
// Runs until --timeout (0 = forever), then prints a JSON summary to stdout.
//
// Usage:
//   ./fuzzer_portable --target <binary> --seed <file> --output <dir>
//            [--mode qemu|sancov] [--threads N] [--timeout <sec>]
//            [--solver-timeout <sec>]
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
#include <unordered_map>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <signal.h>
#include <limits.h>
#include <poll.h>

#include "mutate.hpp"
#include "seed_scanner.hpp"
#include "seed_gen.hpp"
#include "coverage.hpp"
#include "corpus.hpp"
#include "stall_detector.hpp"
#include "solver_bridge.hpp"
#include "cmplog_fuzzer.hpp"
#include "darwin_forkserver.hpp"

using namespace std;

// ── Globals ───────────────────────────────────────────────────────────────────
std::mutex          cout_mtx;
std::atomic<long long> global_iterations(0);
std::atomic<int>    total_crashes(0);       // every crash, not just new buckets
std::atomic<bool>   should_stop(false);     // set by the timeout thread

extern char** environ;
static std::string g_qemu_abs;
static std::mutex g_fork_mtx;
static std::unordered_map<std::string,int> g_buckets;
static std::mutex g_bucket_mtx;
static std::atomic<size_t> g_distinct_bugs{0};
bool g_use_stdin = false;



// Corpus — thread-safe internally.
Corpus*             g_corpus  = nullptr;

// Paths set in main(), read-only in workers.
std::string         g_output_dir;
std::string         g_target;
std::string         g_cmplog_bin;

const char* METHOD_NAMES[] = {
    "surgery", "havoc", "chaos", "boundary", "deterministic",
    "dictionary_attack", "format_string", "null_injection", "endianness",
    "block_trimming", "block_cloning", "interest_value", "extension_seed"
};
const int NUM_METHODS = 13;


struct Forkserver {
    pid_t pid    = -1;      // the warm forkserver process
    int   ctl_fd = -1;      // we write GO here
    int   st_fd  = -1;      // we read READY / pid / status here
    bool  active = false;   // false => fall back to classic run_target
};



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

RunResult run_target(const string& asan_log,
                     const string& target_abs, const string& input_file,
                     CoverageMode mode, CoverageTracker& cov,
                     char* const* envp
                    )
{
    if (mode != CoverageMode::NONE) cov.clear_map();   // own map — no lock

    pid_t pid;
    {
        std::lock_guard<std::mutex> lk(g_fork_mtx);
        pid = fork();
    }
    if (pid < 0) return {false, false, 0};

    

    if (pid == 0) {

        if (g_use_stdin) {
            int in = open(input_file.c_str(), O_RDONLY);
            if (in >= 0) { 
                dup2(in, STDIN_FILENO); close(in); 
            }
        }

        setpgid(0, 0);
        int devnull = open("/dev/null", O_WRONLY);
        int errfd   = open(asan_log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (devnull >= 0) { dup2(devnull, STDOUT_FILENO); dup2(devnull, STDERR_FILENO); close(devnull); }
        struct rlimit fl = { 10*1024*1024UL, 10*1024*1024UL }; setrlimit(RLIMIT_FSIZE, &fl);

        if (errfd   >= 0) { dup2(errfd, STDERR_FILENO); close(errfd); }

        if (mode == CoverageMode::QEMU) {
            const char* argv_file[]  = { "afl-qemu-trace", target_abs.c_str(), input_file.c_str(), nullptr };
            const char* argv_stdin[] = { "afl-qemu-trace", target_abs.c_str(), nullptr };
            execve(g_qemu_abs.c_str(), const_cast<char* const*>(g_use_stdin ? argv_stdin : argv_file), envp);
        } else {
            const char* argv_file[]  = { target_abs.c_str(), input_file.c_str(), nullptr };
            const char* argv_stdin[] = { target_abs.c_str(), nullptr };
            execve(target_abs.c_str(), const_cast<char* const*>(g_use_stdin ? argv_stdin : argv_file), envp);
        }

        _exit(127);
    }

    int status = 0, elapsed = 0; bool timed_out = false;
    const int TIMEOUT_MS = 2000;
    while (elapsed < TIMEOUT_MS) {
        if (waitpid(pid, &status, WNOHANG) == pid) goto done;
        usleep(5000); elapsed += 5;
    }
    kill(-pid, SIGKILL); waitpid(pid, &status, 0); timed_out = true;

    done:
    bool new_cov = (mode != CoverageMode::NONE) && cov.has_new_coverage();  // own map — no lock
    int  signum  = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    bool crashed = WIFSIGNALED(status) && !timed_out;
    return {crashed, new_cov, signum};
}

void spawn_forkserver(Forkserver& fs, const string& target_abs,
                      const string& input_file, char* const* envp) {
    int ctl[2], st[2];
    if (pipe2(ctl, O_CLOEXEC) || pipe2(st, O_CLOEXEC)) return;
    pid_t pid;
    { std::lock_guard<std::mutex> lk(g_fork_mtx); pid = fork(); }
    if (pid < 0) return;
    if (pid == 0) {
        dup2(ctl[0], CTL_FD); dup2(st[1], ST_FD);
        close(ctl[0]); close(ctl[1]); close(st[0]); close(st[1]);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) { dup2(dn, STDOUT_FILENO); dup2(dn, STDERR_FILENO); close(dn); }
        const char* argv[] = { target_abs.c_str(), input_file.c_str(), nullptr };
        execve(target_abs.c_str(), const_cast<char* const*>(argv), envp);
        _exit(127);
    }
    close(ctl[0]); close(st[1]);
    fs.pid = pid; fs.ctl_fd = ctl[1]; fs.st_fd = st[0];
    uint32_t hello = 0;
    int rc = rd(fs.st_fd, &hello, 4);
    if (rc == 1 && hello == MSG_READY) fs.active = true;
}


static std::string which(const char* name){
    const char* path = getenv("PATH");
    if (!path) return {};
    std::stringstream ss(path);
    std::string dir;
    while(std::getline(ss,dir,':')){
        std::string cand = dir + "/" + name;
        if (access(cand.c_str(), X_OK) == 0) return cand;
    }

    return {};
}



RunResult run_one(Forkserver& fs, CoverageTracker& cov) {
    cov.clear_map();
    uint32_t go = MSG_GO;
    if (wr(fs.ctl_fd, &go, 4) != 1) { fs.active = false; return {false,false,0}; }
    uint32_t cpid = 0;
    if (rd(fs.st_fd, &cpid, 4) != 1) { fs.active = false; return {false,false,0}; }
    struct pollfd pfd = { fs.st_fd, POLLIN, 0 };
    bool timed_out = false;
    if (poll(&pfd, 1, 2000) == 0) { kill((pid_t)cpid, SIGKILL); timed_out = true; }
    uint32_t status = 0;
    if (rd(fs.st_fd, &status, 4) != 1) { fs.active = false; return {false,false,0}; }
    bool new_cov = cov.has_new_coverage();
    int  signum  = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    return { WIFSIGNALED(status) && !timed_out, new_cov, signum };
}



static std::string crash_signature(const std::string& r) {
    // bug class: "AddressSanitizer: <class>"
    std::string klass = "nosan";
    size_t p = r.find("AddressSanitizer: ");
    if (p != std::string::npos) {
        p += 18;
        klass = r.substr(p, r.find_first_of(" \n", p) - p);
    }
    // access
    std::string access = "?";
    if      (r.find("WRITE of size") != std::string::npos) access = "W";
    else if (r.find("READ of size")  != std::string::npos) access = "R";
    // top-N target frames, normalized to module+offset (stable under PIE, works with symbolize=0)
    std::string frames; int taken = 0; size_t pos = 0;
    while (taken < 5) {
        size_t fr = r.find("    #", pos);
        if (fr == std::string::npos) break;
        size_t eol = r.find('\n', fr);
        std::string line = r.substr(fr, eol - fr);
        pos = eol + 1;
        // skip ASAN/libc/loader frames — identity is YOUR code
        if (line.find("libasan") != std::string::npos || line.find("/libc")   != std::string::npos ||
            line.find("__asan")  != std::string::npos || line.find("__interceptor") != std::string::npos ||
            line.find("ld-linux")!= std::string::npos) continue;
        std::string tok;
        size_t lp = line.find('(');                       // first paren = module+offset
        if (lp != std::string::npos) {
            tok = line.substr(lp + 1, line.find(')', lp) - lp - 1);   // e.g. target_hard_cov+0x12a4
            size_t sl = tok.rfind('/'); if (sl != std::string::npos) tok = tok.substr(sl + 1);
        } else {
            size_t in = line.find(" in ");
            if (in != std::string::npos) tok = line.substr(in + 4, 40);
        }
        if (!tok.empty()) { frames += tok + ";"; taken++; }
    }
    return klass + "|" + access + "|" + frames;   // the bucket key
}


// ── save_crash() ──────────────────────────────────────────────────────────────
// Save the crashing input to output_dir/crashes/ with metadata.
// The bucket number names the output files.
void save_crash(const string& thread_input, int method, long long iters, int sig,
                const string& report, const string& signature, size_t bucket_no)
{
    string crashes_dir = g_output_dir + "/crashes";
    mkdir(crashes_dir.c_str(), 0755);
    string stem = crashes_dir + "/bug_" + to_string(bucket_no);

    { ifstream src(thread_input, ios::binary); ofstream dst(stem + ".bin", ios::binary);
      if (src && dst) dst << src.rdbuf(); }

    ofstream meta(stem + ".txt");
    if (meta) {
        meta << "bucket:     " << bucket_no << "\n"
             << "signature:  " << signature << "\n"
             << "first_iter: " << iters << "\n"
             << "method:     " << METHOD_NAMES[method] << "\n"
             << "signal:     " << sig << " (" << strsignal(sig) << ")\n"
             << "reproduce:  " << g_target << " " << stem << ".bin\n\n"
             << "---- ASAN report ----\n" << report << "\n";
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
                   CoverageMode  mode){

    generator gen;
    mt19937   rng{random_device{}()};
    string thread_input = working_dir + "/input_t" + to_string(id) + ".bin";
    string asan_log = working_dir + "/asan_t" + to_string(id) + ".log";

    CmpLog cmp(g_cmplog_bin);
    bool use_cmplog = !g_cmplog_bin.empty();
    if (use_cmplog) cmp.setup();

    std::string cmp_env = "__CMPLOG_SHM_ID=" + std::to_string(cmp.shm_id);

    CoverageTracker cov(mode);
    if (mode != CoverageMode::NONE) cov.setup();

    // Build the child's environment once, in the parent.
    // The child (after fork) must do zero allocation to stay fork-safe, so we
    // can't setenv() in it. We prebuild an envp array = current environ + this
    // worker's __AFL_SHM_ID, and hand it to execve() in run_target.
    // shm_env/sz_env must outlive every fork, so they live for the whole worker.
    string shm_env = "__AFL_SHM_ID=" + to_string(cov.shm_id);
    string asan_env = "ASAN_OPTIONS=abort_on_error=1:symbolize=0:detect_leaks=0";
    string sz_env  = "AFL_MAP_SIZE=" + to_string(AFL_MAP_SIZE);    
    
    vector<char*> envp;
    for (char** e = environ; *e; ++e) envp.push_back(*e);
    if (mode != CoverageMode::NONE) {
        envp.push_back(shm_env.data());
        envp.push_back(sz_env.data());
    }
    envp.push_back(asan_env.data());
    if (use_cmplog) envp.push_back(cmp_env.data());
    envp.push_back(nullptr);

    string dlog_env = "DARWIN_ASAN_LOG=" + asan_log;
    envp.insert(envp.end()-1, dlog_env.data());   // before the trailing nullptr

    Forkserver fs;
    bool fs_ok = (mode == CoverageMode::SANCOV) && !g_use_stdin;   // see gating note
    //bool fs_ok = false;
    if (fs_ok) spawn_forkserver(fs, g_target, thread_input, envp.data());


    while (!should_stop) {

        // ── Pick base from corpus ─────────────────────────────────────────────
        vector<uint8_t> current = g_corpus->pick(rng);
        if (current.empty()) current = seed_buffer;

        // ── Rebuild zone pointers ─────────────────────────────────────────────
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
        // Run with this worker's own tracker and prebuilt environment.
        RunResult r = fs.active ? run_one(fs, cov)
                    : run_target(asan_log, g_target, thread_input, mode, cov, envp.data());

        auto handle_crash = [&](long long iters, int method, int sig) {
            std::string report;
            { std::ifstream f(asan_log); std::stringstream ss; ss << f.rdbuf(); report = ss.str(); }
            std::string sigk = crash_signature(report);
            bool is_new; size_t bucket_no;
            { std::lock_guard<std::mutex> lk(g_bucket_mtx);
            int& c = g_buckets[sigk]; is_new = (c == 0); c++; bucket_no = g_buckets.size(); }
            if (is_new) {
                g_distinct_bugs++;
                save_crash(thread_input, method, iters, sig, report, sigk, bucket_no);
                std::lock_guard<std::mutex> lk(cout_mtx);
                cout << "\n[NEW BUG #" << bucket_no << "] " << sigk
                    << "  (thread " << id << ", " << METHOD_NAMES[method] << ")" << endl;
            }
        };

        if (r.crashed) handle_crash(iters, method, r.sig);

        if (r.new_coverage && !r.crashed) {
            g_corpus->add(current);
            if (use_cmplog) {
                cmp_log* log = cmp.harvest(thread_input, envp.data());
                i2s_splice(current, log, [&](std::vector<uint8_t>& mut) {
                    { std::ofstream o(thread_input, std::ios::binary);
                    o.write((char*)mut.data(), mut.size()); }
                    RunResult rr = run_target(asan_log, g_target, thread_input, mode, cov, envp.data());
                    if      (rr.crashed)       handle_crash(iters, method, rr.sig);  // splice-found bug, deduped same way
                    else if (rr.new_coverage)  g_corpus->add(mut);
                });
            }
        }

        // ── Handle crash ──────────────────────────────────────────────────────
        /*
        if (r.crashed) {
            total_crashes++;
            // read the report this thread's child just wrote
            std::string report;
            { std::ifstream f(asan_log); std::stringstream ss; ss << f.rdbuf(); report = ss.str(); }
            std::string sig = crash_signature(report);

            bool is_new; size_t bucket_no;
            {
                std::lock_guard<std::mutex> lk(g_bucket_mtx);
                int& c = g_buckets[sig];
                is_new = (c == 0);
                c++;
                bucket_no = g_buckets.size();
            }

            if (is_new) {                                   // first time we've seen THIS bug
                save_crash(thread_input, method, iters, r.sig, report, sig, bucket_no);
                std::lock_guard<std::mutex> lk(cout_mtx);
                cout << "\n[NEW BUG #" << bucket_no << "] " << sig
                    << "  (thread " << id << ", " << METHOD_NAMES[method] << ")" << endl;
                g_distinct_bugs++;
            }
            // duplicate → already counted, not saved, not printed
        }*/

        // ── Stats (thread 0 only) ─────────────────────────────────────────────
        if (id == 0 && iters % 500 == 0) {
            // Thread 0's own coverage view (not a global total; fine for a stat line).
            size_t edges = (mode != CoverageMode::NONE) ? cov.total_edges_seen() : 0;  // own view
            size_t corp_sz = g_corpus->size();

            lock_guard<mutex> lk(cout_mtx);
            cout << "[*] iters=" << iters
                 << " | edges="   << edges
                 << " | corpus="  << corp_sz
                 << " | bugs=" << g_distinct_bugs.load()
                 << " | method="  << METHOD_NAMES[method] << endl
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

    // Release this worker's shared-memory segment.
    if (mode != CoverageMode::NONE) cov.cleanup();
    if (fs.active) { close(fs.ctl_fd); close(fs.st_fd); if (fs.pid > 0) kill(fs.pid, SIGKILL); }
}

// ── print_summary() ───────────────────────────────────────────────────────────
// Machine-readable JSON printed to stdout on clean exit.
// The Python orchestration layer parses this to populate the database.
void print_summary(long long runtime_sec) {
    cout << "\n{\"iterations\":"  << global_iterations.load()
         << ",\"crashes\":"       << total_crashes.load()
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
    int          threads = 0;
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
        else if (arg == "--threads" || arg == "-j") { cfg.threads = atoi(argv[++i]); }
        else if (arg == "--cmplog") { g_cmplog_bin = argv[++i]; }
        else if (arg == "--stdin") { g_use_stdin = true; }
        else if (arg == "--mode"      && i+1 < argc) {
            std::string m = argv[++i];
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

    // ── Locate afl-qemu-trace (QEMU mode only) ────────────────────────────────
    if (cfg.mode != CoverageMode::NONE) {
        g_qemu_abs = which("afl-qemu-trace");
        if (g_qemu_abs.empty()) {
            cerr << "[!] afl-qemu-trace not found in PATH" << endl;
            return 1;
        }
    }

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

    int cores = cfg.threads > 0 ? cfg.threads : (int)thread::hardware_concurrency();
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
        // TODO(BUG-15): edge count is not wired in yet, so the stall detector
        // sees 0 and fires on a timer.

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