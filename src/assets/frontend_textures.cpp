#include "asset_store_internal.hpp"
namespace nfsmw::assets {

TpkTextureProbe AssetStore::read_frontend_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity) {
    TpkTextureProbe result;
    if (texture_name == nullptr || texture_name[0] == '\0') {
        return result;
    }

    if (!frontend_loaded && !load_frontend_package()) {
        return result;
    }
    const std::size_t expanded_size = frontend_expanded_size;

    // FrontB contains a bChunk BPACK with a 33310004 texture metadata child
    // and a 33320002 payload child. The metadata records are the same 0x7c
    // records used by GlobalMessageTextures.tpk.
    constexpr std::size_t kTextureRecordSize = 0x7c;
    constexpr std::size_t kTextureNameOffset = 0x0c;
    constexpr std::size_t kTextureImageOffset = 0x30;
    constexpr std::size_t kTextureImageSizeOffset = 0x38;
    constexpr std::size_t kTextureBaseImageSizeOffset = 0x40;
    constexpr std::size_t kTextureWidthOffset = 0x44;
    constexpr std::size_t kTextureHeightOffset = 0x46;
    constexpr std::size_t kTextureCompressionOffset = 0x4a;
    constexpr std::size_t kTextureMipmapOffset = 0x4e;

    const std::uint8_t* data = frontend_expanded;
    for (std::size_t root = 0; root + 8 <= expanded_size; root += 4) {
        if (read_u32_le(data + root) != kBpack) {
            continue;
        }
        const std::uint32_t root_size = read_u32_le(data + root + 4);
        const std::size_t root_payload = root + 8;
        if (root_size > expanded_size - root_payload) {
            continue;
        }
        const std::size_t root_end = root_payload + root_size;
        std::size_t manifest_payload = 0;
        std::size_t manifest_end = 0;
        std::size_t payload_payload = 0;
        std::size_t payload_end = 0;
        for (std::size_t child = root_payload; child + 8 <= root_end;
             child += 4) {
            const std::uint32_t id = read_u32_le(data + child);
            const std::uint32_t size = read_u32_le(data + child + 4);
            const std::size_t child_payload = child + 8;
            if (size > root_end - child_payload) {
                continue;
            }
            if (id == kManifest) {
                manifest_payload = child_payload;
                manifest_end = child_payload + size;
            } else if (id == kPayload) {
                payload_payload = child_payload;
                payload_end = child_payload + size;
            }
        }
        if (manifest_payload == 0 || payload_payload == 0) {
            continue;
        }

        std::size_t metadata_payload = 0;
        std::size_t metadata_end = 0;
        for (std::size_t child = manifest_payload;
             child + 8 <= manifest_end; child += 4) {
            const std::uint32_t id = read_u32_le(data + child);
            const std::uint32_t size = read_u32_le(data + child + 4);
            const std::size_t child_payload = child + 8;
            if (size > manifest_end - child_payload) {
                continue;
            }
            if (id == kTpkTextureInfo) {
                metadata_payload = child_payload;
                metadata_end = child_payload + size;
                break;
            }
        }
        if (metadata_payload == 0 || metadata_end - metadata_payload <
                                      kTextureRecordSize) {
            continue;
        }

        std::size_t data_payload = 0;
        std::size_t data_end = 0;
        for (std::size_t child = payload_payload; child + 8 <= payload_end;
             child += 4) {
            const std::uint32_t id = read_u32_le(data + child);
            const std::uint32_t size = read_u32_le(data + child + 4);
            const std::size_t child_payload = child + 8;
            if (size > payload_end - child_payload) {
                continue;
            }
            if (id == kPayloadData) {
                data_payload = child_payload;
                data_end = child_payload + size;
                break;
            }
        }
        if (data_payload == 0 || data_end <= data_payload) {
            continue;
        }

        const std::size_t texture_count =
            (metadata_end - metadata_payload) / kTextureRecordSize;
        for (std::size_t index = 0; index < texture_count; ++index) {
            const std::size_t record =
                metadata_payload + index * kTextureRecordSize;
            char name[25]{};
            for (std::size_t i = 0; i < sizeof(name) - 1; ++i) {
                const std::uint8_t value = data[record + kTextureNameOffset + i];
                if (value == 0 || value < 0x20u || value > 0x7eu) {
                    break;
                }
                name[i] = static_cast<char>(value);
            }
            if (!ascii_equal_ignore_case(name, texture_name)) {
                continue;
            }

            result.read_ok = true;
            result.metadata_ok = true;
            result.texture_count = static_cast<std::uint32_t>(texture_count);
            result.texture_index = static_cast<std::uint32_t>(index);
            std::memcpy(result.name, name, sizeof(result.name));
            result.image_offset = read_u32_le(
                data + record + kTextureImageOffset);
            result.image_size = read_u32_le(
                data + record + kTextureImageSizeOffset);
            result.base_image_size = read_u32_le(
                data + record + kTextureBaseImageSizeOffset);
            result.width = read_u16_le(data + record + kTextureWidthOffset);
            result.height = read_u16_le(data + record + kTextureHeightOffset);
            result.compression = data[record + kTextureCompressionOffset];
            result.mipmap_levels = data[record + kTextureMipmapOffset];

            std::size_t padding = 0;
            while (data_payload + padding + 1 < data_end &&
                   data[data_payload + padding] == 0x11u &&
                   data[data_payload + padding + 1] == 0x11u) {
                padding += 2;
            }
            const std::size_t image_begin = data_payload + padding +
                                             result.image_offset;
            if (image_begin < data_payload || image_begin > data_end ||
                result.image_size > data_end - image_begin) {
                return result;
            }
            const std::uint64_t block_count =
                static_cast<std::uint64_t>((result.width + 3u) / 4u) *
                ((result.height + 3u) / 4u);
            const std::uint64_t dxt1_size = block_count * 8u;
            const std::uint64_t rgba_size =
                static_cast<std::uint64_t>(result.width) * result.height * 4u;
            if (result.compression == 0x24u) {
                result.texture_ok = decode_dxt3_memory(
                    data + image_begin, result.image_size, result.width,
                    result.height, pixels, pixel_capacity);
            } else if (result.compression == 0x20u &&
                       rgba_size <= result.image_size) {
                result.texture_ok = result.width != 0u &&
                    result.height != 0u &&
                    rgba_size <=
                        static_cast<std::uint64_t>(pixel_capacity) * 4u;
                if (result.texture_ok) {
                    std::memcpy(
                        pixels, data + image_begin,
                        static_cast<std::size_t>(rgba_size));
                }
            } else if (result.image_size == dxt1_size) {
                // FrontB contains both DXT3 and DXT1 records. The previous
                // reader accepted only DXT3, which made original BasePoly,
                // BaseStripe and several FNG decorations appear missing.
                result.texture_ok = decode_dxt1_memory(
                    data + image_begin, result.image_size, result.width,
                    result.height, pixels, pixel_capacity);
            }
            return result;
        }
    }
    return result;
}

}
