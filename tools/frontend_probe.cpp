#include "nfsmw/asset_formats.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage: " << executable
              << " FRONTB.LZC [DECOMPRESSED.BIN]\n"
              << "Decompresses FrontB.lzc and lists embedded FNG names.\n";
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

bool is_printable(std::uint8_t value) {
    return value >= 0x20u && value <= 0x7eu;
}

bool ends_with_fng(const std::string& value) {
    if (value.size() < 4) {
        return false;
    }
    const std::size_t start = value.size() - 4;
    const auto lower = [](char value) {
        return value >= 'A' && value <= 'Z'
                   ? static_cast<char>(value - 'A' + 'a')
                   : value;
    };
    return value[start] == '.' && lower(value[start + 1]) == 'f' &&
           lower(value[start + 2]) == 'n' && lower(value[start + 3]) == 'g';
}

std::set<std::string> find_fng_names(const std::vector<std::uint8_t>& data) {
    std::set<std::string> names;
    std::string candidate;
    for (std::size_t offset = 0; offset < data.size(); ++offset) {
        if (is_printable(data[offset]) && candidate.size() < 128) {
            candidate.push_back(static_cast<char>(data[offset]));
            continue;
        }
        if (ends_with_fng(candidate)) {
            names.insert(candidate);
        }
        candidate.clear();
    }
    if (ends_with_fng(candidate)) {
        names.insert(candidate);
    }
    return names;
}

struct FngHit {
    std::size_t suffix_offset = 0;
    std::string token;
    std::string reconstructed_name;
    std::string context;
};

struct FengRoot {
    std::size_t offset = 0;
    std::size_t end = 0;
};

constexpr std::uint32_t kFengRootId = 0x80134000u;

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& data,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24u);
}

std::vector<FengRoot> find_feng_roots(
    const std::vector<std::uint8_t>& data) {
    std::vector<FengRoot> roots;
    for (std::size_t offset = 0; offset + 8 <= data.size(); offset += 4) {
        if (read_u32_le(data, offset) != kFengRootId) {
            continue;
        }
        const std::uint64_t payload_size = read_u32_le(data, offset + 4);
        const std::uint64_t end = static_cast<std::uint64_t>(offset) + 8u +
                                  payload_size;
        if (payload_size == 0 || end > data.size()) {
            continue;
        }
        roots.push_back({offset, static_cast<std::size_t>(end)});
    }
    return roots;
}

const FengRoot* find_containing_root(const std::vector<FengRoot>& roots,
                                     std::size_t offset) {
    const FengRoot* best = nullptr;
    for (const FengRoot& root : roots) {
        if (root.offset <= offset && offset < root.end &&
            (best == nullptr || root.offset > best->offset)) {
            best = &root;
        }
    }
    return best;
}

bool is_fng_suffix(const std::vector<std::uint8_t>& data,
                   std::size_t offset) {
    if (offset + 4 > data.size() || data[offset] != '.') {
        return false;
    }
    const auto lower = [](std::uint8_t value) {
        return value >= static_cast<std::uint8_t>('A') &&
                       value <= static_cast<std::uint8_t>('Z')
                   ? static_cast<std::uint8_t>(value - 'A' + 'a')
                   : value;
    };
    return lower(data[offset + 1]) == static_cast<std::uint8_t>('f') &&
           lower(data[offset + 2]) == static_cast<std::uint8_t>('n') &&
           lower(data[offset + 3]) == static_cast<std::uint8_t>('g');
}

std::string printable_context(const std::vector<std::uint8_t>& data,
                              std::size_t center) {
    constexpr std::size_t radius = 32;
    const std::size_t begin = center > radius ? center - radius : 0;
    const std::size_t end = std::min(data.size(), center + 4 + radius);
    std::string context;
    context.reserve(end - begin);
    for (std::size_t i = begin; i < end; ++i) {
        context.push_back(is_printable(data[i])
                              ? static_cast<char>(data[i])
                              : '.');
    }
    return context;
}

std::string reconstruct_fng_name(const std::vector<std::uint8_t>& data,
                                 std::size_t suffix) {
    // FrontB stores metadata bytes between portions of some names. Find the
    // preceding quiet area, then join printable bytes until the .fng suffix.
    // This is intentionally a cataloging heuristic; it does not claim that
    // the surrounding metadata has already been parsed.
    std::size_t begin = suffix;
    std::size_t non_printable_run = 0;
    while (begin > 0 && suffix - begin < 128) {
        if (is_printable(data[begin - 1])) {
            non_printable_run = 0;
        } else {
            ++non_printable_run;
        }
        --begin;
        if (non_printable_run >= 3) {
            break;
        }
    }
    if (non_printable_run >= 3) {
        begin += non_printable_run;
    }

    std::string name;
    for (std::size_t i = begin; i < suffix + 4; ++i) {
        if (is_printable(data[i])) {
            name.push_back(static_cast<char>(data[i]));
        }
    }
    return name;
}

