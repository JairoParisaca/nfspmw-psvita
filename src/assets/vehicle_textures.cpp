#include "asset_store_internal.hpp"
namespace nfsmw::assets {

TpkTextureProbe AssetStore::read_vehicle_texture(const char* path,
                                     const char* preferred_name,
                                     std::uint32_t* pixels,
                                     std::size_t pixel_capacity) {
    TpkTextureProbe result;
    if (path == nullptr || path[0] == '\0' || pixels == nullptr) {
        return result;
    }

    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return result;
    }
    const std::int64_t file_end = nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    if (file_end <= 0 || static_cast<std::uint64_t>(file_end) >
                              kCarTpkCompressedCapacity) {
        nfsmw::platform::close_file(file);
        return result;
    }
    const std::size_t file_size = static_cast<std::size_t>(file_end);
    if (!read_exact_at(file, 0, car_tpk_compressed, file_size)) {
        nfsmw::platform::close_file(file);
        return result;
    }

    struct VehicleTextureCandidate {
        bool valid = false;
        std::size_t compressed_offset = 0;
        std::size_t compressed_size = 0;
        TpkTextureProbe probe{};
    };
    VehicleTextureCandidate first{};
    VehicleTextureCandidate preferred{};
    std::uint32_t valid_count = 0;

    // A vehicle TEXTURES.BIN is a BPACK whose payload is a sequence of JDLZ
    // streams. Each stream expands to one image followed by its 0x7c-byte
    // TPK record (the record starts at expanded_size - 0x9c). It does not
    // contain the 33310004 metadata chunk used by GLOBALB.BUN, which is why
    // the old read_global_texture() path reported metadata=0 for the BMW.
    for (std::size_t offset = 0; offset + 16u <= file_size; ++offset) {
        if (!bytes_match(car_tpk_compressed, file_size, offset, "JDLZ") ||
            car_tpk_compressed[offset + 4u] != 0x02u ||
            car_tpk_compressed[offset + 5u] != 0x10u) {
            continue;
        }
        const std::uint32_t compressed_size = read_u32_le(
            car_tpk_compressed + offset + 12u);
        if (compressed_size < 16u || compressed_size > file_size - offset) {
            continue;
        }
        std::size_t expanded_size = 0;
        if (!decompress_jdlz_buffer(
                car_tpk_compressed + offset, compressed_size,
                car_tpk_expanded, kCarTpkExpandedCapacity, expanded_size) ||
            expanded_size < kStandaloneTpkRecordSize + 0x20u) {
            continue;
        }

        const std::size_t record_offset =
            expanded_size - kStandaloneTpkRecordSize - 0x20u;
        const std::uint8_t* record = car_tpk_expanded + record_offset;
        char name[25]{};
        for (std::size_t index = 0; index + 1u < sizeof(name); ++index) {
            const std::uint8_t value = record[kStandaloneTpkNameOffset + index];
            if (value == 0 || value < 0x20u || value > 0x7eu) {
                break;
            }
            name[index] = static_cast<char>(value);
        }
        if (name[0] == '\0') {
            continue;
        }

        VehicleTextureCandidate candidate;
        candidate.valid = true;
        candidate.compressed_offset = offset;
        candidate.compressed_size = compressed_size;
        candidate.probe.read_ok = true;
        candidate.probe.metadata_ok = true;
        candidate.probe.texture_count = valid_count + 1u;
        candidate.probe.texture_index = valid_count++;
        std::memcpy(candidate.probe.name, name, sizeof(candidate.probe.name));
        candidate.probe.image_offset = read_u32_le(
            record + kStandaloneTpkImageOffset);
        candidate.probe.image_size = read_u32_le(
            record + kStandaloneTpkImageSizeOffset);
        candidate.probe.base_image_size = read_u32_le(
            record + kStandaloneTpkImageSizeOffset + 0x08u);
        candidate.probe.width = read_u16_le(record + kStandaloneTpkWidthOffset);
        candidate.probe.height = read_u16_le(record + kStandaloneTpkHeightOffset);
        candidate.probe.compression = record[kTpkCompressionOffset];
        candidate.probe.mipmap_levels = record[kTpkMipMapOffset];

        const std::uint64_t block_count =
            static_cast<std::uint64_t>((candidate.probe.width + 3u) / 4u) *
            ((candidate.probe.height + 3u) / 4u);
        const std::uint64_t dxt1_size = block_count * 8u;
        const std::uint64_t dxt3_size = block_count * 16u;
        const bool valid_dimensions = candidate.probe.width != 0u &&
            candidate.probe.height != 0u && candidate.probe.width <= 2048u &&
            candidate.probe.height <= 2048u;
        const bool valid_image = candidate.probe.image_size != 0u &&
            candidate.probe.image_size <= record_offset &&
            (candidate.probe.image_size == dxt1_size ||
             candidate.probe.image_size == dxt3_size ||
             candidate.probe.image_size >=
                 static_cast<std::uint64_t>(candidate.probe.width) *
                     candidate.probe.height * 4u);
        if (!valid_dimensions || !valid_image) {
            continue;
        }
        if (!first.valid) {
            first = candidate;
        }
        if (preferred_name != nullptr &&
            ascii_contains_ignore_case(candidate.probe.name, preferred_name) &&
            !preferred.valid) {
            preferred = candidate;
        }
    }

    const VehicleTextureCandidate selected = preferred.valid ? preferred : first;
    if (!selected.valid || selected.compressed_offset + selected.compressed_size >
                               file_size) {
        nfsmw::platform::close_file(file);
        return result;
    }
    result = selected.probe;

    std::size_t expanded_size = 0;
    if (!decompress_jdlz_buffer(
            car_tpk_compressed + selected.compressed_offset,
            selected.compressed_size, car_tpk_expanded,
            kCarTpkExpandedCapacity, expanded_size)) {
        nfsmw::platform::close_file(file);
        return result;
    }
    const std::uint64_t block_count =
        static_cast<std::uint64_t>((result.width + 3u) / 4u) *
        ((result.height + 3u) / 4u);
    const std::uint64_t dxt1_size = block_count * 8u;
    const std::uint64_t dxt3_size = block_count * 16u;
    if (result.image_size > expanded_size ||
        static_cast<std::uint64_t>(result.width) * result.height >
            pixel_capacity) {
        nfsmw::platform::close_file(file);
        return result;
    }
    const bool use_dxt3 = result.compression == 0x24u ||
        result.image_size == dxt3_size;
    if (use_dxt3 && result.image_size >= dxt3_size) {
        result.texture_ok = decode_dxt3_memory(
            car_tpk_expanded, result.image_size, result.width, result.height,
            pixels, pixel_capacity);
    } else if (!use_dxt3 && result.image_size >= dxt1_size) {
        result.texture_ok = decode_dxt1_memory(
            car_tpk_expanded, result.image_size, result.width, result.height,
            pixels, pixel_capacity);
    }
    nfsmw::platform::close_file(file);
    return result;
}

}
