#include "nfsmw/texture_formats.hpp"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

void write_u16(std::vector<std::uint8_t>& bytes,
               std::size_t offset,
               std::uint16_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value);
    bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8u);
}

void write_u32(std::vector<std::uint8_t>& bytes,
               std::size_t offset,
               std::uint32_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value);
    bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8u);
    bytes[offset + 2] = static_cast<std::uint8_t>(value >> 16u);
    bytes[offset + 3] = static_cast<std::uint8_t>(value >> 24u);
}

} // namespace

int main() {
    constexpr std::size_t kMetadataSize = 156;
    constexpr std::size_t kPixelBytes = 8192;
    std::vector<std::uint8_t> raww(16 + kMetadataSize + kPixelBytes, 0);
    write_u32(raww, 0, 0x57574152u); // RAWW
    write_u32(raww, 4, 0x1001u);
    write_u32(raww, 8, static_cast<std::uint32_t>(kMetadataSize + kPixelBytes));
    write_u32(raww, 12, static_cast<std::uint32_t>(raww.size()));

    auto* metadata = raww.data() + 16;
    std::memcpy(metadata + 12, "TEST_TEXTURE", 12);
    write_u16(raww, 16 + 68, 128);
    write_u16(raww, 16 + 70, 128);
    write_u32(raww, 16 + 144, 0x31545844u); // DXT1

    nfsmw::RawwHeader header;
    std::vector<std::uint8_t> payload;
    std::string error;
    if (!nfsmw::decompress_raww(raww, header, payload, error)) {
        std::cerr << "error: " << error << '\n';
        return 1;
    }
    nfsmw::DxtTextureMetadata texture;
    if (!nfsmw::parse_dxt_metadata(payload, texture, error)) {
        std::cerr << "error: " << error << '\n';
        return 1;
    }
    if (texture.name != "TEST_TEXTURE" || texture.dimension_a != 128 ||
        texture.dimension_b != 128 || texture.texture_format != 0x31545844u ||
        nfsmw::dxt_expected_data_bytes(texture) != kPixelBytes) {
        std::cerr << "error: synthetic RAWW/DXT metadata assertion failed\n";
        return 1;
    }
    std::cout << "raww_dxt_metadata: ok\n";
    return 0;
}
