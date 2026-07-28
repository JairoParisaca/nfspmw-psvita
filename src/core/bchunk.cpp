#include "nfsmw/asset_formats.hpp"

#include <fstream>
#include <limits>
#include <algorithm>
#include <string>
#include <vector>

namespace nfsmw {
namespace {

constexpr std::uint32_t kBpack = 0xB3300000u;
constexpr std::uint32_t kManifest = 0xB3310000u;
constexpr std::uint32_t kPayload = 0xB3320000u;
constexpr std::uint32_t kManifestAsset = 0x33310001u;
constexpr std::uint32_t kPayloadData = 0x33320002u;

std::uint32_t read_u32_le(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[3]) << 24u);
}

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& bytes,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24u);
}

bool is_extended(std::uint32_t id) {
    const std::uint32_t family = id & 0xFFFF0000u;
    return family == 0x33310000u || family == 0x33320000u ||
           family == 0x33330000u;
}

bool is_known(std::uint32_t id) {
    return id == kBpack || id == kManifest || id == kPayload;
}

BChunkKind kind_for(std::uint32_t id) {
    if (id == kBpack) {
        return BChunkKind::Bpack;
    }
    if (id == kManifest) {
        return BChunkKind::Manifest;
    }
    if (id == kPayload) {
        return BChunkKind::Payload;
    }
    return BChunkKind::Extended;
}

} // namespace

bool scan_bchunks(const std::filesystem::path& path,
                  std::vector<BChunkRecord>& records,
                  std::string& error,
                  bool include_extended) {
    records.clear();
    error.clear();

    std::error_code stat_error;
    const std::uint64_t file_size = std::filesystem::file_size(path, stat_error);
    if (stat_error) {
        error = "cannot stat bundle: " + stat_error.message();
        return false;
    }
    if (file_size < 8) {
        error = "bundle is shorter than a bChunk header";
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "cannot open bundle";
        return false;
    }

    constexpr std::size_t block_size = 1024 * 1024;
    std::vector<std::uint8_t> buffer(block_size + 8);
    std::uint64_t block_offset = 0;

    while (block_offset < file_size) {
        const std::uint64_t remaining = file_size - block_offset;
        const std::size_t primary_size = static_cast<std::size_t>(
            remaining < block_size ? remaining : block_size);
        const std::size_t read_size = static_cast<std::size_t>(
            remaining < block_size + 8 ? remaining : block_size + 8);

        stream.seekg(static_cast<std::streamoff>(block_offset), std::ios::beg);
        stream.read(reinterpret_cast<char*>(buffer.data()),
                    static_cast<std::streamsize>(read_size));
        if (static_cast<std::size_t>(stream.gcount()) != read_size) {
            error = "short read while scanning bundle";
            return false;
        }

        // EA bChunk records in these files are 4-byte aligned. Only inspect
        // offsets belonging to the primary part of this block; the 8-byte
        // overlap is used solely to read a header crossing the boundary.
        for (std::size_t local = 0; local + 8 <= read_size && local < primary_size;
             local += 4) {
            const std::uint8_t* header = buffer.data() + local;
            const std::uint32_t id = read_u32_le(header);
            if (!is_known(id) && !(include_extended && is_extended(id))) {
                continue;
            }

            const std::uint32_t size = read_u32_le(header + 4);
            const std::uint64_t absolute = block_offset + local;
            if (size > file_size - absolute - 8) {
                continue;
            }

            records.push_back({kind_for(id), absolute, id, size,
                               absolute + 8u + static_cast<std::uint64_t>(size)});
        }

        block_offset += primary_size;
    }

    return true;
}

const char* bchunk_kind_name(BChunkKind kind) {
    switch (kind) {
    case BChunkKind::Bpack:
        return "BPACK";
    case BChunkKind::Manifest:
        return "MANIFEST";
    case BChunkKind::Payload:
        return "PAYLOAD";
    case BChunkKind::Extended:
        return "EXTENDED";
    }
    return "EXTENDED";
}

bool read_manifest_entries(const std::filesystem::path& path,
                           const BChunkRecord& manifest,
                           std::vector<ManifestEntry>& entries,
                           std::string& error) {
    entries.clear();
    error.clear();
    if (manifest.kind != BChunkKind::Manifest) {
        error = "record is not a manifest chunk";
        return false;
    }
    // Manifests are small metadata tables. Refuse unreasonable sizes so a
    // malformed file cannot turn this helper into a large allocation.
    constexpr std::uint32_t max_manifest_size = 64u * 1024u * 1024u;
    if (manifest.size > max_manifest_size) {
        error = "manifest is too large to index safely";
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "cannot open bundle for manifest reading";
        return false;
    }
    stream.seekg(static_cast<std::streamoff>(manifest.offset + 8),
                 std::ios::beg);
    std::vector<std::uint8_t> data(manifest.size);
    stream.read(reinterpret_cast<char*>(data.data()),
                static_cast<std::streamsize>(data.size()));
    if (static_cast<std::size_t>(stream.gcount()) != data.size()) {
        error = "short read while reading manifest";
        return false;
    }

    std::size_t position = 0;
    while (position + 8 <= data.size()) {
        const std::uint32_t id = read_u32_le(data, position);
        const std::uint32_t size = read_u32_le(data, position + 4);
        if (id == 0 && size == 0) {
            break;
        }
        if (size > data.size() - position - 8) {
            error = "manifest child exceeds its parent chunk";
            return false;
        }

        ManifestEntry entry;
        entry.offset = manifest.offset + 8 + position;
        entry.id = id;
        entry.size = size;

        const std::size_t payload_begin = position + 8;
        const std::size_t payload_end = payload_begin + size;
        std::string candidate;
        for (std::size_t i = payload_begin; i < payload_end; ++i) {
            const unsigned char byte = data[i];
            if (byte >= 0x20 && byte <= 0x7E) {
                candidate.push_back(static_cast<char>(byte));
            } else {
                if (candidate.size() >= 4) {
                    entry.strings.push_back(candidate);
                }
                candidate.clear();
            }
        }
        if (candidate.size() >= 4) {
            entry.strings.push_back(candidate);
        }
        entries.push_back(std::move(entry));
        position += 8 + size;
    }
    return true;
}

