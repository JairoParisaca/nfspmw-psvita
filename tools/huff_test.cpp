#include "nfsmw/asset_formats.hpp"
#include "nfsmw/huff.hpp"
#include "nfsmw/texture_formats.hpp"

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage: " << executable
              << " INPUT.BUN|INPUT.BIN RESOURCE_NAME BLOCK_OFFSET [OUTPUT]\n"
              << "Decodes one HUFF block through the next texture block.\n"
              << "BLOCK_OFFSET is relative to the resolved resource.\n";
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

void print_preview(const std::vector<std::uint8_t>& bytes) {
    const std::size_t count = bytes.size() < 32 ? bytes.size() : 32;
    for (std::size_t i = 0; i < count; ++i) {
        std::cout << ' ' << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<unsigned int>(bytes[i]);
    }
    std::cout << std::dec << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4 || argc > 5 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    std::uint64_t block_offset = 0;
    if (!parse_u64(argv[3], block_offset)) {
        std::cerr << "error: BLOCK_OFFSET must be an integer\n";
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

    nfsmw::TexturePackProbe probe;
    if (!nfsmw::probe_texture_pack(argv[1], *selected, probe, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }
    const nfsmw::TextureBlock* selected_block = nullptr;
    std::uint64_t end_offset = selected->size;
    for (const auto& block : probe.blocks) {
        if (block.relative_offset == block_offset) {
            selected_block = &block;
        } else if (block.relative_offset > block_offset &&
                   block.relative_offset < end_offset) {
            end_offset = block.relative_offset;
        }
    }
    if (selected_block == nullptr) {
        std::cerr << "error: texture block was not found at the requested offset\n";
        return 1;
    }
    if (selected_block->kind != nfsmw::TextureBlockKind::Huff) {
        std::cerr << "error: requested block is not HUFF\n";
        return 1;
    }

    std::vector<std::uint8_t> compressed;
    if (!nfsmw::read_resource_range(argv[1], *selected, block_offset,
                                    end_offset - block_offset, compressed, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }
    nfsmw::HuffHeader header;
    if (!nfsmw::read_huff_header(compressed, header, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }
    std::vector<std::uint8_t> decoded;
    if (!nfsmw::decompress_huff(compressed, decoded, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    std::cout << "resource: " << selected->name << "\n"
              << "block_offset: 0x" << std::hex << block_offset << std::dec << "\n"
              << "block_bytes: " << compressed.size() << "\n"
              << "declared_output: " << header.uncompressed_size << "\n"
              << "decoded_bytes: " << decoded.size() << "\n"
              << "decoded_preview:";
    print_preview(decoded);

    nfsmw::DxtTextureMetadata metadata;
    if (nfsmw::parse_dxt_metadata(decoded, metadata, error) &&
        std::string(nfsmw::dxt_format_name(metadata.texture_format)) != "UNKNOWN") {
        std::cout << "dxt_metadata_name: " << metadata.name << "\n"
                  << "dxt_dimensions: " << metadata.dimension_a << 'x'
                  << metadata.dimension_b << "\n"
                  << "dxt_format: " << nfsmw::dxt_format_name(metadata.texture_format)
                  << " (0x" << std::hex << metadata.texture_format << std::dec << ")\n"
                  << "dxt_expected_bytes: "
                  << nfsmw::dxt_expected_data_bytes(metadata) << "\n";
    }

    if (argc == 5) {
        std::ofstream output(argv[4], std::ios::binary | std::ios::trunc);
        if (!output) {
            std::cerr << "error: cannot write " << argv[4] << "\n";
            return 1;
        }
        output.write(reinterpret_cast<const char*>(decoded.data()),
                     static_cast<std::streamsize>(decoded.size()));
        if (!output) {
            std::cerr << "error: decoded output write failed\n";
            return 1;
        }
    }
    return 0;
}
