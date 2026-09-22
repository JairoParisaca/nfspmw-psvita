#include "asset_store_internal.hpp"
namespace nfsmw::assets {

std::uint32_t AssetStore::read_u32_le(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[3]) << 24u);
}

float AssetStore::read_f32_le(const std::uint8_t* bytes) {
    const std::uint32_t bits = read_u32_le(bytes);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool AssetStore::bytes_match(const std::uint8_t* data, std::size_t size,
                 std::size_t offset, const char* text) {
    const std::size_t length = std::strlen(text);
    if (offset > size || length > size - offset) {
        return false;
    }
    return std::memcmp(data + offset, text, length) == 0;
}

bool AssetStore::decompress_jdlz_buffer(const std::uint8_t* input,
                            std::size_t input_size,
                            std::uint8_t* output,
                            std::size_t output_capacity,
                            std::size_t& output_size) {
    output_size = 0;
    if (input == nullptr || output == nullptr || input_size < 16 ||
        !bytes_match(input, input_size, 0, "JDLZ") || input[4] != 0x02u ||
        input[5] != 0x10u) {
        return false;
    }
    const std::uint32_t declared_output = read_u32_le(input + 8);
    const std::uint32_t declared_input = read_u32_le(input + 12);
    if (declared_output == 0 || declared_output > output_capacity ||
        declared_input < 16 || declared_input > input_size) {
        return false;
    }

    std::size_t input_position = 16;
    std::size_t output_position = 0;
    int flags1 = 1;
    int flags2 = 1;
    while (input_position < declared_input &&
           output_position < declared_output) {
        if (flags1 == 1) {
            if (input_position >= declared_input) {
                return false;
            }
            flags1 = static_cast<int>(input[input_position++]) | 0x100;
        }
        if (flags2 == 1) {
            if (input_position >= declared_input) {
                return false;
            }
            flags2 = static_cast<int>(input[input_position++]) | 0x100;
        }

        if ((flags1 & 1) != 0) {
            if (input_position + 2 > declared_input) {
                return false;
            }
            const std::uint8_t first = input[input_position++];
            const std::uint8_t second = input[input_position++];
            std::size_t distance = 0;
            std::size_t length = 0;
            if ((flags2 & 1) != 0) {
                length = static_cast<std::size_t>(second) |
                         (static_cast<std::size_t>(first & 0xf0u) << 4u);
                length += 3;
                distance = static_cast<std::size_t>(first & 0x0fu) + 1;
            } else {
                distance = static_cast<std::size_t>(second) |
                           (static_cast<std::size_t>(first & 0xe0u) << 3u);
                distance += 17;
                length = static_cast<std::size_t>(first & 0x1fu) + 3;
            }
            if (distance == 0 || distance > output_position ||
                length > declared_output - output_position) {
                return false;
            }
            for (std::size_t i = 0; i < length; ++i) {
                output[output_position + i] =
                    output[output_position + i - distance];
            }
            output_position += length;
            flags2 >>= 1;
        } else {
            if (input_position >= declared_input) {
                return false;
            }
            output[output_position++] = input[input_position++];
        }
        flags1 >>= 1;
    }

    if (output_position != declared_output) {
        return false;
    }
    output_size = output_position;
    return true;
}

bool AssetStore::contains_bytes(const std::uint8_t* data, std::size_t size,
                    const char* text) {
    const std::size_t needle = std::strlen(text);
    if (needle == 0 || needle > size) {
        return false;
    }
    for (std::size_t offset = 0; offset + needle <= size; ++offset) {
        if (std::memcmp(data + offset, text, needle) == 0) {
            return true;
        }
    }
    return false;
}

std::uint16_t AssetStore::read_u16_le(const std::uint8_t* bytes) {
    return static_cast<std::uint16_t>(bytes[0]) |
           static_cast<std::uint16_t>(bytes[1] << 8u);
}

bool AssetStore::read_exact_at(nfsmw::platform::FileHandle file, std::uint64_t offset, std::uint8_t* bytes,
                   std::size_t count) {
    if (nfsmw::platform::seek_file(file, static_cast<std::int64_t>(offset), nfsmw::platform::SeekSet) !=
        static_cast<std::int64_t>(offset)) {
        return false;
    }
    std::size_t completed = 0;
    while (completed < count) {
        const int read =
            nfsmw::platform::read_file(file, bytes + completed,
                      static_cast<unsigned>(count - completed));
        if (read <= 0) {
            return false;
        }
        completed += static_cast<std::size_t>(read);
    }
    return true;
}

bool AssetStore::read_chunk_header(nfsmw::platform::FileHandle file, std::uint64_t file_size,
                       std::uint64_t offset, ChunkHeader& result) {
    if (offset > file_size || file_size - offset < kHeaderSize) {
        return false;
    }
    std::uint8_t bytes[kHeaderSize]{};
    if (!read_exact_at(file, offset, bytes, sizeof(bytes))) {
        return false;
    }
    result.offset = offset;
    result.id = read_u32_le(bytes);
    result.size = read_u32_le(bytes + 4);
    if (result.size > file_size - offset - kHeaderSize) {
        return false;
    }
    result.end = offset + kHeaderSize + result.size;
    return result.end > offset;
}

bool AssetStore::find_chunk_in_range(nfsmw::platform::FileHandle file, std::uint64_t file_size,
                         std::uint64_t begin, std::uint64_t end,
                         std::uint32_t wanted_id, ChunkHeader& result) {
    if (begin >= end || end > file_size) {
        return false;
    }
    std::uint8_t window[kScanWindow + kHeaderSize]{};
    std::uint64_t block_offset = begin & ~static_cast<std::uint64_t>(3u);
    while (block_offset < end) {
        const std::uint64_t remaining = end - block_offset;
        const std::size_t primary = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, kScanWindow));
        const std::size_t requested = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, primary + kHeaderSize));
        if (!read_exact_at(file, block_offset, window, requested)) {
            return false;
        }
        for (std::size_t local = 0;
             local + kHeaderSize <= requested && local < primary; local += 4u) {
            const std::uint64_t offset = block_offset + local;
            if (offset < begin || offset + kHeaderSize > end) {
                continue;
            }
            const std::uint32_t id = read_u32_le(window + local);
            if (id != wanted_id) {
                continue;
            }
            const std::uint32_t size = read_u32_le(window + local + 4u);
            if (size > end - offset - kHeaderSize) {
                continue;
            }
            result = ChunkHeader{offset, id, size,
                                 offset + kHeaderSize + size};
            return true;
        }
        block_offset += primary;
    }
    return false;
}

