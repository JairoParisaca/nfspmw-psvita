#include "nfsmw/asset_formats.hpp"
#include "nfsmw/texture_formats.hpp"

#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage: " << executable
              << " INPUT.BUN|INPUT.BIN RESOURCE_NAME\n"
              << "Scans texture-bearing resources for HUFF/RAWW blocks or\n"
              << "prints the bounded geometry prefix.\n";
}

std::string normalize_resource_name(std::string value) {
    for (char& character : value) {
        if (character == '/') {
            character = '\\';
        }
    }
    return value;
}

void print_bytes(const std::vector<std::uint8_t>& bytes) {
    for (std::uint8_t byte : bytes) {
        std::cout << ' ' << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<unsigned int>(byte);
    }
    std::cout << std::dec << '\n';
}

void print_geometry(const nfsmw::GeometryProbe& probe) {
    std::cout << "geometry_prefix_bytes: " << probe.prefix.size() << "\n"
              << "geometry_prefix:";
    print_bytes(probe.prefix);
    std::cout << "embedded_strings: " << probe.printable_strings.size() << "\n";
    for (const auto& value : probe.printable_strings) {
        std::cout << "  " << value << '\n';
    }
    std::cout << "geometry_chunks: " << probe.chunks.size() << "\n";
    const std::size_t displayed_chunks =
        probe.chunks.size() < 64 ? probe.chunks.size() : 64;
    for (std::size_t i = 0; i < displayed_chunks; ++i) {
        const auto& chunk = probe.chunks[i];
        std::cout << "  id=0x" << std::hex << chunk.id
                  << " offset=0x" << chunk.offset
                  << " size=0x" << chunk.size << std::dec << '\n';
    }
    std::cout << "geometry_tables: " << probe.tables.size() << "\n";
    for (const auto& table : probe.tables) {
        std::cout << "  " << nfsmw::geometry_table_kind_name(table.kind)
                  << " offset=0x" << std::hex << table.offset << std::dec
                  << " count=" << table.count << " stride=" << table.stride
                  << '\n';
    }
    std::cout << "geometry_meshes: " << probe.meshes.size() << "\n";
    for (const auto& mesh : probe.meshes) {
        std::cout << "  descriptor=0x" << std::hex
                  << mesh.descriptor_chunk_offset << std::dec
                  << " vertices=" << mesh.vertex_table.count
                  << "@0x" << std::hex << mesh.vertex_table.offset << std::dec
                  << " indices=" << mesh.index_table.count
                  << "@0x" << std::hex << mesh.index_table.offset << std::dec
                  << '\n';
    }
    std::cout << "geometry_mesh_decode: vertex36_index16_mapped\n";
}

bool is_standalone_geometry(const std::filesystem::path& path) {
    std::string filename = path.filename().string();
    for (char& character : filename) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    // Vehicle geometry uses GEOMETRY.BIN, while the frontend crib and
    // safehouse scenes use the same standalone geometry container with a
    // scene-specific filename.
    return filename == "geometry.bin" || filename == "platformcrib.bin" ||
           filename == "nextgensky.bin" || filename == "career_safehouse.bin" ||
           filename == "car_lot.bin" || filename == "customization_shop.bin" ||
           filename == "customization_shop_backroom.bin";
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    const std::filesystem::path input_path(argv[1]);
    const bool standalone_geometry = is_standalone_geometry(input_path);
    std::vector<nfsmw::BChunkRecord> records;
    std::string error;
    if (!nfsmw::scan_bchunks(argv[1], records, error)) {
        if (standalone_geometry) {
            nfsmw::GeometryProbe probe;
            if (!nfsmw::probe_geometry_file(input_path, probe, error)) {
                std::cerr << "error: " << error << "\n";
                return 1;
            }
            std::cout << "resource: " << input_path.filename().string() << "\n"
                      << "kind: GEOMETRY_STANDALONE\n"
                      << "size: 0x" << std::hex << probe.resource_size << std::dec
                      << " (" << probe.resource_size << ")\n";
            print_geometry(probe);
            return 0;
        }
        std::cerr << "error: " << error << "\n";
        return 1;
    }
    std::vector<nfsmw::ResourceRecord> resources;
    if (!nfsmw::resolve_bpack_resources(argv[1], records, resources, error)) {
        if (standalone_geometry) {
            nfsmw::GeometryProbe probe;
            if (!nfsmw::probe_geometry_file(input_path, probe, error)) {
                std::cerr << "error: " << error << "\n";
                return 1;
            }
            std::cout << "resource: " << input_path.filename().string() << "\n"
                      << "kind: GEOMETRY_STANDALONE\n"
                      << "size: 0x" << std::hex << probe.resource_size << std::dec
                      << " (" << probe.resource_size << ")\n";
            print_geometry(probe);
            return 0;
        }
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
        if (standalone_geometry) {
            nfsmw::GeometryProbe probe;
            if (!nfsmw::probe_geometry_file(input_path, probe, error)) {
                std::cerr << "error: " << error << "\n";
                return 1;
            }
            std::cout << "resource: " << input_path.filename().string() << "\n"
                      << "kind: GEOMETRY_STANDALONE\n"
                      << "size: 0x" << std::hex << probe.resource_size << std::dec
                      << " (" << probe.resource_size << ")\n";
            print_geometry(probe);
            return 0;
        }
        std::cerr << "error: resource not found: " << argv[2] << "\n";
        return 1;
    }

    const nfsmw::ResourceKind kind = nfsmw::classify_resource(selected->name);
    std::cout << "resource: " << selected->name << "\n"
              << "kind: " << nfsmw::resource_kind_name(kind) << "\n"
              << "size: 0x" << std::hex << selected->size << std::dec << " ("
              << selected->size << ")\n"
              << "data_offset: 0x" << std::hex << selected->data_offset << std::dec
              << "\n";

    if (kind == nfsmw::ResourceKind::Geometry) {
        nfsmw::GeometryProbe probe;
        if (!nfsmw::probe_geometry_resource(argv[1], *selected, probe, error)) {
            std::cerr << "error: " << error << "\n";
            return 1;
        }
        print_geometry(probe);
        return 0;
    }

    if (kind != nfsmw::ResourceKind::TexturePack &&
        kind != nfsmw::ResourceKind::TextureDatabase &&
        kind != nfsmw::ResourceKind::VinylData) {
        std::cout << "texture_scan: skipped_for_resource_kind\n";
        return 0;
    }

    nfsmw::TexturePackProbe probe;
    if (!nfsmw::probe_texture_pack(argv[1], *selected, probe, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }
    std::cout << "bytes_scanned_in_windows: " << probe.bytes_scanned << "\n"
              << "texture_blocks: " << probe.blocks.size() << "\n";
    const std::size_t displayed = probe.blocks.size() < 64 ? probe.blocks.size() : 64;
    for (std::size_t i = 0; i < displayed; ++i) {
        const auto& block = probe.blocks[i];
        std::cout << "  " << nfsmw::texture_block_kind_name(block.kind)
                  << " relative=0x" << std::hex << block.relative_offset
                  << " version=0x" << block.version
                  << " field_a=0x" << block.field_a
                  << " field_b=0x" << block.field_b << std::dec << '\n';
    }
    if (displayed != probe.blocks.size()) {
        std::cout << "  ... " << (probe.blocks.size() - displayed)
                  << " additional blocks omitted\n";
    }
    std::cout << "texture_decode: huff_raww_dxt_metadata_ready\n";
    return 0;
}
