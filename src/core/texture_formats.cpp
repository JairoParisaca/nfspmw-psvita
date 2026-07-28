#include "nfsmw/texture_formats.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <fstream>
#include <limits>

namespace nfsmw {
namespace {

constexpr std::uint32_t kHuff = 0x46465548u; // ASCII "HUFF" in little endian.
constexpr std::uint32_t kRaww = 0x57574152u; // ASCII "RAWW" in little endian.
constexpr std::size_t kScanWindow = 256u * 1024u;
constexpr std::size_t kHeaderSize = 16u;
constexpr std::size_t kMaxBlocks = 65536u;
constexpr std::size_t kRawwHeaderSize = 16u;
constexpr std::size_t kDxtMetadataSize = 156u;
constexpr std::uint32_t kMaxTexturePayload = 256u * 1024u * 1024u;

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& bytes,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24u);
}

std::uint16_t read_u16_le(const std::vector<std::uint8_t>& bytes,
                          std::size_t offset) {
    return static_cast<std::uint16_t>(bytes[offset]) |
           static_cast<std::uint16_t>(bytes[offset + 1] << 8u);
}

std::int32_t read_i32_le(const std::vector<std::uint8_t>& bytes,
                         std::size_t offset) {
    return static_cast<std::int32_t>(read_u32_le(bytes, offset));
}

std::string read_fixed_string(const std::vector<std::uint8_t>& bytes,
                              std::size_t offset,
                              std::size_t length) {
    std::size_t end = offset;
    while (end < offset + length && bytes[end] != 0) {
        ++end;
    }
    return std::string(reinterpret_cast<const char*>(bytes.data() + offset),
                       end - offset);
}

bool is_duplicate(const std::vector<TextureBlock>& blocks,
                  std::uint64_t relative_offset) {
    return std::any_of(blocks.begin(), blocks.end(),
                       [relative_offset](const TextureBlock& block) {
                           return block.relative_offset == relative_offset;
                       });
}

} // namespace

const char* dxt_format_name(std::uint32_t format) {
    switch (format) {
    case 0x31545844u:
        return "DXT1";
    case 0x32545844u:
        return "DXT2";
    case 0x33545844u:
        return "DXT3";
    case 0x34545844u:
        return "DXT4";
    case 0x35545844u:
        return "DXT5";
    case 0x15u:
        return "ARGB";
    case 0x29u:
        return "P8";
    default:
        return "UNKNOWN";
    }
}

std::uint64_t dxt_expected_data_bytes(const DxtTextureMetadata& metadata) {
    const std::uint64_t width = metadata.dimension_a;
    const std::uint64_t height = metadata.dimension_b;
    if (width == 0 || height == 0) {
        return 0;
    }
    const std::uint64_t blocks_x = (width + 3u) / 4u;
    const std::uint64_t blocks_y = (height + 3u) / 4u;
    const std::uint64_t bytes_per_block =
        metadata.texture_format == 0x31545844u ||
                metadata.texture_format == 0x32545844u ||
                metadata.texture_format == 0x34545844u
            ? 8u
            : metadata.texture_format == 0x33545844u ||
                      metadata.texture_format == 0x35545844u
                  ? 16u
                  : 0u;
    if (bytes_per_block == 0) {
        return 0;
    }
    return blocks_x * blocks_y * bytes_per_block;
}

bool decompress_raww(const std::vector<std::uint8_t>& input,
                     RawwHeader& header,
                     std::vector<std::uint8_t>& output,
                     std::string& error) {
    header = {};
    output.clear();
    error.clear();
    if (input.size() < kRawwHeaderSize || read_u32_le(input, 0) != kRaww) {
        error = "RAWW block is missing its 16-byte header";
        return false;
    }
    header.version = read_u32_le(input, 4);
    header.uncompressed_size = read_u32_le(input, 8);
    header.declared_size = read_u32_le(input, 12);
    if (header.uncompressed_size > kMaxTexturePayload) {
        error = "RAWW output exceeds the safety limit";
        return false;
    }
    if (header.declared_size < kRawwHeaderSize ||
        header.declared_size - kRawwHeaderSize > input.size() - kRawwHeaderSize) {
        error = "RAWW payload is shorter than the declared size";
        return false;
    }
    const std::size_t payload_size =
        static_cast<std::size_t>(header.declared_size - kRawwHeaderSize);
    if (payload_size != header.uncompressed_size) {
        error = "RAWW payload length does not match its uncompressed length";
        return false;
    }
    output.assign(input.begin() + static_cast<std::ptrdiff_t>(kRawwHeaderSize),
                  input.begin() + static_cast<std::ptrdiff_t>(kRawwHeaderSize + payload_size));
    return true;
}

