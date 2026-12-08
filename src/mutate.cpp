#include "mutate.hpp"
#include <cstring>

using namespace std;

void mutator::mutate_bit_flip(Chunk& zone) {
        if(zone.data != nullptr && zone.length > 0){
            uniform_int_distribution<> byte_dist(0, zone.length - 1); //Finds a random byte
            size_t target_byte = byte_dist(gen);

            uniform_int_distribution<> bit_dist(0, 7);  //Find a random bit inside the byte
            int target_bit = bit_dist(gen);

            zone.data[target_byte] ^= (1 << target_bit); //Flips the bit into its opposite value
            }
}

void mutator::mutate_bit_arithmetic(Chunk& zone) {
    if (zone.data != nullptr && zone.length > 0) {

        uniform_int_distribution<> byte_dist(0, zone.length - 1); //Finds a random byte
        size_t target_byte = byte_dist(gen);

        uniform_int_distribution<> arith_dist(-10, 10); //Finds a random value between -10 and 10
        int arith_value = arith_dist(gen);

        zone.data[target_byte] += arith_value; //Adds the value to the byte, allowing for overflow
    }
}

void mutator::trigger_overflow(Chunk& zone) {
    if (zone.data != nullptr && zone.length > 0) {
        uniform_int_distribution<> byte_dist(0, zone.length - 1); //Finds a random byte
        size_t target_byte = byte_dist(gen);

        zone.data[target_byte] = 0xFF; //Sets the byte to 255, which is the maximum value for a uint8_t, causing an overflow if incremented further
    }
}

void mutator::mutate_interest_8(Chunk& zone) {
    if (!zone.data || zone.length == 0) return;
    static const uint8_t interesting_8[] = {
        0x00, 0xFF, 0x7F, 0x80,
        0x58,                 
        0x25, 0x41, 0x21 
    };

    size_t index = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    size_t val_idx = uniform_int_distribution<size_t>(0, (sizeof(interesting_8) / sizeof(uint8_t)) - 1)(gen);
    
    zone.data[index] = interesting_8[val_idx];
}

void mutator::mutate_interest_16(Chunk& zone) {
    if (!zone.data || zone.length < 2) return;

    static const uint16_t interesting_16[] = {0, 1, 32768, 32767, 65535};

    size_t index = uniform_int_distribution<size_t>(0, zone.length-2)(gen);
    uint16_t value = interesting_16[uniform_int_distribution<size_t>(0, 4)(gen)];
    memcpy(zone.data + index, &value, 2);
}

void mutator::mutate_interest_32(Chunk& zone) {
    if(!zone.data || zone.length < 4) return;

    static const uint32_t interesting_32[] = {0x00000000, 0xFFFFFFFF, 0x7FFFFFFF, 0x80000000, 0x40000000, 0xFFFF0000, 0x0000FFFF};

    size_t offset = uniform_int_distribution<size_t>(0, zone.length - 4)(gen);
    uint32_t value = interesting_32[uniform_int_distribution<size_t>(0, 6)(gen)];
    memcpy(zone.data + offset, &value, 4);
}

void mutator::boundary(Chunk& zone, int intensity) {
    if (!zone.data || zone.length == 0) return;
    for (int i = 0; i < intensity; ++i) {
        if (zone.length >= 4) {
            mutate_interest_32(zone);
        } 
        else if (zone.length >= 2) {
            mutate_interest_16(zone);
        } 
        else {
            mutate_interest_8(zone);
        }
    }
}

void mutator::mutate_block_overwrite(Chunk& zone, const std::vector<uint8_t>& source){
    if(!zone.data || zone.length == 0 || source.empty()) return;
    size_t modified = min(zone.length, source.size());
    memcpy(zone.data, source.data(), modified);
}

void mutator::endianness(Chunk& zone) {
    if (!zone.data || zone.length < 2) return;

    if (zone.length >= 4 && uniform_int_distribution<>(0, 1)(gen)) {

        uniform_int_distribution<size_t> pos_dist(0, zone.length - 4);
        size_t pos = pos_dist(gen);
        std::swap(zone.data[pos], zone.data[pos + 3]);
        std::swap(zone.data[pos + 1], zone.data[pos + 2]);
    } 
    else {
        uniform_int_distribution<size_t> pos_dist(0, zone.length - 2);
        size_t pos = pos_dist(gen);
        std::swap(zone.data[pos], zone.data[pos + 1]);
    }
}



void mutator::surgery(Chunk& zone, int intensity) {
    if (!zone.data || zone.length == 0) return;

    for (int i = 0; i < intensity; ++i) {
        uniform_int_distribution<> tool_dist(0, 5);
        int choice = tool_dist(gen);

        switch(choice) {
            case 0: mutate_bit_flip(zone); break;
            case 1: mutate_bit_arithmetic(zone); break;
            case 2: trigger_overflow(zone); break;
            case 3: mutate_interest_8(zone); break;
            case 4: mutate_interest_16(zone); break;
            case 5: mutate_interest_32(zone); break;
        }
    }
}