bool AssetStore::has_resource_path(const char* text, std::size_t length) {
    bool separator = false;
    bool extension = false;
    for (std::size_t i = 0; i < length; ++i) {
        separator = separator || text[i] == '\\' || text[i] == '/';
        extension = extension || text[i] == '.';
    }
    return separator && extension;
}

void AssetStore::choose_resource_name(nfsmw::platform::FileHandle file, const ChunkHeader& entry,
                          BunResourceRecord& resource) {
    if (entry.size == 0 || entry.size > 512) {
        return;
    }
    std::uint8_t bytes[512]{};
    if (!read_exact_at(file, entry.offset + kHeaderSize, bytes, entry.size)) {
        return;
    }

    char candidate[128]{};
    char fallback[128]{};
    std::size_t candidate_length = 0;
    const auto remember_fallback = [&]() {
        if (candidate_length < 4 || fallback[0] != '\0') {
            return;
        }
        // GLOBAL*.BUN uses a compact manifest whose first entry is often a
        // symbolic identifier such as DEFAULT rather than a path. Keep only
        // a single printable token as a bounded fallback; human-readable
        // vendor strings and prose are deliberately ignored at the first
        // whitespace boundary.
        bool token = true;
        for (std::size_t i = 0; i < candidate_length; ++i) {
            const char value = candidate[i];
            if (!((value >= '0' && value <= '9') ||
                  (value >= 'A' && value <= 'Z') ||
                  (value >= 'a' && value <= 'z') || value == '_' ||
                  value == '-' || value == '.')) {
                token = false;
                break;
            }
        }
        if (token) {
            std::memcpy(fallback, candidate, candidate_length);
            fallback[candidate_length] = '\0';
        }
    };
    for (std::size_t i = 0; i < entry.size; ++i) {
        const std::uint8_t byte = bytes[i];
        if (byte >= 0x20 && byte <= 0x7e &&
            candidate_length + 1 < sizeof(candidate)) {
            candidate[candidate_length++] = static_cast<char>(byte);
            continue;
        }
        if (candidate_length >= 4 &&
            has_resource_path(candidate, candidate_length)) {
            std::memcpy(resource.name, candidate, candidate_length);
            resource.name[candidate_length] = '\0';
            return;
        }
        remember_fallback();
        candidate_length = 0;
    }
    if (candidate_length >= 4 &&
        has_resource_path(candidate, candidate_length)) {
        std::memcpy(resource.name, candidate, candidate_length);
        resource.name[candidate_length] = '\0';
        return;
    }
    remember_fallback();
    if (fallback[0] != '\0') {
        std::strncpy(resource.name, fallback, sizeof(resource.name) - 1);
        resource.name[sizeof(resource.name) - 1] = '\0';
    }
}

