#include "asset_store_internal.hpp"

#include <cctype>
#include <cstring>

namespace nfsmw::assets {

namespace {

bool equal_ascii_ignore_case(const char* left, const char* right) {
    if (left == nullptr || right == nullptr) {
        return false;
    }
    while (*left != '\0' && *right != '\0') {
        const unsigned char left_value = static_cast<unsigned char>(*left++);
        const unsigned char right_value = static_cast<unsigned char>(*right++);
        if (std::tolower(left_value) != std::tolower(right_value)) {
            return false;
        }
    }
    return *left == '\0' && *right == '\0';
}

} // namespace

TpkTextureProbe AssetStore::read_global_texture(const char* bun_path,
                                    std::uint32_t resource_index,
                                    std::uint32_t texture_index,
                                    std::uint32_t* pixels,
                                    std::size_t pixel_capacity) {
    TpkTextureProbe result;
    const BunIndexSummary index = scan_bun_index(bun_path);
    if (!index.read_ok || resource_index >= index.resource_count) {
        return result;
    }
    const BunResourceRecord& resource = index.resources[resource_index];
    result.read_ok = resource.data_offset != 0 &&
                     resource.tpk_metadata_offset != 0;
    result.texture_count = resource.tpk_texture_count;
    result.texture_index = texture_index;
    if (!result.read_ok || texture_index >= result.texture_count) {
        return result;
    }

    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(bun_path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        result.read_ok = false;
        return result;
    }

    std::uint8_t record[kTpkTextureRecordSize]{};
    const std::uint64_t record_offset =
        resource.tpk_metadata_offset +
        static_cast<std::uint64_t>(texture_index) * kTpkTextureRecordSize;
    const bool metadata_read =
        resource.tpk_metadata_size >=
            static_cast<std::uint32_t>((texture_index + 1u) *
                                       kTpkTextureRecordSize) &&
        read_exact_at(file, record_offset, record, sizeof(record));
    if (!metadata_read) {
        nfsmw::platform::close_file(file);
        return result;
    }

    result.metadata_ok = true;
    for (std::size_t i = 0; i < sizeof(result.name) - 1; ++i) {
        const std::uint8_t value = record[kTpkNameOffset + i];
        if (value == 0 || value < 0x20 || value > 0x7e) {
            break;
        }
        result.name[i] = static_cast<char>(value);
    }
    result.image_offset = read_u32_le(record + kTpkImageOffset);
    result.image_size = read_u32_le(record + kTpkImageSizeOffset);
    result.base_image_size = read_u32_le(record + kTpkBaseImageSizeOffset);
    result.width = read_u16_le(record + kTpkWidthOffset);
    result.height = read_u16_le(record + kTpkHeightOffset);
    result.compression = record[kTpkCompressionOffset];
    result.mipmap_levels = record[kTpkMipMapOffset];

    const std::uint64_t data_start = find_tpk_data_start(
        file, resource.data_offset, resource.size);
    const std::uint64_t data_padding = data_start - resource.data_offset;
    const std::uint64_t data_size = resource.size >= data_padding
                                         ? resource.size - data_padding
                                         : 0;
    if (pixels == nullptr || result.width == 0 || result.height == 0 ||
        data_size == 0) {
        nfsmw::platform::close_file(file);
        return result;
    }

    // TEXTURES.BIN stores its TPK payload as JDLZ after the alignment words.
    // Decode that payload once, then use the same texture metadata offsets as
    // the uncompressed GlobalB path.
    std::uint8_t data_prefix[16]{};
    const bool has_prefix = read_exact_at(
        file, data_start, data_prefix, sizeof(data_prefix));
    const bool is_jdlz = has_prefix && bytes_match(
        data_prefix, sizeof(data_prefix), 0, "JDLZ") &&
        data_prefix[4] == 0x02u && data_prefix[5] == 0x10u;
    if (is_jdlz) {
        const std::uint64_t compressed_size =
            static_cast<std::uint64_t>(resource.size) - data_padding;
        if (compressed_size > kCarTpkCompressedCapacity ||
            !read_exact_at(file, data_start, car_tpk_compressed,
                           static_cast<std::size_t>(compressed_size))) {
            nfsmw::platform::close_file(file);
            return result;
        }
        // The resource may contain alignment/trailing bytes after the JDLZ
        // stream. Use the compressed size from the JDLZ header as the exact
        // input range, just like the PC tools do.
        const std::uint32_t declared_compressed_size =
            read_u32_le(car_tpk_compressed + 12);
        if (declared_compressed_size < 16u ||
            declared_compressed_size > compressed_size) {
            nfsmw::platform::close_file(file);
            return result;
        }
        std::size_t expanded_size = 0;
        if (!decompress_jdlz_buffer(
                car_tpk_compressed, declared_compressed_size,
                car_tpk_expanded, kCarTpkExpandedCapacity, expanded_size) ||
            static_cast<std::uint64_t>(result.image_offset) +
                    result.image_size > expanded_size) {
            nfsmw::platform::close_file(file);
            return result;
        }
        const std::uint8_t* image = car_tpk_expanded + result.image_offset;
        const std::uint64_t pixel_count =
            static_cast<std::uint64_t>(result.width) * result.height;
        const std::uint64_t dxt1_size =
            static_cast<std::uint64_t>((result.width + 3u) / 4u) *
            ((result.height + 3u) / 4u) * 8u;
        if (result.compression == 0x24u) {
            result.texture_ok = decode_dxt3_memory(
                image, result.image_size, result.width, result.height,
                pixels, pixel_capacity);
        } else if (result.compression == 0x20u &&
                   pixel_count <= pixel_capacity &&
                   pixel_count * 4u <= result.image_size) {
            std::memcpy(pixels, image, static_cast<std::size_t>(pixel_count * 4u));
            result.texture_ok = true;
        } else if (result.image_size == dxt1_size) {
            result.texture_ok = decode_dxt1_memory(
                image, result.image_size, result.width, result.height,
                pixels, pixel_capacity);
        }
    } else if (static_cast<std::uint64_t>(result.image_offset) +
                   result.image_size > data_size) {
        // For an uncompressed TPK the image range is relative to the payload
        // after its alignment bytes. Reject malformed metadata before issuing
        // a Vita I/O read outside that payload.
        nfsmw::platform::close_file(file);
        return result;
    } else if (result.compression == 0x20u) {
        result.texture_ok = decode_raw_rgba(
            file, data_start + result.image_offset, result.image_size,
            result.width, result.height, pixels, pixel_capacity);
    } else if (result.compression == 0x24u) {
        result.texture_ok = decode_dxt3(
            file, data_start + result.image_offset,
            result.image_size, result.width, result.height, pixels,
            pixel_capacity);
    } else {
        const std::uint64_t dxt1_size =
            static_cast<std::uint64_t>((result.width + 3u) / 4u) *
            ((result.height + 3u) / 4u) * 8u;
        if (result.image_size == dxt1_size &&
            result.image_size <= kCarTpkCompressedCapacity &&
            read_exact_at(file, data_start + result.image_offset,
                          car_tpk_compressed, result.image_size)) {
            result.texture_ok = decode_dxt1_memory(
                car_tpk_compressed, result.image_size, result.width,
                result.height, pixels, pixel_capacity);
        }
    }
    nfsmw::platform::close_file(file);
    return result;
}

TpkTextureProbe AssetStore::read_global_texture_named(
    const char* bun_path, const char* texture_name, std::uint32_t* pixels,
    std::size_t pixel_capacity) {
    TpkTextureProbe result;
    if (bun_path == nullptr || texture_name == nullptr ||
        texture_name[0] == '\0') {
        return result;
    }
    const BunIndexSummary index = scan_bun_index(bun_path);
    if (!index.read_ok) {
        return result;
    }
    // A single metadata-only pass avoids rescanning a multi-resource BUN for
    // every candidate. The second call performs the bounded decode only after
    // the name matches.
    const nfsmw::platform::FileHandle file =
        nfsmw::platform::open_file(bun_path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return result;
    }
    std::uint8_t record[kTpkTextureRecordSize]{};
    std::uint32_t matched_resource = 0;
    std::uint32_t matched_texture = 0;
    bool matched = false;
    for (std::uint32_t resource_index = 0;
         resource_index < index.resource_count && !matched; ++resource_index) {
        const BunResourceRecord& resource = index.resources[resource_index];
        for (std::uint32_t texture_index = 0;
             texture_index < resource.tpk_texture_count; ++texture_index) {
            const std::uint64_t offset = resource.tpk_metadata_offset +
                static_cast<std::uint64_t>(texture_index) *
                    kTpkTextureRecordSize;
            if (resource.tpk_metadata_size <
                    (texture_index + 1u) * kTpkTextureRecordSize ||
                !read_exact_at(file, offset, record, sizeof(record))) {
                continue;
            }
            char name[25]{};
            for (std::size_t i = 0; i + 1 < sizeof(name); ++i) {
                const std::uint8_t value = record[kTpkNameOffset + i];
                if (value == 0 || value < 0x20u || value > 0x7eu) {
                    break;
                }
                name[i] = static_cast<char>(value);
            }
            if (equal_ascii_ignore_case(name, texture_name)) {
                matched_resource = resource_index;
                matched_texture = texture_index;
                matched = true;
                break;
            }
        }
    }
    nfsmw::platform::close_file(file);
    if (matched) {
        return read_global_texture(bun_path, matched_resource, matched_texture,
                                   pixels, pixel_capacity);
    }
    return result;
}

}
