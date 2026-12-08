#pragma once

#include <random>
#include <vector>
#include "seed_scanner.hpp"

class mutator {
public:
    void mutate_bit_flip(Chunk& zone);
    void mutate_bit_arithmetic(Chunk& zone);
    void trigger_overflow(Chunk& zone);
    void mutate_interest_8(Chunk& zone);
    void mutate_interest_16(Chunk& zone);
    void mutate_interest_32(Chunk& zone);
    void boundary(Chunk& zone, int intensity);
    void mutate_block_overwrite(Chunk& zone, const std::vector<uint8_t>& source);
    void endianness(Chunk& zone);
    void surgery(Chunk& zone, int intensity);
    void havoc(std::vector<uint8_t>& buffer, Chunk& zone, int intensity);
    void deterministic_walking(Chunk& zone);
    void dictionary_attack(Chunk& zone, size_t& dictionary_index);
    void format_string(Chunk& zone, size_t& dictionary_index);
    void null_injection(Chunk& zone);
    void block_trimming(std::vector<uint8_t>& buffer, Chunk& zone);
    void block_cloning(std::vector<uint8_t>& buffer, Chunk& zone);

private:
    std::mt19937 gen{std::random_device{}()};
};