void AssetStore::scan_bpack_children(nfsmw::platform::FileHandle file, const ChunkHeader& root,
                         BunIndexSummary& summary,
                         BunResourceRecord& resource) {
    std::uint8_t window[kScanWindow + kHeaderSize]{};
    std::uint64_t block_offset = root.offset + kHeaderSize;
    while (block_offset < root.end) {
        const std::uint64_t remaining = root.end - block_offset;
        const std::size_t primary = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, kScanWindow));
        const std::size_t requested = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, primary + kHeaderSize));
        if (!read_exact_at(file, block_offset, window, requested)) {
            return;
        }

        for (std::size_t local = 0; local + kHeaderSize <= requested &&
                                    local < primary; local += 4) {
            const std::uint64_t offset = block_offset + local;
            const std::uint32_t id = read_u32_le(window + local);
            const std::uint32_t size = read_u32_le(window + local + 4);
            if (offset > root.end || root.end - offset < kHeaderSize ||
                size > root.end - offset - kHeaderSize) {
                continue;
            }
            const ChunkHeader child{offset, id, size,
                                    offset + kHeaderSize + size};
            if (id == kManifest) {
                ++summary.manifest_count;
            } else if (id == kPayload) {
                ++summary.payload_count;
                if (resource.payload_chunk_offset == 0) {
                    resource.payload_chunk_offset = offset;
                }
            } else if (id == kManifestAsset && resource.name[0] == '\0') {
                choose_resource_name(file, child, resource);
            } else if (id == kPayloadData && resource.data_offset == 0) {
                resource.data_offset = offset + kHeaderSize;
                resource.size = size;
            } else if (id == kTpkTextureInfo &&
                       resource.tpk_metadata_offset == 0) {
                resource.tpk_metadata_offset = offset + kHeaderSize;
                resource.tpk_metadata_size = size;
                resource.tpk_texture_count =
                    static_cast<std::uint32_t>(size / kTpkTextureRecordSize);
            }
        }
        block_offset += primary;
    }
}

std::uint32_t AssetStore::display_rgba(std::uint8_t red, std::uint8_t green,
                           std::uint8_t blue, std::uint8_t alpha) {
    // SCE_DISPLAY_PIXELFORMAT_A8B8G8R8 is stored in memory as R,G,B,A.
    return static_cast<std::uint32_t>(red) |
           (static_cast<std::uint32_t>(green) << 8u) |
           (static_cast<std::uint32_t>(blue) << 16u) |
           (static_cast<std::uint32_t>(alpha) << 24u);
}

std::uint8_t AssetStore::expand_5_to_8(std::uint32_t value) {
    return static_cast<std::uint8_t>((value << 3u) | (value >> 2u));
}

std::uint8_t AssetStore::expand_6_to_8(std::uint32_t value) {
    return static_cast<std::uint8_t>((value << 2u) | (value >> 4u));
}