bool parse_dxt_metadata(const std::vector<std::uint8_t>& payload,
                        DxtTextureMetadata& metadata,
                        std::string& error) {
    metadata = {};
    error.clear();
    if (payload.size() < kDxtMetadataSize) {
        error = "texture payload is shorter than the 156-byte metadata record";
        return false;
    }
    metadata.field_a = read_i32_le(payload, 0);
    metadata.field_b = read_i32_le(payload, 4);
    metadata.field_c = read_i32_le(payload, 8);
    metadata.name = read_fixed_string(payload, 12, 24);
    metadata.name_hash = read_u32_le(payload, 36);
    metadata.usage = read_i32_le(payload, 40);
    metadata.field_g = read_i32_le(payload, 44);
    metadata.field_h = read_u32_le(payload, 48);
    metadata.field_i = read_u32_le(payload, 52);
    metadata.field_j = read_u32_le(payload, 56);
    metadata.field_k = read_u32_le(payload, 60);
    metadata.field_l = read_i32_le(payload, 64);
    metadata.dimension_a = read_u16_le(payload, 68);
    metadata.dimension_b = read_u16_le(payload, 70);
    metadata.field_o = read_i32_le(payload, 72);
    metadata.field_p = read_i32_le(payload, 76);
    metadata.field_q = read_i32_le(payload, 80);
    metadata.field_r = read_i32_le(payload, 84);
    metadata.field_s = read_i32_le(payload, 88);
    metadata.field_t = read_i32_le(payload, 92);
    metadata.field_u = read_i32_le(payload, 96);
    metadata.field_v = read_i32_le(payload, 100);
    std::copy_n(payload.begin() + 104, 20, std::begin(metadata.extra));
    metadata.field_x = read_i32_le(payload, 124);
    metadata.field_y = read_i32_le(payload, 128);
    metadata.field_z = read_i32_le(payload, 132);
    metadata.field_aa = read_i32_le(payload, 136);
    metadata.field_ab = read_i32_le(payload, 140);
    metadata.texture_format = read_u32_le(payload, 144);
    metadata.field_ad = read_i32_le(payload, 148);
    metadata.field_ae = read_i32_le(payload, 152);
    return true;
}

const char* texture_block_kind_name(TextureBlockKind kind) {
    switch (kind) {
    case TextureBlockKind::Huff:
        return "HUFF";
    case TextureBlockKind::Raww:
        return "RAWW";
    }
    return "UNKNOWN";
}

