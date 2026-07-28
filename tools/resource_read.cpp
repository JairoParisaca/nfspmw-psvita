#include "nfsmw/asset_formats.hpp"

#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage: " << executable
              << " INPUT.BUN|INPUT.BIN RESOURCE_NAME OFFSET LENGTH [OUTPUT]\n"
              << "Reads only the requested byte range of a resolved resource.\n"
              << "OFFSET and LENGTH accept decimal or 0x-prefixed values.\n";
}

bool parse_u64(const char* text, std::uint64_t& value) {
    try {
        std::size_t consumed = 0;
        const std::string input(text);
        const unsigned long long parsed = std::stoull(input, &consumed, 0);
        if (consumed != input.size()) {
            return false;
        }
        value = static_cast<std::uint64_t>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

std::string normalize_resource_name(std::string value) {
    for (char& character : value) {
        if (character == '/') {
            character = '\\';
        }
    }
    return value;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 5 || argc > 6 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    std::uint64_t relative_offset = 0;
    std::uint64_t length = 0;
    if (!parse_u64(argv[3], relative_offset) || !parse_u64(argv[4], length)) {
        std::cerr << "error: OFFSET and LENGTH must be integers\n";
        return 2;
    }

    std::vector<nfsmw::BChunkRecord> records;
    std::string error;
    if (!nfsmw::scan_bchunks(argv[1], records, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    std::vector<nfsmw::ResourceRecord> resources;
    if (!nfsmw::resolve_bpack_resources(argv[1], records, resources, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    const std::string requested_name = normalize_resource_name(argv[2]);
    const nfsmw::ResourceRecord* selected = nullptr;
    for (const auto& resource : resources) {
        if (normalize_resource_name(resource.name) == requested_name) {
            selected = &resource;
            break;
        }
    }
    if (selected == nullptr) {
        std::cerr << "error: resource not found: " << argv[2] << "\n";
        return 1;
    }

    std::vector<std::uint8_t> bytes;
    if (!nfsmw::read_resource_range(argv[1], *selected, relative_offset,
                                    length, bytes, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    if (argc == 6) {
        std::ofstream output(argv[5], std::ios::binary | std::ios::trunc);
        if (!output) {
            std::cerr << "error: cannot write " << argv[5] << "\n";
            return 1;
        }
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
        if (!output) {
            std::cerr << "error: write failed for " << argv[5] << "\n";
            return 1;
        }
    }

    std::cout << "resource: " << selected->name << "\n"
              << "absolute_offset: 0x" << std::hex
              << selected->data_offset + relative_offset << std::dec << "\n"
              << "requested: " << length << " bytes\n"
              << "read: " << bytes.size() << " bytes\n"
              << "first_bytes:";
    const std::size_t preview = bytes.size() < 32 ? bytes.size() : 32;
    for (std::size_t i = 0; i < preview; ++i) {
        std::cout << ' ' << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<unsigned int>(bytes[i]);
    }
    std::cout << std::dec << '\n';
    return 0;
}