void AssetStore::decode_dxt3_color_block(const std::uint8_t* block, std::uint32_t* pixels,
                             std::uint32_t width, std::uint32_t height,
                             std::uint32_t block_x, std::uint32_t block_y) {
    const std::uint16_t color0 = read_u16_le(block + 8);
    const std::uint16_t color1 = read_u16_le(block + 10);
    const std::uint8_t r0 = expand_5_to_8((color0 >> 11u) & 0x1fu);
    const std::uint8_t g0 = expand_6_to_8((color0 >> 5u) & 0x3fu);
    const std::uint8_t b0 = expand_5_to_8(color0 & 0x1fu);
    const std::uint8_t r1 = expand_5_to_8((color1 >> 11u) & 0x1fu);
    const std::uint8_t g1 = expand_6_to_8((color1 >> 5u) & 0x3fu);
    const std::uint8_t b1 = expand_5_to_8(color1 & 0x1fu);

    const std::uint8_t red[4] = {
        r0,
        r1,
        static_cast<std::uint8_t>((2u * r0 + r1) / 3u),
        static_cast<std::uint8_t>((r0 + 2u * r1) / 3u),
    };
    const std::uint8_t green[4] = {
        g0,
        g1,
        static_cast<std::uint8_t>((2u * g0 + g1) / 3u),
        static_cast<std::uint8_t>((g0 + 2u * g1) / 3u),
    };
    const std::uint8_t blue[4] = {
        b0,
        b1,
        static_cast<std::uint8_t>((2u * b0 + b1) / 3u),
        static_cast<std::uint8_t>((b0 + 2u * b1) / 3u),
    };
    const std::uint32_t indices = read_u32_le(block + 12);

    for (std::uint32_t y = 0; y < 4; ++y) {
        const std::uint16_t alpha_row = read_u16_le(block + y * 2u);
        for (std::uint32_t x = 0; x < 4; ++x) {
            const std::uint32_t output_x = block_x + x;
            const std::uint32_t output_y = block_y + y;
            if (output_x >= width || output_y >= height) {
                continue;
            }
            const std::uint32_t color_index =
                (indices >> (2u * (4u * y + x))) & 0x3u;
            const std::uint8_t alpha = static_cast<std::uint8_t>(
                ((alpha_row >> (4u * x)) & 0xfu) * 17u);
            pixels[output_y * width + output_x] = display_rgba(
                red[color_index], green[color_index], blue[color_index], alpha);
        }
    }
}

bool AssetStore::decode_dxt3(nfsmw::platform::FileHandle file, std::uint64_t image_offset,
                 std::uint32_t image_size, std::uint32_t width,
                 std::uint32_t height, std::uint32_t* pixels,
                 std::size_t pixel_capacity) {
    if (pixels == nullptr || width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > pixel_capacity) {
        return false;
    }
    const std::uint32_t blocks_w = (width + 3u) / 4u;
    const std::uint32_t blocks_h = (height + 3u) / 4u;
    const std::uint64_t required =
        static_cast<std::uint64_t>(blocks_w) * blocks_h * 16u;
    if (required > image_size) {
        return false;
    }

    for (std::uint32_t block_y = 0; block_y < blocks_h; ++block_y) {
        for (std::uint32_t block_x = 0; block_x < blocks_w; ++block_x) {
            const std::uint64_t block_index =
                static_cast<std::uint64_t>(block_y) * blocks_w + block_x;
            std::uint8_t block[16]{};
            if (!read_exact_at(file, image_offset + block_index * 16u,
                               block, sizeof(block))) {
                return false;
            }
            decode_dxt3_color_block(block, pixels, width, height,
                                    block_x * 4u, block_y * 4u);
        }
    }
    return true;
}

bool AssetStore::decode_dxt3_memory(const std::uint8_t* image, std::size_t image_size,
                        std::uint32_t width, std::uint32_t height,
                        std::uint32_t* pixels, std::size_t pixel_capacity) {
    if (image == nullptr || pixels == nullptr || width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > pixel_capacity) {
        return false;
    }
    const std::uint32_t blocks_w = (width + 3u) / 4u;
    const std::uint32_t blocks_h = (height + 3u) / 4u;
    const std::uint64_t required =
        static_cast<std::uint64_t>(blocks_w) * blocks_h * 16u;
    if (required > image_size) {
        return false;
    }
    for (std::uint32_t block_y = 0; block_y < blocks_h; ++block_y) {
        for (std::uint32_t block_x = 0; block_x < blocks_w; ++block_x) {
            const std::uint64_t block_index =
                static_cast<std::uint64_t>(block_y) * blocks_w + block_x;
            decode_dxt3_color_block(
                image + block_index * 16u, pixels, width, height,
                block_x * 4u, block_y * 4u);
        }
    }
    return true;
}