bool probe_texture_pack(const std::filesystem::path& path,
                        const ResourceRecord& resource,
                        TexturePackProbe& result,
                        std::string& error) {
    result = {};
    error.clear();
    const ResourceKind resource_kind = classify_resource(resource.name);
    if (resource_kind != ResourceKind::TexturePack &&
        resource_kind != ResourceKind::TextureDatabase &&
        resource_kind != ResourceKind::VinylData) {
        error = "resource is not a texture-bearing TPK/BIN resource";
        return false;
    }
    result.resource_size = resource.size;

    std::uint64_t window_offset = 0;
    while (window_offset < resource.size) {
        const std::uint64_t remaining = resource.size - window_offset;
        const std::size_t primary = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, kScanWindow));
        const std::size_t requested = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, primary + kHeaderSize - 1));

        std::vector<std::uint8_t> window;
        if (!read_resource_range(path, resource, window_offset, requested,
                                 window, error)) {
            return false;
        }
        result.bytes_scanned += window.size();

        for (std::size_t local = 0; local + 4 <= window.size() && local < primary;
             ++local) {
            const std::uint32_t magic = read_u32_le(window, local);
            TextureBlockKind kind;
            if (magic == kHuff) {
                kind = TextureBlockKind::Huff;
            } else if (magic == kRaww) {
                kind = TextureBlockKind::Raww;
            } else {
                continue;
            }

            const std::uint64_t relative = window_offset + local;
            if (is_duplicate(result.blocks, relative)) {
                continue;
            }
            if (result.blocks.size() >= kMaxBlocks) {
                error = "TPK signature count exceeds the safety limit";
                return false;
            }

            TextureBlock block;
            block.kind = kind;
            block.relative_offset = relative;
            block.magic = magic;
            if (local + kHeaderSize <= window.size()) {
                block.version = read_u32_le(window, local + 4);
                block.field_a = read_u32_le(window, local + 8);
                block.field_b = read_u32_le(window, local + 12);
            }
            result.blocks.push_back(block);
        }

        window_offset += primary;
    }
    return true;
}

const char* geometry_table_kind_name(GeometryProbe::TableKind kind) {
    switch (kind) {
    case GeometryProbe::TableKind::Unknown:
        return "UNKNOWN";
    case GeometryProbe::TableKind::Reference:
        return "REFERENCE";
    case GeometryProbe::TableKind::Vertex:
        return "VERTEX";
    case GeometryProbe::TableKind::Normal:
        return "NORMAL";
    case GeometryProbe::TableKind::Index:
        return "INDEX";
    }
    return "UNKNOWN";
}

namespace {

bool is_geometry_chunk_id(std::uint32_t id) {
    const std::uint32_t prefix = id & 0x7fffff00u;
    return prefix == 0x00134000u || prefix == 0x00134100u ||
           prefix == 0x00134900u || prefix == 0x00134b00u ||
           prefix == 0x00134c00u || prefix == 0x00131600u ||
           prefix == 0x00139600u || prefix == 0x0013d200u ||
           prefix == 0x0013f500u;
}

std::uint32_t read_u32_le_at(const std::vector<std::uint8_t>& bytes,
                             std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24u);
}

bool has_geometry_chunk(const std::vector<GeometryProbe::Chunk>& chunks,
                        std::uint64_t offset) {
    return std::any_of(chunks.begin(), chunks.end(),
                       [offset](const GeometryProbe::Chunk& chunk) {
                           return chunk.offset == offset;
                       });
}

bool classify_extra_vertex_payload(
    const std::vector<std::uint8_t>& bytes,
    std::size_t payload_begin,
    std::size_t payload_size,
    std::uint64_t source_chunk_offset,
    GeometryProbe::Table& table) {
    if (payload_begin > bytes.size() ||
        payload_size > bytes.size() - payload_begin) {
        return false;
    }

    std::size_t prefix = 0;
    while (prefix + 4u <= payload_size &&
           bytes[payload_begin + prefix] == 0x11u &&
           bytes[payload_begin + prefix + 1u] == 0x11u &&
           bytes[payload_begin + prefix + 2u] == 0x11u &&
           bytes[payload_begin + prefix + 3u] == 0x11u) {
        prefix += 4u;
    }

    const std::size_t data_size = payload_size - prefix;
    const std::size_t data_begin = payload_begin + prefix;
    if (data_size == 0u) {
        return false;
    }

    auto read_f32 = [&bytes](std::size_t at) {
        float value = 0.0f;
        std::memcpy(&value, bytes.data() + at, sizeof(value));
        return value;
    };
    auto looks_like_position = [&](std::size_t at) {
        const float x = read_f32(at);
        const float y = read_f32(at + 4u);
        const float z = read_f32(at + 8u);
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
               std::fabs(x) < 20000.0f && std::fabs(y) < 20000.0f &&
               std::fabs(z) < 20000.0f;
    };
    auto looks_like_unit_normal = [&](std::size_t at) {
        const float x = read_f32(at);
        const float y = read_f32(at + 4u);
        const float z = read_f32(at + 8u);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
            return false;
        }
        const float length_squared = x * x + y * y + z * z;
        return length_squared > 0.85f && length_squared < 1.15f;
    };

    if (data_size % 36u == 0u && data_size >= 36u &&
        data_size / 36u <= 0xffffffffu && looks_like_position(data_begin) &&
        (data_size < 72u || looks_like_position(data_begin + 36u))) {
        table.offset = source_chunk_offset + 8u + prefix;
        table.source_chunk_offset = source_chunk_offset;
        table.count = static_cast<std::uint32_t>(data_size / 36u);
        table.stride = 36u;
        table.index_width = 0u;
        table.kind = GeometryProbe::TableKind::Vertex;
        return true;
    }

    if (data_size % 12u == 0u && data_size >= 12u &&
        data_size / 12u <= 0xffffffffu &&
        looks_like_unit_normal(data_begin)) {
        table.offset = source_chunk_offset + 8u + prefix;
        table.source_chunk_offset = source_chunk_offset;
        table.count = static_cast<std::uint32_t>(data_size / 12u);
        table.stride = 12u;
        table.index_width = 0u;
        table.kind = GeometryProbe::TableKind::Normal;
        return true;
    }
    return false;
}

