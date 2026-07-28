#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nfsmw {

enum class FormatKind {
    Unknown,
    Vpak,
    Jdlz,
    Bpack,
    Bchunk,
};

struct ProbeResult {
    FormatKind kind = FormatKind::Unknown;
    std::uint64_t file_size = 0;
    std::uint32_t version = 0;
    std::uint32_t declared_size = 0;
    std::uint32_t declared_compressed_size = 0;
    std::uint32_t chunk_id = 0;
    std::uint32_t chunk_size = 0;
    bool header_is_consistent = false;
    std::string detail;
};

enum class BChunkKind {
    Bpack,
    Manifest,
    Payload,
    Extended,
};

struct BChunkRecord {
    BChunkKind kind = BChunkKind::Extended;
    std::uint64_t offset = 0;
    std::uint32_t id = 0;
    std::uint32_t size = 0;
    std::uint64_t end = 0;
};

struct ManifestEntry {
    std::uint64_t offset = 0;
    std::uint32_t id = 0;
    std::uint32_t size = 0;
    std::vector<std::string> strings;
};

struct ResourceRecord {
    std::string name;
    std::uint64_t root_offset = 0;
    std::uint64_t payload_chunk_offset = 0;
    std::uint64_t data_offset = 0;
    std::uint64_t data_end = 0;
    std::uint32_t size = 0;
};

// A coarse type classification used by the streamer. It deliberately does
// not claim that a .BIN file has been fully decoded yet.
enum class ResourceKind {
    Unknown,
    TexturePack,
    Geometry,
    TextureDatabase,
    VinylData,
    Binary,
};

ProbeResult probe_file(const std::filesystem::path& path);
const char* format_kind_name(FormatKind kind);
std::string lowercase_extension(const std::filesystem::path& path);

// Decompresses the NFSMW-specific JDLZ v2 stream. The function never trusts
// lengths from the file without checking them against the input/output bounds.
bool decompress_jdlz(const std::vector<std::uint8_t>& input,
                     std::vector<std::uint8_t>& output,
                     std::string& error);

// Scans only 8-byte headers. Payloads are never loaded into memory, which is
// important for the multi-hundred-megabyte track bundles.
bool scan_bchunks(const std::filesystem::path& path,
                  std::vector<BChunkRecord>& records,
                  std::string& error,
                  bool include_extended = false);

const char* bchunk_kind_name(BChunkKind kind);

bool read_manifest_entries(const std::filesystem::path& path,
                           const BChunkRecord& manifest,
                           std::vector<ManifestEntry>& entries,
                           std::string& error);

// Resolves the asset path stored in manifest 33310001 to the bytes in payload
// 33320002. Offsets are absolute within the original BUN/BIN file.
bool resolve_bpack_resources(const std::filesystem::path& path,
                             const std::vector<BChunkRecord>& records,
                             std::vector<ResourceRecord>& resources,
                             std::string& error);

// Reads [relative_offset, relative_offset + length) from one resolved
// resource. The file is seeked directly; the complete payload is never read.
bool read_resource_range(const std::filesystem::path& path,
                         const ResourceRecord& resource,
                         std::uint64_t relative_offset,
                         std::uint64_t length,
                         std::vector<std::uint8_t>& output,
                         std::string& error);

ResourceKind classify_resource(const std::string& name);
const char* resource_kind_name(ResourceKind kind);

} // namespace nfsmw
