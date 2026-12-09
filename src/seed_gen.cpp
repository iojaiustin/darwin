#include "seed_gen.hpp"
#include <sstream>
#include <iomanip>

std::string generator::bytes_to_hex(const std::vector<uint8_t>& buffer, size_t start, size_t len) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len && start + i < buffer.size(); ++i) {
        oss << std::setw(2) << static_cast<int>(buffer[start + i]);
    }
    return oss.str();
}

namespace {
// Points zone.data at the zone's bytes in buffer. If the zone does not lie
// fully inside the buffer (the corpus entry may be smaller than the seed the
// zones were scanned from), data is set to nullptr and false is returned.
// The mutator functions treat data == nullptr as "do nothing", so callers
// should also skip the zone when this returns false.
bool bind_zone(Chunk& zone, std::vector<uint8_t>& buffer) {
    if (zone.start + zone.length > buffer.size()) {
        zone.data = nullptr;
        return false;
    }
    zone.data = buffer.data() + zone.start;
    return true;
}
}

/*
Chunk generator::get_seed_header(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones){
    Chunk seed_header;
    for(const auto& zone: zones){
        if(zone.type == ZoneType::HEADER){
            if(zone.start + zone.length <= buffer.size()){
                seed_header.start = zone.start;
                seed_header.length = zone.length;
                seed_header.type = ZoneType::HEADER;
                seed_header.ascii_data = bytes_to_hex(buffer, zone.start, zone.length);
                return seed_header;
            }
        }
    }
}
*/
void generator::generate_surgery_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones){
    mutator m;
    
    for(const auto& zone: zones){
        if(zone.type == ZoneType::HEADER || zone.type == ZoneType::NUMERIC || zone.type == ZoneType::TEXT   || zone.type == ZoneType::DATA){
                Chunk aux = zone;
                if (!bind_zone(aux, buffer)) continue;
                m.surgery(buffer, aux, 1);
        }
    }
}

void generator::generate_havoc_seed(std::vector<uint8_t>&buffer, const std::vector<Chunk>& zones){
    mutator m;
    if(zones.empty()) return;
    
    int rand_index = static_cast<int>(rng() % zones.size());
    Chunk aux = zones[rand_index];
    if (!bind_zone(aux, buffer)) return;
    m.havoc(buffer,aux,10); //High intensity;
}

void generator::generate_chaos_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones) {
    mutator m;
    size_t dictionary_index = 0;
    if (zones.empty()) return;

    for (int i = 0; i < 5; i++) {
        int idx = static_cast<int>(rng() % zones.size());
        Chunk zone = zones[idx];
        if (!bind_zone(zone, buffer)) continue;

        int r = static_cast<int>(rng() % 100);
        if (r < 25) m.boundary(buffer, zone, 2);
        else if (r < 50) m.null_injection(buffer, zone);
        else if (r < 75) m.format_string(buffer, zone,dictionary_index);
        else m.endianness(buffer, zone);
    }
}

void generator::generate_boundary_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones){
    mutator m;
    if(zones.empty()) return;
    
    for(auto aux_zone: zones){
        if (!bind_zone(aux_zone, buffer)) continue;
        if (aux_zone.type == ZoneType::NUMERIC) {
            m.boundary(buffer, aux_zone, 1); 
        }
    }
}

void generator::generate_deterministic_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;
    for (auto& zone : zones) {
        if (zone.start + zone.length <= buffer.size()) {
            zone.data = &buffer[zone.start];
        } 
        else continue;
        if (zone.type == ZoneType::HEADER || zone.type == ZoneType::NUMERIC) {
            m.deterministic_walking(buffer, zone);
        }
    }
}

void generator::generate_dictionary_attack_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;
    size_t dictionary_index = 0;
    for(auto& zone: zones){
        if(zone.type == ZoneType::TEXT){
            Chunk aux_zone = zone;
            if (!bind_zone(aux_zone, buffer)) continue;
            m.dictionary_attack(buffer, aux_zone,dictionary_index);
        }
    }

}

void generator::generate_format_string_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones){
    mutator m;
    size_t dictionary_index = 0;
    for(auto zone: zones){
        if (!bind_zone(zone, buffer)) continue;

        if(zone.type == ZoneType::TEXT){
            m.format_string(buffer, zone,dictionary_index);
        }
    }
}

void generator::generate_null_injection_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones){
    mutator m;
    for(auto zone: zones){
        if(zone.start + zone.length <= buffer.size()){
            zone.data = &buffer[zone.start];

        }
        else continue;

        if(zone.type == ZoneType::TEXT || zone.type == ZoneType::DATA){
            m.null_injection(buffer, zone);
        }
    }
}

void generator::generate_endianness_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones){
    mutator m;
    for(auto zone: zones){
        if(zone.start + zone.length <= buffer.size()) zone.data = &buffer[zone.start];
        else continue;
        if(zone.type == ZoneType::NUMERIC) m.endianness(buffer, zone);
    }
}

void generator::generate_block_trimming_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;
    if (zones.empty()) return;

    for (auto& zone : zones) {
        if (zone.type == ZoneType::DATA || zone.type == ZoneType::TEXT) {
            if (rng() % 10 < 3) {
                // block_trimming erases from buffer, so the zone must fit in it.
                if (zone.start + zone.length > buffer.size()) continue;
                m.block_trimming(buffer, zone);
                break;
            }
        }
    }
}

void generator::generate_block_cloning_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;
    if (zones.empty()) return;

    int idx = static_cast<int>(rng() % zones.size());
    const Chunk& pick = zones[idx];
    if ((pick.type == ZoneType::DATA || pick.type == ZoneType::TEXT) &&
        pick.start + pick.length <= buffer.size()) {
        m.block_cloning(buffer, zones[idx]);
    }
}

void generator::generate_interest_value_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;

    for (auto& zone : zones) {
        if (zone.start + zone.length <= buffer.size()) {
            zone.data = &buffer[zone.start];
        } else {
            continue;
        }

        if (zone.type == ZoneType::TEXT || zone.type == ZoneType::DATA) {
            // Putem adăuga o probabilitate, să nu injectăm în TOATE zonele deodată
            if (rng() % 10 < 4) {
                m.mutate_interest_8(buffer, zone);
            }
        }
    }
}

void generator::generate_extension_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones) {
    for (const auto& zone : zones) {
        if (zone.type == ZoneType::TEXT) {
            size_t insert_pos = zone.start + zone.length;
            if (insert_pos > buffer.size()) continue; // stale zone: insert would run past end
            std::vector<uint8_t> padding(16, 0xFF); // 'A' * 16
            buffer.insert(buffer.begin() + insert_pos, 
                          padding.begin(), padding.end());

            break; // one zone at a time
        }
    }
}