void add_geometry_chunks(const std::vector<std::uint8_t>& window,
                         std::uint64_t window_offset,
                         std::uint64_t primary_size,
                         std::uint64_t resource_size,
                         GeometryProbe& result) {
    for (std::size_t local = 0;
         local + 8 <= window.size() && local < primary_size; ++local) {
        const std::uint64_t relative = window_offset + local;
        if ((relative & 3u) != 0 || has_geometry_chunk(result.chunks, relative)) {
            continue;
        }
        const std::uint32_t id = read_u32_le_at(window, local);
        if (!is_geometry_chunk_id(id)) {
            continue;
        }
        const std::uint32_t size = read_u32_le_at(window, local + 4);
        if (size > resource_size - relative - 8u) {
            continue;
        }
        GeometryProbe::Chunk chunk;
        chunk.offset = relative;
        chunk.id = id;
        chunk.size = size;
        chunk.end = relative + 8u + size;
        result.chunks.push_back(chunk);

        // 0x00134003 is the first confirmed fixed-width table in the clean
        // vehicle geometry. Its payload is a sequence of hash/reference
        // pairs, not vertex data; keeping that distinction avoids treating
        // arbitrary floats inside a mesh as a table header.
        if ((id & 0x7fffffffu) == 0x00134003u && (size % 8u) == 0) {
            GeometryProbe::Table table;
            table.offset = relative + 8u;
            table.source_chunk_offset = relative;
            table.count = size / 8u;
            table.stride = 8;
            table.kind = GeometryProbe::TableKind::Reference;
            result.tables.push_back(table);
        }

        const std::size_t payload_local = local + 8u;
        const std::size_t payload_end = payload_local + size;
        if (payload_end <= window.size() &&
            (id & 0x7fffffffu) == 0x00134b03u && (size % 2u) == 0) {
            GeometryProbe::Table table;
            table.offset = relative + 8u;
            table.source_chunk_offset = relative;
            table.count = size / 2u;
            table.stride = 2;
            table.index_width = 2;
            table.kind = GeometryProbe::TableKind::Index;
            result.tables.push_back(table);
        }

        if (payload_end <= window.size() &&
            (id & 0x7fffffffu) == 0x00134b01u) {
            // Complex world meshes mix 36-byte vertex streams with 12-byte
            // normal streams. Divisibility by 36 alone is not proof of a
            // vertex table, so classify the first records before publishing
            // a table to the host-side probe.
            GeometryProbe::Table table;
            if (classify_extra_vertex_payload(window, payload_local, size,
                                               relative, table)) {
                result.tables.push_back(table);
            }
        }
    }
}

