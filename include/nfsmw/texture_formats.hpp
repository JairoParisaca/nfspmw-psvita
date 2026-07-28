#pragma once

#include "nfsmw/asset_formats.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nfsmw {

enum class TextureBlockKind {
    Huff,
    Raww,
};

struct TextureBlock {
    TextureBlockKind kind = TextureBlockKind::Huff;
    std::uint64_t relative_offset = 0;
    std::uint32_t magic = 0;
    std::uint32_t version = 0;
    std::uint32_t field_a = 0;
    std::uint32_t field_b = 0;
};

struct RawwHeader {
    std::uint32_t version = 0;
    std::uint32_t uncompressed_size = 0;
    std::uint32_t declared_size = 0;
};

enum class DxtFormat {
    Unknown,
    Dxt1,
    Dxt2,
    Dxt3,
    Dxt4,
    Dxt5,
    Argb,
    P8,
};

struct DxtTextureMetadata {
    std::int32_t field_a = 0;
    std::int32_t field_b = 0;
    std::int32_t field_c = 0;
    std::string name;
    std::uint32_t name_hash = 0;
    std::int32_t usage = 0;
    std::int32_t field_g = 0;
    std::uint32_t field_h = 0;
    std::uint32_t field_i = 0;
    std::uint32_t field_j = 0;
    std::uint32_t field_k = 0;
    std::int32_t field_l = 0;
    std::uint16_t dimension_a = 0;
    std::uint16_t dimension_b = 0;
    std::int32_t field_o = 0;
    std::int32_t field_p = 0;
    std::int32_t field_q = 0;
    std::int32_t field_r = 0;
    std::int32_t field_s = 0;
    std::int32_t field_t = 0;
    std::int32_t field_u = 0;
    std::int32_t field_v = 0;
    std::uint8_t extra[20]{};
    std::int32_t field_x = 0;
    std::int32_t field_y = 0;
    std::int32_t field_z = 0;
    std::int32_t field_aa = 0;
    std::int32_t field_ab = 0;
    std::uint32_t texture_format = 0;
    std::int32_t field_ad = 0;
    std::int32_t field_ae = 0;
};

const char* dxt_format_name(std::uint32_t format);
std::uint64_t dxt_expected_data_bytes(const DxtTextureMetadata& metadata);

bool decompress_raww(const std::vector<std::uint8_t>& input,
                     RawwHeader& header,
                     std::vector<std::uint8_t>& output,
                     std::string& error);

// Parses the 156-byte texture metadata record used at the start of the
// decompressed RAWW payload. No texture pixels are copied by this function.
bool parse_dxt_metadata(const std::vector<std::uint8_t>& payload,
                        DxtTextureMetadata& metadata,
                        std::string& error);

struct TexturePackProbe {
    std::uint64_t resource_size = 0;
    std::uint64_t bytes_scanned = 0;
    std::vector<TextureBlock> blocks;
};

const char* texture_block_kind_name(TextureBlockKind kind);

// Scans a TPK in bounded windows. The first milestone only identifies the
// block signatures and preserves their four header words; it does not yet
// claim to decode HUFF or upload DXT textures to VitaGL.
bool probe_texture_pack(const std::filesystem::path& path,
                        const ResourceRecord& resource,
                        TexturePackProbe& result,
                        std::string& error);

struct GeometryProbe {
    std::uint64_t resource_size = 0;
    std::vector<std::uint8_t> prefix;
    std::vector<std::string> printable_strings;
    struct Chunk {
        std::uint64_t offset = 0;
        std::uint32_t id = 0;
        std::uint32_t size = 0;
        std::uint64_t end = 0;
    };
    enum class TableKind {
        Unknown,
        Reference,
        Vertex,
        Normal,
        Index,
    };
    struct Table {
        std::uint64_t offset = 0;
        std::uint64_t source_chunk_offset = 0;
        std::uint32_t count = 0;
        std::uint32_t stride = 0;
        std::uint32_t index_width = 0;
        TableKind kind = TableKind::Unknown;
    };
    struct Mesh {
        std::uint64_t descriptor_chunk_offset = 0;
        Table index_table;
        Table vertex_table;
    };
    std::vector<Chunk> chunks;
    std::vector<Table> tables;
    std::vector<Mesh> meshes;
};

const char* geometry_table_kind_name(GeometryProbe::TableKind kind);

// Reads a caller-selected table without loading the whole GEOMETRY.BIN.
// This is the common path for Vita streaming once a mesh descriptor supplies
// its offset, count and stride.
bool read_geometry_table(const std::filesystem::path& path,
                         const ResourceRecord& resource,
                         const GeometryProbe::Table& table,
                         std::vector<std::uint8_t>& bytes,
                         std::string& error);

struct GeometryVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float nx = 0.0f;
    float ny = 0.0f;
    float nz = 0.0f;
    std::uint32_t color = 0;
    float u = 0.0f;
    float v = 0.0f;
};

// Decodes the common little-endian position prefix of a selected vertex
// table. Attributes after the first three floats remain in the raw stride so
// later passes can map normals, UVs and tangents without losing information.
bool decode_geometry_vertices(const std::vector<std::uint8_t>& bytes,
                              const GeometryProbe::Table& table,
                              std::vector<GeometryVertex>& vertices,
                              std::string& error);

// Decodes a selected 16- or 32-bit index table. The table descriptor carries
// the width because the container does not use one universal index size.
bool decode_geometry_indices(const std::vector<std::uint8_t>& bytes,
                             const GeometryProbe::Table& table,
                             std::vector<std::uint32_t>& indices,
                             std::string& error);

// Geometry.BIN is intentionally kept as a raw, inspectable stream until its
// mesh/vertex table is mapped. This helper reads only a tiny prefix and
// extracts embedded labels, which is enough to drive the next reverse-
// engineering pass without copying the whole vehicle bundle.
bool probe_geometry_resource(const std::filesystem::path& path,
                             const ResourceRecord& resource,
                             GeometryProbe& result,
                             std::string& error);

// Some vehicle GEOMETRY.BIN files are standalone containers rather than
// BPACK resources. This overload reads the same bounded prefix directly.
bool probe_geometry_file(const std::filesystem::path& path,
                         GeometryProbe& result,
                         std::string& error);

} // namespace nfsmw