namespace {

bool is_inside(const BChunkRecord& child, const BChunkRecord& parent) {
    return child.offset >= parent.offset && child.end <= parent.end;
}

std::string choose_resource_name(const std::vector<ManifestEntry>& entries) {
    std::string best;
    for (const auto& entry : entries) {
        if (entry.id != kManifestAsset) {
            continue;
        }
        for (const auto& value : entry.strings) {
            const bool has_separator = value.find('\\') != std::string::npos ||
                                       value.find('/') != std::string::npos;
            const bool has_extension = value.find('.') != std::string::npos;
            if (has_separator && has_extension && value.size() > best.size()) {
                best = value;
            }
        }
    }
    return best;
}

} // namespace

bool resolve_bpack_resources(const std::filesystem::path& path,
                             const std::vector<BChunkRecord>& records,
                             std::vector<ResourceRecord>& resources,
                             std::string& error) {
    resources.clear();
    error.clear();

    std::vector<BChunkRecord> extended_records;
    if (!scan_bchunks(path, extended_records, error, true)) {
        return false;
    }

    for (const auto& root : records) {
        if (root.kind != BChunkKind::Bpack) {
            continue;
        }

        const BChunkRecord* manifest = nullptr;
        const BChunkRecord* payload = nullptr;
        for (const auto& candidate : records) {
            if (!is_inside(candidate, root)) {
                continue;
            }
            if (candidate.kind == BChunkKind::Manifest) {
                manifest = &candidate;
            } else if (candidate.kind == BChunkKind::Payload) {
                payload = &candidate;
            }
        }
        if (manifest == nullptr || payload == nullptr) {
            error = "BPACK is missing manifest or payload";
            return false;
        }

        std::vector<ManifestEntry> manifest_entries;
        if (!read_manifest_entries(path, *manifest, manifest_entries, error)) {
            return false;
        }
        const std::string resource_name = choose_resource_name(manifest_entries);
        if (resource_name.empty()) {
            error = "manifest has no path-like 33310001 resource name";
            return false;
        }

        std::vector<const BChunkRecord*> data_chunks;
        for (const auto& candidate : extended_records) {
            if (candidate.id == kPayloadData && is_inside(candidate, *payload)) {
                data_chunks.push_back(&candidate);
            }
        }
        if (data_chunks.empty()) {
            error = "payload has no 33320002 data chunk";
            return false;
        }

        // Current NFSMW bundles use one 33320002 data block per BPACK. Keep
        // the loop generic so multi-block bundles remain representable.
        for (const BChunkRecord* data : data_chunks) {
            resources.push_back({resource_name,
                                 root.offset,
                                 data->offset,
                                 data->offset + 8,
                                 data->end,
                                 data->size});
        }
    }
    return !resources.empty();
}

bool read_resource_range(const std::filesystem::path& path,
                         const ResourceRecord& resource,
                         std::uint64_t relative_offset,
                         std::uint64_t length,
                         std::vector<std::uint8_t>& output,
                         std::string& error) {
    output.clear();
    error.clear();

    if (relative_offset > resource.size) {
        error = "requested resource offset is outside the resource";
        return false;
    }
    if (length > static_cast<std::uint64_t>(resource.size) - relative_offset) {
        error = "requested resource range exceeds the resource";
        return false;
    }
    if (length > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        error = "requested resource range does not fit in memory";
        return false;
    }
    if (length > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max())) {
        error = "requested resource range exceeds stream limits";
        return false;
    }
    if (resource.data_offset > std::numeric_limits<std::uint64_t>::max() - relative_offset) {
        error = "resource file offset overflows";
        return false;
    }
    const std::uint64_t absolute_offset = resource.data_offset + relative_offset;

    std::error_code stat_error;
    const std::uint64_t file_size = std::filesystem::file_size(path, stat_error);
    if (stat_error) {
        error = "cannot stat resource file: " + stat_error.message();
        return false;
    }
    if (absolute_offset > file_size || length > file_size - absolute_offset) {
        error = "resource range exceeds the source file";
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "cannot open resource file";
        return false;
    }
    stream.seekg(static_cast<std::streamoff>(absolute_offset), std::ios::beg);
    if (!stream) {
        error = "cannot seek to resource range";
        return false;
    }

    output.resize(static_cast<std::size_t>(length));
    if (length == 0) {
        return true;
    }
    stream.read(reinterpret_cast<char*>(output.data()),
                static_cast<std::streamsize>(length));
    if (static_cast<std::uint64_t>(stream.gcount()) != length) {
        output.clear();
        error = "short read while streaming resource range";
        return false;
    }
    return true;
}

} // namespace nfsmw