bool read_geometry_file_range(const std::filesystem::path& path,
                              std::uint64_t offset,
                              std::uint64_t length,
                              std::vector<std::uint8_t>& bytes,
                              std::string& error) {
    bytes.clear();
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "cannot open geometry file while mapping tables";
        return false;
    }
    bytes.resize(static_cast<std::size_t>(length));
    stream.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    stream.read(reinterpret_cast<char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
    if (static_cast<std::uint64_t>(stream.gcount()) != length) {
        bytes.clear();
        error = "short read while mapping a geometry table";
        return false;
    }
    return true;
}

bool build_geometry_tables(const std::filesystem::path& path,
                           const ResourceRecord* resource,
                           GeometryProbe& result,
                           std::string& error) {
    result.tables.clear();
    for (const GeometryProbe::Chunk& chunk : result.chunks) {
        const std::uint32_t normalized_id = chunk.id & 0x7fffffffu;
        if (normalized_id == 0x00134003u && (chunk.size % 8u) == 0) {
            GeometryProbe::Table table;
            table.offset = chunk.offset + 8u;
            table.source_chunk_offset = chunk.offset;
            table.count = chunk.size / 8u;
            table.stride = 8;
            table.kind = GeometryProbe::TableKind::Reference;
            result.tables.push_back(table);
            continue;
        }
        if (normalized_id == 0x00134b03u && (chunk.size % 2u) == 0) {
            GeometryProbe::Table table;
            table.offset = chunk.offset + 8u;
            table.source_chunk_offset = chunk.offset;
            table.count = chunk.size / 2u;
            table.stride = 2;
            table.index_width = 2;
            table.kind = GeometryProbe::TableKind::Index;
            result.tables.push_back(table);
            continue;
        }
        if (normalized_id != 0x00134b01u) {
            continue;
        }

        std::vector<std::uint8_t> payload;
        if (resource != nullptr) {
            if (!read_resource_range(path, *resource, chunk.offset + 8u,
                                     chunk.size, payload, error)) {
                return false;
            }
        } else if (!read_geometry_file_range(path, chunk.offset + 8u,
                                             chunk.size, payload, error)) {
            return false;
        }

        GeometryProbe::Table table;
        if (classify_extra_vertex_payload(payload, 0u, payload.size(),
                                           chunk.offset, table)) {
            result.tables.push_back(table);
        }
    }
    return true;
}

void pair_geometry_mesh_tables(GeometryProbe& result) {
    result.meshes.clear();
    for (std::size_t descriptor_index = 0;
         descriptor_index < result.chunks.size(); ++descriptor_index) {
        const GeometryProbe::Chunk& descriptor = result.chunks[descriptor_index];
        if ((descriptor.id & 0x7fffffffu) != 0x00134b02u) {
            continue;
        }
        const GeometryProbe::Table* index_table = nullptr;
        const GeometryProbe::Table* vertex_table = nullptr;
        for (std::size_t chunk_index = descriptor_index + 1;
             chunk_index < result.chunks.size(); ++chunk_index) {
            const GeometryProbe::Chunk& following = result.chunks[chunk_index];
            const std::uint32_t following_id = following.id & 0x7fffffffu;
            if (following_id == 0x00134b02u) {
                break;
            }
            const auto table_it = std::find_if(
                result.tables.begin(), result.tables.end(),
                [&following](const GeometryProbe::Table& table) {
                    return table.source_chunk_offset == following.offset;
                });
            if (table_it == result.tables.end()) {
                continue;
            }
            if (index_table == nullptr &&
                table_it->kind == GeometryProbe::TableKind::Index) {
                index_table = &*table_it;
                continue;
            }
            if (index_table != nullptr &&
                table_it->kind == GeometryProbe::TableKind::Vertex) {
                vertex_table = &*table_it;
                break;
            }
        }
        if (index_table == nullptr || vertex_table == nullptr) {
            continue;
        }
        GeometryProbe::Mesh mesh;
        mesh.descriptor_chunk_offset = descriptor.offset;
        mesh.index_table = *index_table;
        mesh.vertex_table = *vertex_table;
        result.meshes.push_back(mesh);
    }
}

