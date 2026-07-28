#include "nfsmw/asset_formats.hpp"

#include <algorithm>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

namespace {

struct Record {
    std::filesystem::path path;
    nfsmw::ProbeResult probe;
};

void print_usage(const char* executable) {
    std::cout << "Usage: " << executable << " GAME_ROOT\n"
              << "Scans an NFSMW installation without modifying it.\n";
}

std::string relative_name(const std::filesystem::path& root,
                          const std::filesystem::path& path) {
    std::error_code error;
    const auto relative = std::filesystem::relative(path, root, error);
    return error ? path.string() : relative.generic_string();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        print_usage(argv[0]);
        return argc == 2 ? 0 : 2;
    }

    const std::filesystem::path root = argv[1];
    std::error_code error;
    if (!std::filesystem::is_directory(root, error)) {
        std::cerr << "error: not a directory: " << root << "\n";
        return 1;
    }

    std::map<std::string, std::uint64_t> extension_counts;
    std::map<nfsmw::FormatKind, std::uint64_t> format_counts;
    std::vector<Record> recognized;
    std::uint64_t file_count = 0;
    std::uint64_t total_bytes = 0;

    std::filesystem::recursive_directory_iterator iterator(
        root, std::filesystem::directory_options::skip_permission_denied, error);
    const std::filesystem::recursive_directory_iterator end;
    for (; iterator != end; iterator.increment(error)) {
        if (error) {
            error.clear();
            continue;
        }
        if (!iterator->is_regular_file(error)) {
            error.clear();
            continue;
        }

        const auto path = iterator->path();
        const auto probe = nfsmw::probe_file(path);
        ++file_count;
        total_bytes += probe.file_size;
        ++extension_counts[nfsmw::lowercase_extension(path)];
        ++format_counts[probe.kind];
        if (probe.kind != nfsmw::FormatKind::Unknown && recognized.size() < 20) {
            recognized.push_back({path, probe});
        }
    }

    std::cout << "NFSMW asset probe 0.1\n"
              << "root: " << root << "\n"
              << "files: " << file_count << "\n"
              << "bytes: " << total_bytes << "\n\n";

    std::cout << "recognized formats:\n";
    for (const auto& [kind, count] : format_counts) {
        if (count != 0) {
            std::cout << "  " << std::setw(8) << nfsmw::format_kind_name(kind)
                      << ": " << count << "\n";
        }
    }

    std::cout << "\nextensions:\n";
    for (const auto& [extension, count] : extension_counts) {
        std::cout << "  " << std::setw(8) << extension << ": " << count << "\n";
    }

    std::cout << "\nrecognized examples:\n";
    for (const auto& record : recognized) {
        std::cout << "  [" << nfsmw::format_kind_name(record.probe.kind) << "] "
                  << relative_name(root, record.path) << " ("
                  << record.probe.detail << ")";
        if (!record.probe.header_is_consistent) {
            std::cout << " [header check: WARN]";
        }
        std::cout << "\n";
    }

    return 0;
}

