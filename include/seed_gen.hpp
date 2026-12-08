#pragma once

#include <random>
#include <string>
#include <vector>
#include "mutate.hpp"

class generator {
public:
    // Per-instance RNG. Each worker thread owns its own generator, so this
    // replaces the process-global rand()/srand() (not thread-safe).
    std::mt19937 rng{std::random_device{}()};

    std::string bytes_to_hex(const std::vector<uint8_t>& buffer, size_t start, size_t len);

    void generate_surgery_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones);
    void generate_havoc_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones);
    void generate_chaos_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones);
    void generate_boundary_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones);
    void generate_deterministic_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones);
    void generate_dictionary_attack_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones);
    void generate_format_string_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones);
    void generate_null_injection_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones);
    void generate_endianness_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones);
    void generate_block_trimming_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones);
    void generate_block_cloning_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones);
    void generate_interest_value_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones);
    void generate_extension_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones);
};
