#pragma once

#include <random>
#include <vector>
#include "seed_scanner.hpp"

class mutator {
public:
    void mutate_bit_flip       (std::vector<uint8_t>& buffer, const Chunk& zone);
    void mutate_bit_arithmetic (std::vector<uint8_t>& buffer, const Chunk& zone);
    void trigger_overflow      (std::vector<uint8_t>& buffer, const Chunk& zone);
    void mutate_interest_8     (std::vector<uint8_t>& buffer, const Chunk& zone);
    void mutate_interest_16    (std::vector<uint8_t>& buffer, const Chunk& zone);
    void mutate_interest_32    (std::vector<uint8_t>& buffer, const Chunk& zone);
    void boundary              (std::vector<uint8_t>& buffer, const Chunk& zone, int intensity);
    void mutate_block_overwrite(std::vector<uint8_t>& buffer, const Chunk& zone, const std::vector<uint8_t>& source);
    void endianness            (std::vector<uint8_t>& buffer, const Chunk& zone);
    void surgery               (std::vector<uint8_t>& buffer, const Chunk& zone, int intensity);
    void havoc                 (std::vector<uint8_t>& buffer, const Chunk& zone, int intensity);
    void deterministic_walking (std::vector<uint8_t>& buffer, const Chunk& zone);
    void dictionary_attack     (std::vector<uint8_t>& buffer, const Chunk& zone, size_t& dictionary_index);
    void format_string         (std::vector<uint8_t>& buffer, const Chunk& zone, size_t& dictionary_index);
    void null_injection        (std::vector<uint8_t>& buffer, const Chunk& zone);
    void block_trimming        (std::vector<uint8_t>& buffer, const Chunk& zone);
    void block_cloning         (std::vector<uint8_t>& buffer, const Chunk& zone);

private:
    std::mt19937 gen{std::random_device{}()};
};
