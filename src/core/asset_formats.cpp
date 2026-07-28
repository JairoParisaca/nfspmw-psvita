#include "nfsmw/asset_formats.hpp"

#include <array>
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace nfsmw {
namespace {

constexpr std::uint32_t kBpack = 0xB3300000u;
constexpr std::uint32_t kBchunkManifest = 0xB3310000u;
constexpr std::uint32_t kBchunkPayload = 0xB3320000u;

std::uint32_t read_u32_le(const std::array<unsigned char, 32>& bytes,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24u);
}

bool has_magic(const std::array<unsigned char, 32>& bytes,
               const char (&magic)[5]) {
    return bytes[0] == static_cast<unsigned char>(magic[0]) &&
           bytes[1] == static_cast<unsigned char>(magic[1]) &&
           bytes[2] == static_cast<unsigned char>(magic[2]) &&
           bytes[3] == static_cast<unsigned char>(magic[3]);
}

std::string hex_u32(std::uint32_t value) {
    std::ostringstream stream;
    stream << "0x" << std::hex << std::uppercase << std::setw(8)
           << std::setfill('0') << value;
    return stream.str();
}

} // namespace

ProbeResult probe_file(const std::filesystem::path& path) {
    ProbeResult result;
    std::error_code error;
    result.file_size = std::filesystem::file_size(path, error);
    if (error) {
        result.detail = "cannot stat file: " + error.message();
        return result;
    }

    std::array<unsigned char, 32> header{};
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        result.detail = "cannot open file";
        return result;
    }
    stream.read(reinterpret_cast<char*>(header.data()),
                static_cast<std::streamsize>(header.size()));
    const auto bytes_read = stream.gcount();
    if (bytes_read < 4) {
        result.detail = "file is shorter than a format signature";
        return result;
    }

    if (has_magic(header, "VPAK")) {
        result.kind = FormatKind::Vpak;
        result.version = read_u32_le(header, 4);
        result.header_is_consistent = result.file_size >= 0x20;
        result.detail = "EA VPAK database, version " +
                        std::to_string(result.version);
        return result;
    }

    if (has_magic(header, "JDLZ")) {
        result.kind = FormatKind::Jdlz;
        result.version = header[4];
        result.declared_size = read_u32_le(header, 8);
        result.declared_compressed_size = read_u32_le(header, 12);
        // NFSMW's compressed-size field includes the 0x10-byte header.
        result.header_is_consistent = result.version == 2 &&
                                      result.declared_size > 0 &&
                                      result.declared_compressed_size >= 0x10 &&
                                      result.declared_compressed_size <= result.file_size;
        result.detail = "EA JDLZ v" + std::to_string(result.version) +
                        ", expands to " + std::to_string(result.declared_size) +
                        " bytes";
        return result;
    }

    if (bytes_read >= 8) {
        result.chunk_id = read_u32_le(header, 0);
        result.chunk_size = read_u32_le(header, 4);
        if (result.chunk_id == kBpack || result.chunk_id == kBchunkManifest ||
            result.chunk_id == kBchunkPayload) {
            result.kind = result.chunk_id == kBpack ? FormatKind::Bpack
                                                    : FormatKind::Bchunk;
            result.header_is_consistent = result.chunk_size <= result.file_size - 8;
            result.detail = "EA bChunk " + hex_u32(result.chunk_id) +
                            ", first chunk " + std::to_string(result.chunk_size) +
                            " bytes";
            return result;
        }
    }

    result.detail = "no known NFSMW resource signature";
    return result;
}

const char* format_kind_name(FormatKind kind) {
    switch (kind) {
    case FormatKind::Vpak:
        return "VPAK";
    case FormatKind::Jdlz:
        return "JDLZ";
    case FormatKind::Bpack:
        return "BPACK";
    case FormatKind::Bchunk:
        return "BCHUNK";
    case FormatKind::Unknown:
        return "UNKNOWN";
    }
    return "UNKNOWN";
}

std::string lowercase_extension(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    for (char& character : extension) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return extension.empty() ? "[none]" : extension;
}

ResourceKind classify_resource(const std::string& name) {
    std::string normalized;
    normalized.reserve(name.size());
    for (char character : name) {
        if (character == '/') {
            character = '\\';
        }
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
        normalized.push_back(character);
    }

    if (normalized.size() >= 4 &&
        normalized.compare(normalized.size() - 4, 4, ".tpk") == 0) {
        return ResourceKind::TexturePack;
    }
    if (normalized.find("\\geometry.bin") != std::string::npos ||
        normalized == "geometry.bin") {
        return ResourceKind::Geometry;
    }
    if (normalized.find("\\textures.bin") != std::string::npos ||
        normalized == "textures.bin") {
        return ResourceKind::TextureDatabase;
    }
    if (normalized.find("vinyl") != std::string::npos) {
        return ResourceKind::VinylData;
    }
    if (normalized.size() >= 4 &&
        normalized.compare(normalized.size() - 4, 4, ".bin") == 0) {
        return ResourceKind::Binary;
    }
    return ResourceKind::Unknown;
}

const char* resource_kind_name(ResourceKind kind) {
    switch (kind) {
    case ResourceKind::Unknown:
        return "UNKNOWN";
    case ResourceKind::TexturePack:
        return "TPK_TEXTURES";
    case ResourceKind::Geometry:
        return "GEOMETRY";
    case ResourceKind::TextureDatabase:
        return "TEXTURE_DATABASE";
    case ResourceKind::VinylData:
        return "VINYL_DATA";
    case ResourceKind::Binary:
        return "BINARY";
    }
    return "UNKNOWN";
}

} // namespace nfsmw