void AssetStore::decode_dxt1_color_block(const std::uint8_t* block, std::uint32_t* pixels,
                             std::uint32_t width, std::uint32_t height,
                             std::uint32_t block_x, std::uint32_t block_y) {
    const std::uint16_t color0 = read_u16_le(block);
    const std::uint16_t color1 = read_u16_le(block + 2u);
    const std::uint8_t r0 = expand_5_to_8((color0 >> 11u) & 0x1fu);
    const std::uint8_t g0 = expand_6_to_8((color0 >> 5u) & 0x3fu);
    const std::uint8_t b0 = expand_5_to_8(color0 & 0x1fu);
    const std::uint8_t r1 = expand_5_to_8((color1 >> 11u) & 0x1fu);
    const std::uint8_t g1 = expand_6_to_8((color1 >> 5u) & 0x3fu);
    const std::uint8_t b1 = expand_5_to_8(color1 & 0x1fu);
    const std::uint32_t indices = read_u32_le(block + 4u);

    const std::uint8_t red[4] = {
        r0, r1,
        static_cast<std::uint8_t>((2u * r0 + r1) / 3u),
        static_cast<std::uint8_t>((r0 + 2u * r1) / 3u),
    };
    const std::uint8_t green[4] = {
        g0, g1,
        static_cast<std::uint8_t>((2u * g0 + g1) / 3u),
        static_cast<std::uint8_t>((g0 + 2u * g1) / 3u),
    };
    const std::uint8_t blue[4] = {
        b0, b1,
        static_cast<std::uint8_t>((2u * b0 + b1) / 3u),
        static_cast<std::uint8_t>((b0 + 2u * b1) / 3u),
    };

    for (std::uint32_t y = 0; y < 4u; ++y) {
        for (std::uint32_t x = 0; x < 4u; ++x) {
            const std::uint32_t output_x = block_x + x;
            const std::uint32_t output_y = block_y + y;
            if (output_x >= width || output_y >= height) {
                continue;
            }
            const std::uint32_t index =
                (indices >> (2u * (4u * y + x))) & 0x3u;
            pixels[output_y * width + output_x] = display_rgba(
                red[index], green[index], blue[index], 255u);
        }
    }
}

bool AssetStore::decode_dxt1_memory(const std::uint8_t* image, std::size_t image_size,
                        std::uint32_t width, std::uint32_t height,
                        std::uint32_t* pixels, std::size_t pixel_capacity) {
    if (image == nullptr || pixels == nullptr || width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > pixel_capacity) {
        return false;
    }
    const std::uint32_t blocks_w = (width + 3u) / 4u;
    const std::uint32_t blocks_h = (height + 3u) / 4u;
    const std::uint64_t required =
        static_cast<std::uint64_t>(blocks_w) * blocks_h * 8u;
    if (required > image_size) {
        return false;
    }
    for (std::uint32_t block_y = 0; block_y < blocks_h; ++block_y) {
        for (std::uint32_t block_x = 0; block_x < blocks_w; ++block_x) {
            const std::size_t block_index =
                (static_cast<std::size_t>(block_y) * blocks_w + block_x) * 8u;
            decode_dxt1_color_block(image + block_index, pixels, width, height,
                                    block_x * 4u, block_y * 4u);
        }
    }
    return true;
}

std::uint64_t AssetStore::find_tpk_data_start(nfsmw::platform::FileHandle file, std::uint64_t data_offset,
                                  std::uint32_t data_size) {
    constexpr std::size_t kPrefixCapacity = 0x400;
    const std::size_t requested = std::min<std::size_t>(
        kPrefixCapacity, static_cast<std::size_t>(data_size));
    if (requested == 0) {
        return data_offset;
    }
    std::uint8_t prefix[kPrefixCapacity]{};
    if (!read_exact_at(file, data_offset, prefix, requested)) {
        return data_offset;
    }

    // TPK data children begin with repeated 0x1111 alignment words. The
    // texture placements in the metadata are relative to the first byte
    // after this padding, not to the BUN's 33320002 payload header.
    std::size_t padding = 0;
    while (padding + 1 < requested && prefix[padding] == 0x11u &&
           prefix[padding + 1] == 0x11u) {
        padding += 2;
    }
    return data_offset + padding;
}

