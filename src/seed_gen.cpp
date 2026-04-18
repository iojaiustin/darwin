#include "seed_gen.hpp"
<<<<<<< HEAD
#include <sstream>
#include <iomanip>
=======
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985

std::string generator::bytes_to_hex(const std::vector<uint8_t>& buffer, size_t start, size_t len) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len && start + i < buffer.size(); ++i) {
        oss << std::setw(2) << static_cast<int>(buffer[start + i]);
    }
    return oss.str();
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
                aux.data = &buffer[zone.start];
                m.surgery(aux, 1);
        }
    }
}

void generator::generate_havoc_seed(std::vector<uint8_t>&buffer, const std::vector<Chunk>& zones){
    mutator m;
    if(zones.empty()) return;
    
    int rand_index = rand()%zones.size();
    Chunk aux = zones[rand_index];
    aux.data = &buffer[aux.start];
    m.havoc(buffer,aux,10); //High intensity;
}

void generator::generate_chaos_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones) {
    mutator m;
    size_t dictionary_index = 0;
    if (zones.empty()) return;

    for (int i = 0; i < 5; i++) {
        int idx = rand() % zones.size();
        Chunk zone = zones[idx];
        zone.data = &buffer[zone.start];

        int r = rand() % 100;
        if (r < 25) m.boundary(zone, 2);
        else if (r < 50) m.null_injection(zone);
        else if (r < 75) m.format_string(zone,dictionary_index);
        else m.endianness(zone);
    }
}

void generator::generate_boundary_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones){
    mutator m;
    if(zones.empty()) return;
    
    for(auto aux_zone: zones){
        if (aux_zone.start + aux_zone.length > buffer.size()) continue;
        aux_zone.data = &buffer[aux_zone.start];
        if (aux_zone.type == ZoneType::NUMERIC) {
            m.boundary(aux_zone, 1); 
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
            m.deterministic_walking(zone);
        }
    }
}

void generator::generate_dictionary_attack_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;
    size_t dictionary_index = 0;
    for(auto& zone: zones){
        if(zone.type == ZoneType::TEXT){
            Chunk aux_zone = zone;
            aux_zone.data = &buffer[aux_zone.start];
            m.dictionary_attack(aux_zone,dictionary_index);
        }
    }

}

void generator::generate_format_string_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones){
    mutator m;
    size_t dictionary_index = 0;
    for(auto zone: zones){
        if(zone.start + zone.length > buffer.size()) continue;
        zone.data = &buffer[zone.start];

        if(zone.type == ZoneType::TEXT){
            m.format_string(zone,dictionary_index);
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
            m.null_injection(zone);
        }
    }
}

void generator::generate_endianness_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones){
    mutator m;
    for(auto zone: zones){
        if(zone.start + zone.length <= buffer.size()) zone.data = &buffer[zone.start];
        else continue;
        if(zone.type == ZoneType::NUMERIC) m.endianness(zone);
    }
}

void generator::generate_block_trimming_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;
    if (zones.empty()) return;

    for (auto& zone : zones) {
        if (zone.type == ZoneType::DATA || zone.type == ZoneType::TEXT) {
            if (rand() % 10 < 3) {
                m.block_trimming(buffer, zone);
                break;
            }
        }
    }
}

void generator::generate_block_cloning_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;
    if (zones.empty()) return;

    int idx = rand() % zones.size();
    if (zones[idx].type == ZoneType::DATA || zones[idx].type == ZoneType::TEXT) {
        m.block_cloning(buffer, zones[idx]);
    }
}

void generator::generate_interest_value_seed(std::vector<uint8_t>& buffer, std::vector<Chunk>& zones) {
    mutator m;

    for (auto& zone : zones) {
<<<<<<< HEAD
        if (zone.start + zone.length <= buffer.size()) {
            zone.data = &buffer[zone.start];
        } else {
            continue;
        }

=======
        // Actualizăm pointerul de date pentru zona curentă în noul buffer
        if (zone.start + zone.length <= buffer.size()) {
            zone.data = &buffer[zone.start];
        } else {
            continue; // Siguranță în cazul în care buffer-ul a fost micșorat anterior
        }

        // Aplicăm valori interesante în zonele care pot conține logică (Text sau Date brute)
        // Nu atingem de obicei HEADER-ul în acest mod pentru a nu opri execuția prea devreme
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
        if (zone.type == ZoneType::TEXT || zone.type == ZoneType::DATA) {
            // Putem adăuga o probabilitate, să nu injectăm în TOATE zonele deodată
            if (rand() % 10 < 4) { 
                m.mutate_interest_8(zone);
            }
        }
    }
}

void generator::generate_extension_seed(std::vector<uint8_t>& buffer, const std::vector<Chunk>& zones) {
    for (const auto& zone : zones) {
        if (zone.type == ZoneType::TEXT) {
<<<<<<< HEAD
=======
            // Append 16 'A' bytes right after the text zone
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
            size_t insert_pos = zone.start + zone.length;
            std::vector<uint8_t> padding(16, 0xFF); // 'A' * 16
            buffer.insert(buffer.begin() + insert_pos, 
                          padding.begin(), padding.end());

            break; // one zone at a time
        }
    }
}