void add_printable_strings(const std::vector<std::uint8_t>& bytes,
                           std::vector<std::string>& output) {
    std::string candidate;
    for (std::uint8_t byte : bytes) {
        if (byte >= 0x20 && byte <= 0x7e) {
            candidate.push_back(static_cast<char>(byte));
        } else {
            if (candidate.size() >= 4) {
                output.push_back(candidate);
            }
            candidate.clear();
        }
    }
    if (candidate.size() >= 4) {
        output.push_back(candidate);
    }
}

} // namespace

bool probe_geometry_resource(const std::filesystem::path& path,
                             const ResourceRecord& resource,
                             GeometryProbe& result,
                             std::string& error) {
    result = {};
    error.clear();
    if (classify_resource(resource.name) != ResourceKind::Geometry) {
        error = "resource is not classified as GEOMETRY.BIN";
        return false;
    }
    result.resource_size = resource.size;
    const std::uint64_t prefix_size = std::min<std::uint64_t>(resource.size, 64);
    if (!read_resource_range(path, resource, 0, prefix_size, result.prefix,
                             error)) {
        return false;
    }

    add_printable_strings(result.prefix, result.printable_strings);

    constexpr std::uint64_t kGeometryScanWindow = 1024u * 1024u;
    std::uint64_t window_offset = 0;
    while (window_offset < resource.size) {
        const std::uint64_t remaining = resource.size - window_offset;
        const std::uint64_t primary =
            std::min<std::uint64_t>(remaining, kGeometryScanWindow);
        const std::uint64_t requested = std::min<std::uint64_t>(remaining, primary + 7u);
        std::vector<std::uint8_t> window;
        if (!read_resource_range(path, resource, window_offset, requested, window,
                                 error)) {
            return false;
        }
        add_geometry_chunks(window, window_offset, primary, resource.size, result);
        window_offset += primary;
    }
    if (!build_geometry_tables(path, &resource, result, error)) {
        return false;
    }
    pair_geometry_mesh_tables(result);
    return true;
}

bool probe_geometry_file(const std::filesystem::path& path,
                         GeometryProbe& result,
                         std::string& error) {
    result = {};
    error.clear();
    std::error_code stat_error;
    result.resource_size = std::filesystem::file_size(path, stat_error);
    if (stat_error) {
        error = "cannot stat geometry file: " + stat_error.message();
        return false;
    }
    const std::uint64_t prefix_size = std::min<std::uint64_t>(result.resource_size, 64);
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "cannot open geometry file";
        return false;
    }
    result.prefix.resize(static_cast<std::size_t>(prefix_size));
    if (prefix_size != 0) {
        stream.read(reinterpret_cast<char*>(result.prefix.data()),
                    static_cast<std::streamsize>(prefix_size));
        if (static_cast<std::uint64_t>(stream.gcount()) != prefix_size) {
            result.prefix.clear();
            error = "short read while probing geometry file";
            return false;
        }
    }

    add_printable_strings(result.prefix, result.printable_strings);

    constexpr std::uint64_t kGeometryScanWindow = 1024u * 1024u;
    std::uint64_t window_offset = 0;
    while (window_offset < result.resource_size) {
        const std::uint64_t remaining = result.resource_size - window_offset;
        const std::uint64_t primary =
            std::min<std::uint64_t>(remaining, kGeometryScanWindow);
        const std::uint64_t requested = std::min<std::uint64_t>(remaining, primary + 7u);
        std::vector<std::uint8_t> window(static_cast<std::size_t>(requested));
        stream.seekg(static_cast<std::streamoff>(window_offset), std::ios::beg);
        stream.read(reinterpret_cast<char*>(window.data()),
                    static_cast<std::streamsize>(window.size()));
        if (static_cast<std::uint64_t>(stream.gcount()) != requested) {
            error = "short read while scanning geometry chunks";
            return false;
        }
        add_geometry_chunks(window, window_offset, primary, result.resource_size,
                            result);
        window_offset += primary;
    }
    if (!build_geometry_tables(path, nullptr, result, error)) {
        return false;
    }
    pair_geometry_mesh_tables(result);
    return true;
}

