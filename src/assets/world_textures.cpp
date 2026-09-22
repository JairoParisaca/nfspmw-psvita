#include "asset_store_internal.hpp"
namespace nfsmw::assets {

TpkTextureProbe AssetStore::read_world_texture(const char* world_path,
                                   const char* texture_name,
                                   std::uint32_t* pixels,
                                   std::size_t pixel_capacity) {
    TpkTextureProbe result;
    if (world_path == nullptr || world_path[0] == '\0' ||
        texture_name == nullptr || texture_name[0] == '\0' ||
        pixels == nullptr) {
        return result;
    }

    char platform_path[128]{};
    if (!resolve_data_path(world_path,
                           platform_path, sizeof(platform_path))) {
        return result;
    }
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(platform_path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return result;
    }
    const std::int64_t file_end = nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    if (file_end <= 0) {
        nfsmw::platform::close_file(file);
        return result;
    }
    const std::uint64_t file_size = static_cast<std::uint64_t>(file_end);

    // World BIN files have a hierarchical scene header at offset zero. The
    // value at 0x88 points to a zero/padding marker immediately before the
    // embedded BPACK that owns the world's TPK. It is not a file size and it
    // is not an offset into GLOBALB.BUN.
    std::uint8_t world_header[0x90]{};
    if (file_size < sizeof(world_header) ||
        !read_exact_at(file, 0, world_header, sizeof(world_header))) {
        nfsmw::platform::close_file(file);
        return result;
    }
    std::uint64_t embedded_offset = read_u32_le(world_header + 0x88u);
    if (embedded_offset >= file_size) {
        nfsmw::platform::close_file(file);
        return result;
    }
    while (embedded_offset + kHeaderSize <= file_size) {
        std::uint8_t header[8]{};
        if (!read_exact_at(file, embedded_offset, header, sizeof(header))) {
            nfsmw::platform::close_file(file);
            return result;
        }
        const std::uint32_t tag = read_u32_le(header);
        const std::uint32_t size = read_u32_le(header + 4u);
        if (tag != 0u) {
            break;
        }
        // Only skip bounded zero chunks. A random zero area must not turn
        // into an unchecked walk through a multi-megabyte world asset.
        if (size >= 0x1000u ||
            embedded_offset + kHeaderSize + size > file_size) {
            nfsmw::platform::close_file(file);
            return result;
        }
        embedded_offset += kHeaderSize + size;
    }

    // A world BIN can contain several sibling BPACKs. The first one is often
    // the large environment atlas, while the requested scene texture may be
    // stored in a later BPACK. The previous reader inspected only the first
    // root, so PlatformCrib loaded its geometry but always reported missing
    // INDUSTRIAL_SCENE/FLOOR1 textures.
    std::uint64_t search_offset = embedded_offset;
    const std::size_t requested_name_length = std::strlen(texture_name);
    while (search_offset + kHeaderSize <= file_size) {
        ChunkHeader root;
        if (!find_chunk_in_range(file, file_size, search_offset, file_size,
                                 kBpack, root)) {
            break;
        }

        ChunkHeader manifest;
        ChunkHeader payload;
        ChunkHeader texture_info;
        ChunkHeader payload_data;
        const bool found =
            find_chunk_in_range(file, file_size, root.offset + kHeaderSize,
                                root.end, kManifest, manifest) &&
            find_chunk_in_range(file, file_size, root.offset + kHeaderSize,
                                root.end, kPayload, payload) &&
            find_chunk_in_range(file, file_size, manifest.offset + kHeaderSize,
                                manifest.end, kTpkTextureInfo, texture_info) &&
            find_chunk_in_range(file, file_size, payload.offset + kHeaderSize,
                                payload.end, kPayloadData, payload_data);
        if (!found || texture_info.size == 0 ||
            texture_info.size > kStandaloneTpkMaxMetadata ||
            payload_data.size == 0) {
            search_offset = root.end;
            continue;
        }
        if (!read_exact_at(file, texture_info.offset + kHeaderSize,
                           platform_tpk_metadata, texture_info.size)) {
            search_offset = root.end;
            continue;
        }

        const std::size_t record_count =
            texture_info.size / kStandaloneTpkRecordSize;
        for (std::size_t index = 0; index < record_count; ++index) {
            const std::size_t record = index * kStandaloneTpkRecordSize;
            char name[25]{};
            for (std::size_t i = 0; i + 1 < sizeof(name); ++i) {
                const std::uint8_t value =
                    platform_tpk_metadata[record + kStandaloneTpkNameOffset + i];
                if (value == 0 || value < 0x20u || value > 0x7eu) {
                    break;
                }
                name[i] = static_cast<char>(value);
            }
            if (requested_name_length != std::strlen(name) ||
                std::strcmp(name, texture_name) != 0) {
                continue;
            }

            const std::uint8_t* metadata = platform_tpk_metadata + record;
            result.read_ok = true;
            result.metadata_ok = true;
            result.texture_count = static_cast<std::uint32_t>(record_count);
            result.texture_index = static_cast<std::uint32_t>(index);
            std::memcpy(result.name, name, sizeof(result.name));
            result.image_offset = read_u32_le(
                metadata + kStandaloneTpkImageOffset);
            result.image_size = read_u32_le(
                metadata + kStandaloneTpkImageSizeOffset);
            result.base_image_size = result.image_size;
            result.width = read_u16_le(metadata + kStandaloneTpkWidthOffset);
            result.height = read_u16_le(metadata + kStandaloneTpkHeightOffset);
            // Infer DXT1/DXT3 from the dimensions, payload size and the
            // console compression byte. DXT1 uses 8 bytes per 4x4 block;
            // DXT3 uses 16 bytes per block.
            const std::uint64_t block_count =
                static_cast<std::uint64_t>((result.width + 3u) / 4u) *
                ((result.height + 3u) / 4u);
            const std::uint64_t dxt1_size = block_count * 8u;
            const std::uint8_t console_format =
                metadata[kTpkCompressionOffset];
            result.compression = result.image_size > dxt1_size ||
                                 console_format == 0x24u
                ? 0x33545844u : 0x31545844u;
            result.mipmap_levels = metadata[kTpkMipMapOffset];

            const std::uint64_t payload_begin =
                payload_data.offset + kHeaderSize;
            const std::uint64_t image_end =
                static_cast<std::uint64_t>(result.image_offset) +
                static_cast<std::uint64_t>(result.image_size);
            const std::uint64_t bytes_per_block =
                result.compression == 0x33545844u ? 16u : 8u;
            const std::uint64_t expected_blocks =
                static_cast<std::uint64_t>((result.width + 3u) / 4u) *
                ((result.height + 3u) / 4u) * bytes_per_block;
            if (result.width == 0 || result.height == 0 ||
                image_end > payload_data.size ||
                result.image_size > kStandaloneTpkMaxImage ||
                expected_blocks > result.image_size ||
                static_cast<std::uint64_t>(result.width) * result.height >
                    pixel_capacity ||
                !read_exact_at(file, payload_begin + result.image_offset,
                               platform_tpk_image, result.image_size)) {
                break;
            }
            result.texture_ok = result.compression == 0x33545844u
                ? decode_dxt3_memory(platform_tpk_image, result.image_size,
                                     result.width, result.height, pixels,
                                     pixel_capacity)
                : decode_dxt1_memory(platform_tpk_image, result.image_size,
                                     result.width, result.height, pixels,
                                     pixel_capacity);
            nfsmw::platform::close_file(file);
            return result;
        }
        search_offset = root.end;
    }
    nfsmw::platform::close_file(file);
    return result;
}

TpkTextureProbe AssetStore::read_platform_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity) {
    TpkTextureProbe result = read_world_texture(
        "FRONTEND/PLATFORMS/PlatformCrib.BIN", texture_name, pixels,
        pixel_capacity);
    if (result.read_ok || texture_name == nullptr || texture_name[0] == '\0') {
        return result;
    }

    // Geometry material names omit the TPK namespace. PlatformCrib stores
    // these records as QRACE_FLOOR1 and QRACE_INDUSTRIAL_SCENE; keep the
    // shorter namespaces as compatibility fallbacks for other revisions.
    const char* prefixes[] = {"QRACE_", "RACE_", "E_"};
    const std::size_t length = std::strlen(texture_name);
    for (const char* prefix : prefixes) {
        char prefixed_name[64]{};
        const std::size_t prefix_length = std::strlen(prefix);
        if (length + prefix_length + 1u >= sizeof(prefixed_name)) {
            continue;
        }
        std::memcpy(prefixed_name, prefix, prefix_length);
        std::memcpy(prefixed_name + prefix_length, texture_name,
                    length + 1u);
        result = read_world_texture(
            "FRONTEND/PLATFORMS/PlatformCrib.BIN", prefixed_name, pixels,
            pixel_capacity);
        if (result.read_ok) {
            return result;
        }
    }
    return result;
}

}