bool AssetStore::decode_raw_rgba(nfsmw::platform::FileHandle file, std::uint64_t image_offset,
                     std::uint32_t image_size, std::uint32_t width,
                     std::uint32_t height, std::uint32_t* pixels,
                     std::size_t pixel_capacity) {
    const std::uint64_t pixel_count =
        static_cast<std::uint64_t>(width) * height;
    if (pixels == nullptr || width == 0 || height == 0 ||
        pixel_count > pixel_capacity || pixel_count * 4u > image_size) {
        return false;
    }

    // GlobalA contains a 2048px-wide RGBA logo (8192 bytes per row). The
    // previous 2 KiB scratch silently rejected that valid texture even
    // though the caller's pixel capacity was sufficient. Keep the row
    // buffer bounded while covering the largest original frontend assets.
    std::uint8_t row[16u * 1024u]{};
    const std::size_t row_bytes = static_cast<std::size_t>(width) * 4u;
    if (row_bytes > sizeof(row)) {
        return false;
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        if (!read_exact_at(file, image_offset +
                                      static_cast<std::uint64_t>(y) * row_bytes,
                           row, row_bytes)) {
            return false;
        }
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t source = static_cast<std::size_t>(x) * 4u;
            pixels[y * width + x] = display_rgba(
                row[source], row[source + 1], row[source + 2],
                row[source + 3]);
        }
    }
    return true;
}