bool read_geometry_table(const std::filesystem::path& path,
                         const ResourceRecord& resource,
                         const GeometryProbe::Table& table,
                         std::vector<std::uint8_t>& bytes,
                         std::string& error) {
    bytes.clear();
    error.clear();
    if (table.stride == 0 || table.count == 0) {
        error = "geometry table has no count or stride";
        return false;
    }
    const std::uint64_t total =
        static_cast<std::uint64_t>(table.stride) * table.count;
    if (table.count != 0 && total / table.count != table.stride) {
        error = "geometry table size overflows";
        return false;
    }
    return read_resource_range(path, resource, table.offset, total, bytes, error);
}

bool decode_geometry_vertices(const std::vector<std::uint8_t>& bytes,
                              const GeometryProbe::Table& table,
                              std::vector<GeometryVertex>& vertices,
                              std::string& error) {
    vertices.clear();
    error.clear();
    if (table.kind != GeometryProbe::TableKind::Vertex || table.stride < 12 ||
        table.count == 0) {
        error = "geometry vertex table needs a vertex kind, count and 12-byte position";
        return false;
    }
    const std::uint64_t required =
        static_cast<std::uint64_t>(table.count) * table.stride;
    if (required > bytes.size()) {
        error = "vertex table bytes are shorter than count multiplied by stride";
        return false;
    }
    vertices.reserve(table.count);
    for (std::uint32_t i = 0; i < table.count; ++i) {
        const std::size_t offset = static_cast<std::size_t>(i) * table.stride;
        GeometryVertex vertex;
        std::memcpy(&vertex.x, bytes.data() + offset, sizeof(float));
        std::memcpy(&vertex.y, bytes.data() + offset + 4, sizeof(float));
        std::memcpy(&vertex.z, bytes.data() + offset + 8, sizeof(float));
        std::memcpy(&vertex.nx, bytes.data() + offset + 12, sizeof(float));
        std::memcpy(&vertex.ny, bytes.data() + offset + 16, sizeof(float));
        std::memcpy(&vertex.nz, bytes.data() + offset + 20, sizeof(float));
        std::memcpy(&vertex.color, bytes.data() + offset + 24,
                    sizeof(std::uint32_t));
        std::memcpy(&vertex.u, bytes.data() + offset + 28, sizeof(float));
        std::memcpy(&vertex.v, bytes.data() + offset + 32, sizeof(float));
        vertices.push_back(vertex);
    }
    return true;
}

bool decode_geometry_indices(const std::vector<std::uint8_t>& bytes,
                             const GeometryProbe::Table& table,
                             std::vector<std::uint32_t>& indices,
                             std::string& error) {
    indices.clear();
    error.clear();
    if (table.kind != GeometryProbe::TableKind::Index ||
        (table.index_width != 2 && table.index_width != 4) ||
        table.stride < table.index_width || table.count == 0) {
        error = "geometry index table needs an index kind, count and 16/32-bit width";
        return false;
    }
    const std::uint64_t required =
        static_cast<std::uint64_t>(table.count) * table.stride;
    if (required > bytes.size()) {
        error = "index table bytes are shorter than count multiplied by stride";
        return false;
    }
    indices.reserve(table.count);
    for (std::uint32_t i = 0; i < table.count; ++i) {
        const std::size_t offset = static_cast<std::size_t>(i) * table.stride;
        if (table.index_width == 2) {
            const std::uint32_t value =
                static_cast<std::uint32_t>(bytes[offset]) |
                (static_cast<std::uint32_t>(bytes[offset + 1]) << 8u);
            indices.push_back(value);
        } else {
            const std::uint32_t value =
                static_cast<std::uint32_t>(bytes[offset]) |
                (static_cast<std::uint32_t>(bytes[offset + 1]) << 8u) |
                (static_cast<std::uint32_t>(bytes[offset + 2]) << 16u) |
                (static_cast<std::uint32_t>(bytes[offset + 3]) << 24u);
            indices.push_back(value);
        }
    }
    return true;
}

} // namespace nfsmw