void mutator::havoc(std::vector<uint8_t>& buffer, Chunk& zone, int intensity) {
    if (!zone.data || zone.length == 0) return;

    // Rulăm un număr de mutații egal cu intensity
    for (int i = 0; i < intensity; ++i) {
        // Am mărit distrubuția la 10 pentru a include și cloning/trimming
        uniform_int_distribution<> tool_dist(0, 10); 
        int choice = tool_dist(gen);

        size_t dictionary_index=0;

        switch(choice) {
            case 0: mutate_bit_flip(zone); break;
            case 1: mutate_bit_arithmetic(zone); break;
            case 2: mutate_interest_32(zone); break;
            case 3: null_injection(zone); break;
            case 4: format_string(zone,dictionary_index); break;
            case 5: endianness(zone); break;
            case 6: trigger_overflow(zone); break;
            case 7: mutate_interest_16(zone); break;
            case 8: mutate_interest_8(zone); break;
            
            // Aici apelăm funcțiile noi care folosesc intensity sau buffer-ul
            case 9: 
                boundary(zone, intensity); 
                break;
            case 10:
                block_cloning(buffer, zone);
                // ── CRITICAL FIX ──────────────────────────────────────
                // block_cloning called buffer.insert() which may have
                // reallocated buffer's internal array. zone.data now
                // points to freed memory. Rebuild it before the next
                // iteration of this loop touches zone.data again.
                if (zone.start + zone.length <= buffer.size())
                    zone.data = &buffer[zone.start];
                else
                    zone.data = nullptr;
                // ──────────────────────────────────────────────────────
                break;
        }
    }
}



// One step of a deterministic walk: flips one bit of one byte and nudges
// another byte by +1 or -1. Each call produces a different mutated buffer
// (the old version XORed each bit twice and added/subtracted 1 then restored
// the original, so it always returned the input unchanged).
// A full sweep (every bit of every byte) needs the caller to call this
// repeatedly or to drive a per-bit loop from the worker.
void mutator::deterministic_walking(Chunk& zone) {
    if (!zone.data || zone.length == 0) return;

    size_t bit_byte = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    int    bit      = uniform_int_distribution<int>(0, 7)(gen);
    zone.data[bit_byte] ^= static_cast<uint8_t>(1u << bit);

    size_t arith_byte = uniform_int_distribution<size_t>(0, zone.length - 1)(gen);
    int    delta      = uniform_int_distribution<int>(0, 1)(gen) ? 1 : -1;
    zone.data[arith_byte] = static_cast<uint8_t>(zone.data[arith_byte] + delta);
}

void mutator::dictionary_attack(Chunk& zone, size_t& dictionary_index) {
    if (!zone.data || zone.length == 0) return;

    static const std::vector<std::string> payloads = {
        "X", 
        "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX", 
        "%s%s%s%s",
        "ADMIN", 
        "USER", "ROOT", 
        "GUEST", 
        "%s%s%s", 
        "\0", 
        "1234", 
        "DEBUG" //mai adauga
    };
    const std::string& payload = payloads[dictionary_index];

    size_t copy_len = std::min(zone.length, payload.length());
    memcpy(zone.data, payload.c_str(), copy_len);

    dictionary_index = (dictionary_index + 1) % payloads.size();
}

void mutator::format_string(Chunk& zone, size_t& dictionary_index){
    if(!zone.data || zone.length == 0) return;

    static const std::vector<std::string> payloads = {
        "%s%s%s%s%s%s%s%s",
        "%x%x%x%x%x%x%x%x", 
        "%n%n%n%n%n",
        "%1000000d",
        "%p %p %p %p" //mai adauga
    };

    const std::string& payload = payloads[dictionary_index % payloads.size()];

    size_t copy_len = std::min(zone.length, payload.length());
    memcpy(zone.data, payload.c_str(), copy_len);

    dictionary_index = (dictionary_index + 1) % payloads.size();
}

void mutator::null_injection(Chunk& zone){
    if(zone.data != nullptr && zone.length > 0){
        uniform_int_distribution<> dist(0,zone.length-1);
        size_t offset = dist(gen);
        zone.data[offset] = 0x00;
    }
}

void mutator::block_trimming(std::vector<uint8_t>& buffer, Chunk& zone) {
    if (buffer.empty() || zone.length == 0) return;
    // The erase range must lie inside the buffer; a stale zone would run past end.
    if (zone.start + zone.length > buffer.size()) return;
    uniform_int_distribution<> dist(1, zone.length);
    size_t trim_len = dist(gen);

    uniform_int_distribution<> pos_dist(0, zone.length - trim_len);
    size_t start_pos = zone.start + pos_dist(gen);

    buffer.erase(buffer.begin() + start_pos, buffer.begin() + start_pos + trim_len);
}

void mutator::block_cloning(std::vector<uint8_t>& buffer, Chunk& zone) {
    if (buffer.empty() || zone.length == 0) return;
    // The source fragment must lie inside the buffer; a stale zone would read past end.
    if (zone.start + zone.length > buffer.size()) return;

    uniform_int_distribution<> len_dist(1, zone.length);
    size_t clone_len = len_dist(gen);

    uniform_int_distribution<> pos_dist(0, zone.length - clone_len);
    size_t start_pos = zone.start + pos_dist(gen);

    std::vector<uint8_t> fragment(buffer.begin() + start_pos, buffer.begin() + start_pos + clone_len);

    uniform_int_distribution<> insert_dist(0, buffer.size());
    size_t insert_pos = insert_dist(gen);

    buffer.insert(buffer.begin() + insert_pos, fragment.begin(), fragment.end());
}

