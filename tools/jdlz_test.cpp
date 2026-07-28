#include "nfsmw/asset_formats.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage: " << executable << " INPUT.LZC [OUTPUT]\n"
              << "Validates and decompresses NFSMW JDLZ v2.\n";
}

bool read_file(const std::string& filename, std::vector<std::uint8_t>& data) {
    std::ifstream input(filename, std::ios::binary);
    if (!input) {
        return false;
    }
    data.assign(std::istreambuf_iterator<char>(input),
                std::istreambuf_iterator<char>());
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    std::vector<std::uint8_t> input;
    if (!read_file(argv[1], input)) {
        std::cerr << "error: cannot read " << argv[1] << "\n";
        return 1;
    }

    std::vector<std::uint8_t> output;
    std::string error;
    if (!nfsmw::decompress_jdlz(input, output, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    if (argc == 3) {
        std::ofstream destination(argv[2], std::ios::binary);
        if (!destination) {
            std::cerr << "error: cannot write " << argv[2] << "\n";
            return 1;
        }
        destination.write(reinterpret_cast<const char*>(output.data()),
                          static_cast<std::streamsize>(output.size()));
        if (!destination) {
            std::cerr << "error: write failed for " << argv[2] << "\n";
            return 1;
        }
    }

    std::cout << "ok: " << argv[1] << " -> " << output.size()
              << " decompressed bytes\n";
    return 0;
}

