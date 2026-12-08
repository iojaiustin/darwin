#pragma once

#include <cstdint>
#include <string>
#include <vector>

enum class ZoneType {
    HEADER,
    TEXT,
    NUMERIC,
    DATA
};

struct Chunk {
    size_t start;
    size_t length;
    ZoneType type;
    uint8_t* data = nullptr;
    std::string ascii_data;
};

class scanner {
public:
    std::vector<Chunk> analyze(const std::vector<uint8_t>& buffer);
    std::vector<uint8_t> load_target(const std::string& filename);

private:
    bool is_ascii(uint8_t byte);
};
