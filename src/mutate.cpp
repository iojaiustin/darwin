#include "mutate.hpp"
#include <cstring>

using namespace std;

void mutator::mutate_bit_flip(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    size_t target_byte = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    int    target_bit  = uniform_int_distribution<>(0, 7)(gen);
    buffer[zone.start + target_byte] ^= static_cast<uint8_t>(1u << target_bit);
}

void mutator::mutate_bit_arithmetic(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    size_t target_byte  = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    int    arith_value  = uniform_int_distribution<>(-10, 10)(gen);
    buffer[zone.start + target_byte] =
        static_cast<uint8_t>(buffer[zone.start + target_byte] + arith_value);
}

void mutator::trigger_overflow(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    size_t target_byte = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    buffer[zone.start + target_byte] = 0xFF;
}

void mutator::mutate_interest_8(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    static const uint8_t interesting_8[] = { 0x00, 0xFF, 0x7F, 0x80, 0x58, 0x25, 0x41, 0x21 };
    size_t index   = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    size_t val_idx = uniform_int_distribution<size_t>(0, (sizeof(interesting_8)/sizeof(uint8_t)) - 1)(gen);
    buffer[zone.start + index] = interesting_8[val_idx];
}

void mutator::mutate_interest_16(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length < 2 || zone.start + zone.length > buffer.size()) return;
    static const uint16_t interesting_16[] = {0,1,32768,32767,65535};
    size_t index = uniform_int_distribution<size_t>(0, zone.length - 2)(gen);
    uint16_t value = interesting_16[uniform_int_distribution<size_t>(0,4)(gen)];
    memcpy(&buffer[zone.start + index], &value, 2);
}

void mutator::mutate_interest_32(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length < 4 || zone.start + zone.length > buffer.size()) return;
    static const uint32_t interesting_32[] = {0x00000000,0xFFFFFFFF,0x7FFFFFFF,0x80000000,0x40000000,0xFFFF0000,0x0000FFFF};
    size_t offset = uniform_int_distribution<size_t>(0, zone.length - 4)(gen);
    uint32_t value = interesting_32[uniform_int_distribution<size_t>(0, 6)(gen)];
    memcpy(&buffer[zone.start + offset], &value, 4);
}

void mutator::boundary(std::vector<uint8_t>& buffer, const Chunk& zone, int intensity) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    for (int i = 0; i < intensity; ++i) {
        if (zone.length >= 4)      mutate_interest_32(buffer, zone);
        else if (zone.length >= 2) mutate_interest_16(buffer, zone);
        else                       mutate_interest_8(buffer, zone);
    }
}

void mutator::mutate_block_overwrite(std::vector<uint8_t>& buffer, const Chunk& zone,
                                     const std::vector<uint8_t>& source) {
    if (zone.length == 0 || source.empty() || zone.start + zone.length > buffer.size()) return;
    size_t modified = min(zone.length, source.size());
    memcpy(&buffer[zone.start], source.data(), modified);
}

void mutator::endianness(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length < 2 || zone.start + zone.length > buffer.size()) return;
    if (zone.length >= 4 && uniform_int_distribution<>(0, 1)(gen)) {
        size_t pos = uniform_int_distribution<size_t>(0, zone.length - 4)(gen);
        std::swap(buffer[zone.start + pos],     buffer[zone.start + pos + 3]);
        std::swap(buffer[zone.start + pos + 1], buffer[zone.start + pos + 2]);
    } else {
        size_t pos = uniform_int_distribution<size_t>(0, zone.length - 2)(gen);
        std::swap(buffer[zone.start + pos], buffer[zone.start + pos + 1]);
    }
}

void mutator::surgery(std::vector<uint8_t>& buffer, const Chunk& zone, int intensity) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    for (int i = 0; i < intensity; ++i) {
        switch (uniform_int_distribution<>(0,5)(gen)) {
            case 0: mutate_bit_flip(buffer, zone);       break;
            case 1: mutate_bit_arithmetic(buffer, zone); break;
            case 2: trigger_overflow(buffer, zone);      break;
            case 3: mutate_interest_8(buffer, zone);     break;
            case 4: mutate_interest_16(buffer, zone);    break;
            case 5: mutate_interest_32(buffer, zone);    break;
        }
    }
}