std::uint32_t AssetStore::fnv1a(const std::uint8_t* bytes, std::size_t count) {
    std::uint32_t hash = 2166136261u;
    for (std::size_t i = 0; i < count; ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

bool AssetStore::is_safe_relative_path(const char* path) {
    if (path == nullptr || path[0] == '\0' || path[0] == '/' ||
        path[0] == '\\' || std::strstr(path, "..") != nullptr ||
        std::strchr(path, ':') != nullptr) {
        return false;
    }
    return true;
}

bool AssetStore::make_data_path(const char* root, const char* relative_path,
                    char* output, std::size_t output_capacity) {
    const std::size_t root_length = std::strlen(root);
    const std::size_t relative_length = std::strlen(relative_path);
    if (root_length + relative_length + 1 > output_capacity) {
        return false;
    }

    std::memcpy(output, root, root_length);
    for (std::size_t i = 0; i < relative_length; ++i) {
        const char value = relative_path[i];
        output[root_length + i] = value == '\\' ? '/' : value;
    }
    output[root_length + relative_length] = '\0';
    return true;
}

bool AssetStore::data_file_exists(const char* path) {
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    nfsmw::platform::close_file(file);
    return true;
}

bool AssetStore::contains_ascii(nfsmw::platform::FileHandle file, std::uint64_t file_size,
                    const char* resource_name) {
    if (resource_name == nullptr) {
        return false;
    }
    const std::size_t needle_size = std::strlen(resource_name);
    if (needle_size == 0 || needle_size >= kAsciiNeedleCapacity) {
        return false;
    }

    std::uint8_t window[kAsciiScanWindow + kAsciiNeedleCapacity]{};
    std::size_t carry = 0;
    std::uint64_t offset = 0;
    while (offset < file_size) {
        const std::size_t requested = static_cast<std::size_t>(std::min<
            std::uint64_t>(kAsciiScanWindow, file_size - offset));
        if (!read_exact_at(file, offset, window + carry, requested)) {
            return false;
        }

        const std::size_t available = carry + requested;
        for (std::size_t i = 0; i + needle_size <= available; ++i) {
            if (std::memcmp(window + i, resource_name, needle_size) == 0) {
                return true;
            }
        }

        const std::size_t next_carry = std::min<std::size_t>(
            needle_size - 1, available);
        if (next_carry > 0) {
            std::memmove(window, window + available - next_carry,
                         next_carry);
        }
        carry = next_carry;
        offset += requested;
    }
    return false;
}

bool AssetStore::resolve_data_path(const char* relative_path, char* resolved_path,
                       std::size_t resolved_capacity) {
    if (resolved_path == nullptr || resolved_capacity == 0 ||
        !is_safe_relative_path(relative_path)) {
        return false;
    }
    resolved_path[0] = '\0';

#if !defined(__vita__)
    // Host probes and the Vita packaging step can use the user's original
    // installation directly. The environment override keeps commercial data
    // outside the repository and leaves the ux0/app0 lookup unchanged on Vita.
    const char* host_root = std::getenv("NFSMW_GAME_ROOT");
    if (host_root != nullptr && host_root[0] != '\0') {
        char host_root_with_separator[512]{};
        const int length = std::snprintf(host_root_with_separator,
                                         sizeof(host_root_with_separator),
                                         "%s/", host_root);
        char candidate[512]{};
        if (length > 0 && static_cast<std::size_t>(length) <
                              sizeof(host_root_with_separator) &&
            make_data_path(host_root_with_separator, relative_path,
                           candidate, sizeof(candidate)) &&
            data_file_exists(candidate)) {
            const std::size_t candidate_length = std::strlen(candidate);
            if (candidate_length + 1u > resolved_capacity) {
                return false;
            }
            std::memcpy(resolved_path, candidate, candidate_length + 1u);
            return true;
        }
    }
#endif

    char candidate[256]{};
    const char* roots[] = {kExternalDataRoot, kAppDataRoot};
    for (const char* root : roots) {
        if (!make_data_path(root, relative_path, candidate,
                            sizeof(candidate)) ||
            !data_file_exists(candidate)) {
            continue;
        }
        const std::size_t length = std::strlen(candidate);
        if (length + 1 > resolved_capacity) {
            return false;
        }
        std::memcpy(resolved_path, candidate, length + 1);
        return true;
    }
    return false;
}

bool AssetStore::contains_ascii_resource(const char* path, const char* resource_name) {
    if (path == nullptr || resource_name == nullptr) {
        return false;
    }
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    const std::int64_t end = nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    const bool found = end >= 0 && contains_ascii(
        file, static_cast<std::uint64_t>(end), resource_name);
    nfsmw::platform::close_file(file);
    return found;
}

ReadProbe AssetStore::read_prefix(const char* path, std::uint8_t* buffer,
                      std::size_t capacity) {
    ReadProbe result;
    if (path == nullptr || buffer == nullptr || capacity == 0) {
        return result;
    }

    const std::size_t requested =
        std::min<std::size_t>(capacity, static_cast<std::size_t>(0x1000));
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return result;
    }
    result.opened = true;

    const int read =
        nfsmw::platform::read_file(file, buffer, static_cast<unsigned>(requested));
    nfsmw::platform::close_file(file);
    if (read < 0) {
        return result;
    }

    result.read_ok = true;
    result.bytes_read = static_cast<std::size_t>(read);
    result.checksum = fnv1a(buffer, result.bytes_read);
    return result;
}

BunIndexSummary AssetStore::scan_bun_index(const char* path) {
    BunIndexSummary summary;
    if (path == nullptr) {
        return summary;
    }

    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return summary;
    }
    const std::int64_t end = nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    if (end < static_cast<std::int64_t>(kHeaderSize)) {
        nfsmw::platform::close_file(file);
        return summary;
    }
    summary.file_size = static_cast<std::uint64_t>(end);

    std::uint64_t offset = 0;
    while (offset + kHeaderSize <= summary.file_size) {
        ChunkHeader chunk;
        if (!read_chunk_header(file, summary.file_size, offset, chunk)) {
            nfsmw::platform::close_file(file);
            return summary;
        }
        ++summary.top_level_chunks;
        if (chunk.id == kBpack) {
            ++summary.bpack_count;
            if (summary.resource_count < kMaxBunResources) {
                BunResourceRecord resource;
                resource.root_offset = chunk.offset;
                scan_bpack_children(file, chunk, summary, resource);
                if (resource.name[0] != '\0' && resource.data_offset != 0) {
                    summary.resources[summary.resource_count++] = resource;
                }
            }
        }
        offset = chunk.end;
    }

    summary.read_ok = offset == summary.file_size;
    nfsmw::platform::close_file(file);
    return summary;
}

}
