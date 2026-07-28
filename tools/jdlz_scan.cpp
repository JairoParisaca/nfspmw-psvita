#include "nfsmw/asset_formats.hpp"

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

bool read_file(const std::string& filename, std::vector<std::uint8_t>& data) {
    std::ifstream input(filename, std::ios::binary);
    if (!input) {
        return false;
    }
    data.assign(std::istreambuf_iterator<char>(input),
                std::istreambuf_iterator<char>());
    return true;
}

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& data,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24u);
}

bool is_magic(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return offset + 6 <= data.size() && data[offset] == 'J' &&
           data[offset + 1] == 'D' && data[offset + 2] == 'L' &&
           data[offset + 3] == 'Z' && data[offset + 4] == 0x02u &&
           data[offset + 5] == 0x10u;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " FILE...\n";
        return 2;
    }

    bool all_ok = true;
    for (int argument = 1; argument < argc; ++argument) {
        std::vector<std::uint8_t> data;
        if (!read_file(argv[argument], data)) {
            std::cerr << "error: cannot read " << argv[argument] << "\n";
            all_ok = false;
            continue;
        }

        std::size_t found = 0;
        std::size_t valid = 0;
        std::size_t failed = 0;
        for (std::size_t offset = 0; offset + 16 <= data.size();) {
            if (!is_magic(data, offset)) {
                ++offset;
                continue;
            }
            ++found;
            const std::uint32_t compressed_size = read_u32_le(data, offset + 12);
            if (compressed_size < 16u ||
                compressed_size > data.size() - offset) {
                ++failed;
                ++offset;
                continue;
            }

            std::vector<std::uint8_t> compressed(
                data.begin() + static_cast<std::ptrdiff_t>(offset),
                data.begin() + static_cast<std::ptrdiff_t>(
                    offset + compressed_size));
            std::vector<std::uint8_t> expanded;
            std::string error;
            if (!nfsmw::decompress_jdlz(compressed, expanded, error)) {
                std::cerr << "fail: " << argv[argument] << " offset=0x"
                          << std::hex << offset << std::dec << ": " << error
                          << "\n";
                ++failed;
                ++offset;
                continue;
            }

            ++valid;
            std::cout << "ok: " << argv[argument] << " offset=0x" << std::hex
                      << offset << std::dec << " compressed="
                      << compressed_size << " expanded=" << expanded.size()
                      << "\n";
            // Skip the validated stream so a coincidental JDLZ signature in
            // compressed bytes is not counted as a second block.
            offset += compressed_size;
        }

        std::cout << argv[argument] << ": found=" << found
                  << " ok=" << valid << " failed=" << failed << "\n";
        all_ok = all_ok && failed == 0;
    }
    return all_ok ? 0 : 1;
}
