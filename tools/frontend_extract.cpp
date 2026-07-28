#include "nfsmw/asset_formats.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

constexpr std::size_t kMaxInnerOutput = 64u * 1024u * 1024u;

void usage(const char* executable) {
    std::cout << "Usage: " << executable
              << " FRONTB.LZC NAME.fng OUTPUT.fng\n"
              << "Extracts one FNG from the nested JDLZ streams in FrontB.lzc.\n";
}

bool read_file(const std::string& filename,
               std::vector<std::uint8_t>& data) {
    std::ifstream input(filename, std::ios::binary);
    if (!input) {
        return false;
    }
    data.assign(std::istreambuf_iterator<char>(input),
                std::istreambuf_iterator<char>());
    return true;
}

bool write_file(const std::string& filename,
                const std::vector<std::uint8_t>& data) {
    std::ofstream output(filename, std::ios::binary);
    if (!output) {
        return false;
    }
    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(output);
}

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& data,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24u);
}

bool has_jdlz_magic(const std::vector<std::uint8_t>& data,
                    std::size_t offset) {
    return offset + 6 <= data.size() && data[offset] == 'J' &&
           data[offset + 1] == 'D' && data[offset + 2] == 'L' &&
           data[offset + 3] == 'Z' && data[offset + 4] == 0x02 &&
           data[offset + 5] == 0x10;
}

bool contains_text(const std::vector<std::uint8_t>& data,
                   const std::string& text) {
    if (text.empty() || text.size() > data.size()) {
        return false;
    }
    const auto match = std::search(
        data.begin(), data.end(), text.begin(), text.end(),
        [](std::uint8_t byte, char character) {
            return byte == static_cast<std::uint8_t>(character);
        });
    return match != data.end();
}

bool extract_fng(const std::vector<std::uint8_t>& outer,
                 const std::string& name,
                 std::vector<std::uint8_t>& fng,
                 std::size_t& jdlz_offset,
                 std::string& error) {
    for (std::size_t offset = 0; offset + 16 <= outer.size(); ++offset) {
        if (!has_jdlz_magic(outer, offset)) {
            continue;
        }

        const std::uint32_t output_size = read_u32_le(outer, offset + 8);
        const std::uint32_t compressed_size = read_u32_le(outer, offset + 12);
        if (output_size == 0 || output_size > kMaxInnerOutput ||
            compressed_size < 16 ||
            compressed_size > outer.size() - offset) {
            continue;
        }

        std::vector<std::uint8_t> compressed(
            outer.begin() + static_cast<std::ptrdiff_t>(offset),
            outer.begin() + static_cast<std::ptrdiff_t>(offset + compressed_size));
        std::vector<std::uint8_t> candidate;
        std::string decompress_error;
        if (!nfsmw::decompress_jdlz(compressed, candidate,
                                    decompress_error)) {
            continue;
        }
        if (!contains_text(candidate, name)) {
            continue;
        }

        fng = std::move(candidate);
        jdlz_offset = offset;
        return true;
    }

    error = "no nested JDLZ stream contains " + name;
    return false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    std::vector<std::uint8_t> compressed_frontend;
    if (!read_file(argv[1], compressed_frontend)) {
        std::cerr << "error: cannot read " << argv[1] << "\n";
        return 1;
    }

    std::vector<std::uint8_t> decompressed_frontend;
    std::string error;
    if (!nfsmw::decompress_jdlz(compressed_frontend,
                                decompressed_frontend, error)) {
        std::cerr << "error: FrontB.lzc: " << error << "\n";
        return 1;
    }

    std::vector<std::uint8_t> fng;
    std::size_t jdlz_offset = 0;
    if (!extract_fng(decompressed_frontend, argv[2], fng, jdlz_offset,
                     error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }
    if (fng.size() < 4 || fng[0] != 'F' || fng[1] != 'E' ||
        fng[2] != 'n') {
        std::cerr << "error: extracted data is not an FEng file\n";
        return 1;
    }
    if (!write_file(argv[3], fng)) {
        std::cerr << "error: cannot write " << argv[3] << "\n";
        return 1;
    }

    std::cout << "ok: " << argv[2] << "\n"
              << "outer_compressed_bytes: " << compressed_frontend.size()
              << "\n"
              << "outer_decompressed_bytes: " << decompressed_frontend.size()
              << "\n"
              << "inner_jdlz_offset: 0x" << std::hex << jdlz_offset
              << std::dec << "\n"
              << "fng_bytes: " << fng.size() << "\n"
              << "output: " << argv[3] << "\n";
    return 0;
}