void mutator::havoc(std::vector<uint8_t>& buffer, const Chunk& zone, int intensity) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;

    for (int i = 0; i < intensity; ++i) {
        int choice = uniform_int_distribution<>(0, 10)(gen);
        size_t dictionary_index = 0;
        switch (choice) {
            case 0:  mutate_bit_flip(buffer, zone);              break;
            case 1:  mutate_bit_arithmetic(buffer, zone);        break;
            case 2:  mutate_interest_32(buffer, zone);           break;
            case 3:  null_injection(buffer, zone);               break;
            case 4:  format_string(buffer, zone, dictionary_index); break;
            case 5:  endianness(buffer, zone);                   break;
            case 6:  trigger_overflow(buffer, zone);             break;
            case 7:  mutate_interest_16(buffer, zone);           break;
            case 8:  mutate_interest_8(buffer, zone);            break;
            case 9:  boundary(buffer, zone, intensity);          break;
            // block_cloning may grow buffer; buffer only ever grows here, and every
            // op above re-checks zone.start+zone.length <= buffer.size() on entry,
            // so there is nothing to "rebuild" — no raw pointer survives the call.
            case 10: block_cloning(buffer, zone);                break;
        }
    }
}

// One step of a deterministic walk: flips one bit of one byte and nudges
// another byte by +1 or -1.
void mutator::deterministic_walking(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    size_t bit_byte = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    int    bit      = uniform_int_distribution<int>(0, 7)(gen);
    buffer[zone.start + bit_byte] ^= static_cast<uint8_t>(1u << bit);

    size_t arith_byte = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    int    delta      = uniform_int_distribution<int>(0, 1)(gen) ? 1 : -1;
    buffer[zone.start + arith_byte] =
        static_cast<uint8_t>(buffer[zone.start + arith_byte] + delta);
}

void mutator::dictionary_attack(std::vector<uint8_t>& buffer, const Chunk& zone, size_t& dictionary_index) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    static const std::vector<std::string> payloads = {
        "X", "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX", "%s%s%s%s",
        "ADMIN", "USER", "ROOT", "GUEST", "%s%s%s", "\0", "1234", "DEBUG"
    };
    const std::string& payload = payloads[dictionary_index % payloads.size()];   // FIX: modulo on lookup
    size_t copy_len = std::min(zone.length, payload.length());
    memcpy(&buffer[zone.start], payload.c_str(), copy_len);
    dictionary_index = (dictionary_index + 1) % payloads.size();
}

void mutator::format_string(std::vector<uint8_t>& buffer, const Chunk& zone, size_t& dictionary_index) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    static const std::vector<std::string> payloads = {
        "%s%s%s%s%s%s%s%s", "%x%x%x%x%x%x%x%x", "%n%n%n%n%n", "%1000000d", "%p %p %p %p"
    };
    const std::string& payload = payloads[dictionary_index % payloads.size()];
    size_t copy_len = std::min(zone.length, payload.length());
    memcpy(&buffer[zone.start], payload.c_str(), copy_len);
    dictionary_index = (dictionary_index + 1) % payloads.size();
}

void mutator::null_injection(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (zone.length == 0 || zone.start + zone.length > buffer.size()) return;
    size_t offset = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    buffer[zone.start + offset] = 0x00;
}

void mutator::block_trimming(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (buffer.empty() || zone.length == 0) return;
    if (zone.start + zone.length > buffer.size()) return;
    size_t trim_len  = uniform_int_distribution<size_t>(1, zone.length)(gen);
    size_t start_pos = zone.start + uniform_int_distribution<size_t>(0, zone.length - trim_len)(gen);
    buffer.erase(buffer.begin() + start_pos, buffer.begin() + start_pos + trim_len);
}

void mutator::block_cloning(std::vector<uint8_t>& buffer, const Chunk& zone) {
    if (buffer.empty() || zone.length == 0) return;
    if (zone.start + zone.length > buffer.size()) return;
    size_t clone_len = uniform_int_distribution<size_t>(1, zone.length)(gen);
    size_t start_pos = zone.start + uniform_int_distribution<size_t>(0, zone.length - clone_len)(gen);
    std::vector<uint8_t> fragment(buffer.begin() + start_pos, buffer.begin() + start_pos + clone_len);
    size_t insert_pos = uniform_int_distribution<size_t>(0, buffer.size())(gen);
    buffer.insert(buffer.begin() + insert_pos, fragment.begin(), fragment.end());
}