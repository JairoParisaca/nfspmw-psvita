#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

namespace {

std::uint32_t read_u32_le(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[3]) << 24u);
}

bool read_exact(std::ifstream& file, std::uint8_t* bytes, std::size_t size) {
    file.read(reinterpret_cast<char*>(bytes), static_cast<std::streamsize>(size));
    return file.good() || file.gcount() == static_cast<std::streamsize>(size);
}

std::string fourcc(const std::uint8_t* bytes) {
    return std::string(reinterpret_cast<const char*>(bytes), 4);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: nfsmw_vp6_probe movie.vp6\n";
        return 2;
    }
    std::ifstream file(argv[1], std::ios::binary);
    if (!file) {
        std::cerr << "cannot_open\n";
        return 1;
    }
    std::uint8_t header[24]{};
    if (!read_exact(file, header, sizeof(header)) || fourcc(header) != "MVhd") {
        std::cerr << "invalid_MVhd\n";
        return 1;
    }
    const std::uint32_t chunk_size = read_u32_le(header + 4);
    const std::uint16_t width = static_cast<std::uint16_t>(header[12] |
        (static_cast<std::uint16_t>(header[13]) << 8u));
    const std::uint16_t height = static_cast<std::uint16_t>(header[14] |
        (static_cast<std::uint16_t>(header[15]) << 8u));
    const std::uint32_t frame_count = read_u32_le(header + 16);
    const std::uint32_t largest_frame = read_u32_le(header + 20);
    std::cout << "container: EA VP6\n"
              << "mvhd_chunk_bytes: " << chunk_size << "\n"
              << "width: " << width << "\n"
              << "height: " << height << "\n"
              << "frame_count: " << frame_count << "\n"
              << "largest_frame_bytes: " << largest_frame << "\n";

    file.seekg(0, std::ios::end);
    const std::uint64_t file_size = static_cast<std::uint64_t>(file.tellg());
    std::uint64_t offset = chunk_size;
    std::uint32_t keyframes = 0;
    std::uint32_t delta_frames = 0;
    std::uint32_t other_chunks = 0;
    while (offset + 8 <= file_size) {
        file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        std::uint8_t chunk[8]{};
        if (!read_exact(file, chunk, sizeof(chunk))) {
            break;
        }
        const std::uint32_t size = read_u32_le(chunk + 4);
        if (size < 8 || offset + size > file_size) {
            break;
        }
        const std::string type = fourcc(chunk);
        if (type == "MV0K") {
            ++keyframes;
        } else if (type == "MV0F") {
            ++delta_frames;
        } else {
            ++other_chunks;
        }
        offset += size;
    }
    std::cout << "keyframe_chunks: " << keyframes << "\n"
              << "delta_chunks: " << delta_frames << "\n"
              << "other_chunks: " << other_chunks << "\n"
              << "parsed_bytes: " << offset << "\n"
              << "file_bytes: " << file_size << "\n";
    return keyframes != 0 && delta_frames != 0 ? 0 : 1;
}
