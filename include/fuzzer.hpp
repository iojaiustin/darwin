#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#include "seed_gen.hpp"
#include "seed_scanner.hpp"

extern std::mutex cout_mtx;
extern std::atomic<long long> global_iterations;
extern const char* METHOD_NAMES[];
extern const int NUM_METHODS;

bool run_target_windows(const std::string& target, const std::string& input_file);
void fuzzer_worker(int id, std::string target_exe, std::vector<uint8_t> base_buffer,
                   std::vector<Chunk> base_zones, std::string working_dir);
