#include "seed_scanner.hpp"
<<<<<<< HEAD
#include <fstream>
#include <iostream>
=======
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
#include <sstream>
#include <iomanip>

bool scanner::is_ascii(uint8_t byte) {
    return (byte >= 0x20 && byte <= 0x7E) || byte == 0x0A || byte == 0x0D;
}

std::vector<Chunk> scanner::analyze(const std::vector<uint8_t>& buffer){
    std::vector<Chunk> zones;
    if(buffer.empty()) return zones;

    // helper lambda to build a Chunk with data copy and ascii representation
    auto make_chunk = [&](size_t start, size_t length, ZoneType type) {
        Chunk c;
        c.start = start;
        c.length = length;
        c.type = type;
        if(start + length <= buffer.size()) {
            c.data = const_cast<uint8_t*>(&buffer[start]);
<<<<<<< HEAD
=======
            // ascii_data: for text zones use the raw string, otherwise hex dump
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
            if(type == ZoneType::TEXT) {
                c.ascii_data = std::string(reinterpret_cast<char*>(c.data), length);
            } 
            else{
                std::ostringstream out;
                out << std::hex << std::setfill('0');
                for(size_t i = 0; i < length; ++i) {
                    out << std::setw(2) << static_cast<int>(c.data[i]);
                }
                c.ascii_data = out.str();
            }
        }
        return c;
    };

<<<<<<< HEAD
=======
    //Assuming the first 4 bytes are the header of the target binary
>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
    zones.push_back(make_chunk(0, std::min(size_t(4), buffer.size()), ZoneType::HEADER));

    for(size_t i = zones[0].length; i < buffer.size(); ) {
        size_t start_of_iteration = i;
        
        //Detecting the TEXT zone
        if(is_ascii(buffer[i])){
            size_t start = i;
            while(i < buffer.size() && is_ascii(buffer[i])) i++;
            if(i-start >= 4){
                zones.push_back(make_chunk(start, i - start, ZoneType::TEXT));
                continue;
            }
            else i = start;
        }

        //Detecting the NUMERIC zone
        if (i + 4 <= buffer.size()) {
            if (buffer[i+3] == 0x00 && buffer[i+2] == 0x00) { 
                zones.push_back(make_chunk(i, 4, ZoneType::NUMERIC));
                i += 4;
                continue;
            }
        }
        
        //Everything else is DATA zone
        size_t start_data = i;
        while (i < buffer.size() && !is_ascii(buffer[i])) i++;
        zones.push_back(make_chunk(start_data, i - start_data, ZoneType::DATA));

        if (i <= start_of_iteration) {
            i = start_of_iteration + 1;
        }
    }

    // return collected chunks
    return zones;
    


}

std::vector<uint8_t> scanner::load_target(const std::string& filename){
    std::ifstream input(filename, std::ios::binary | std::ios::ate);
    if(!input.is_open()){
        std::cerr << "[-] Failed to open file: " << filename << std::endl;
        return {};
    }
    size_t size = input.tellg();

    const std::streamsize MAX_SIZE = 50 * 1024 * 1024; //limit file size to 50MB for safety
    if (size > MAX_SIZE || size <= 0) {
        std::cerr << "[-] File is too big:" << size << " bytes" << std::endl;
        return {};
    }

    std::vector<uint8_t> buffer(size);
    input.seekg(0, std::ios::beg);
    input.read(reinterpret_cast<char*>(buffer.data()), size);
    return buffer;
}
<<<<<<< HEAD
=======

>>>>>>> d5aed96fda2996d16132460399f7375ca034e985