std::vector<FngHit> find_fng_hits(const std::vector<std::uint8_t>& data) {
    std::vector<FngHit> hits;
    for (std::size_t suffix = 0; suffix + 4 <= data.size(); ++suffix) {
        if (!is_fng_suffix(data, suffix)) {
            continue;
        }

        std::size_t begin = suffix;
        while (begin > 0 && is_printable(data[begin - 1]) &&
               suffix - begin < 128) {
            --begin;
        }
        std::string token;
        for (std::size_t i = begin; i < suffix + 4; ++i) {
            token.push_back(static_cast<char>(data[i]));
        }
        hits.push_back({suffix, token, reconstruct_fng_name(data, suffix),
                        printable_context(data, suffix)});
    }
    return hits;
}

void print_prefix(const std::vector<std::uint8_t>& data) {
    const std::size_t count = std::min<std::size_t>(data.size(), 64);
    std::cout << "prefix:";
    for (std::size_t i = 0; i < count; ++i) {
        if (i % 16 == 0) {
            std::cout << "\n  ";
        }
        std::cout << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<unsigned>(data[i]) << ' ';
    }
    std::cout << std::dec << "\n";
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

    std::vector<std::uint8_t> decompressed;
    std::string error;
    if (!nfsmw::decompress_jdlz(input, decompressed, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    if (argc == 3 && !write_file(argv[2], decompressed)) {
        std::cerr << "error: cannot write " << argv[2] << "\n";
        return 1;
    }

    const std::set<std::string> names = find_fng_names(decompressed);
    const std::vector<FngHit> hits = find_fng_hits(decompressed);
    const std::vector<FengRoot> roots = find_feng_roots(decompressed);
    std::cout << "compressed_bytes: " << input.size() << "\n"
              << "decompressed_bytes: " << decompressed.size() << "\n"
              << "fng_candidates: " << names.size() << "\n";
    for (const std::string& name : names) {
        std::cout << "fng: " << name << "\n";
    }
    std::cout << "fng_hits: " << hits.size() << "\n";
    std::set<std::string> reconstructed_names;
    for (const FngHit& hit : hits) {
        if (!hit.reconstructed_name.empty()) {
            reconstructed_names.insert(hit.reconstructed_name);
        }
    }
    std::cout << "fng_reconstructed: " << reconstructed_names.size() << "\n";
    for (const std::string& name : reconstructed_names) {
        std::cout << "fng_name: " << name << "\n";
    }
    const std::size_t max_hits = std::min<std::size_t>(hits.size(), 80);
    for (std::size_t i = 0; i < max_hits; ++i) {
        const FngHit& hit = hits[i];
        std::cout << "fng_hit: suffix=0x" << std::hex << hit.suffix_offset
                  << std::dec << " token=\"" << hit.token
                  << "\" reconstructed=\"" << hit.reconstructed_name
                  << "\" context=\"" << hit.context << "\"\n";
    }
    if (hits.size() > max_hits) {
        std::cout << "fng_hit_note: output truncated to " << max_hits
                  << " entries\n";
    }
    std::cout << "feng_roots: " << roots.size() << "\n";
    for (const FngHit& hit : hits) {
        if (hit.reconstructed_name.find("MainMenu.fng") == std::string::npos &&
            hit.reconstructed_name.find("Options.fng") == std::string::npos &&
            hit.reconstructed_name.find("GarageMain.fng") == std::string::npos &&
            hit.reconstructed_name.find("WorldMapMain.fng") == std::string::npos) {
            continue;
        }
        const FengRoot* root = find_containing_root(roots, hit.suffix_offset);
        if (root == nullptr) {
            std::cout << "fng_root: name=" << hit.reconstructed_name
                      << " root=none\n";
            continue;
        }
        std::cout << "fng_root: name=" << hit.reconstructed_name
                  << " root=0x" << std::hex << root->offset
                  << " end=0x" << root->end << std::dec
                  << " bytes=" << (root->end - root->offset) << "\n";
    }
    print_prefix(decompressed);
    return 0;
}
