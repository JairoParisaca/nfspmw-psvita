#include "nfsmw/asset_formats.hpp"
#include "nfsmw/stream_cache.hpp"

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage: " << executable
              << " INPUT.BUN|INPUT.BIN RESOURCE_NAME OFFSET LENGTH [CAPACITY]\n"
              << "Exercises the priority queue and bounded range cache.\n"
              << "CAPACITY is in bytes and defaults to 1048576.\n";
}

bool parse_u64(const char* text, std::uint64_t& value) {
    try {
        std::size_t consumed = 0;
        const std::string input(text);
        const unsigned long long parsed = std::stoull(input, &consumed, 0);
        if (consumed != input.size()) {
            return false;
        }
        value = static_cast<std::uint64_t>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

std::string normalize_resource_name(std::string value) {
    for (char& character : value) {
        if (character == '/') {
            character = '\\';
        }
    }
    return value;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 5 || argc > 6 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    std::uint64_t relative_offset = 0;
    std::uint64_t length = 0;
    std::uint64_t capacity = 1024u * 1024u;
    if (!parse_u64(argv[3], relative_offset) || !parse_u64(argv[4], length) ||
        (argc == 6 && !parse_u64(argv[5], capacity))) {
        std::cerr << "error: OFFSET, LENGTH and CAPACITY must be integers\n";
        return 2;
    }

    std::vector<nfsmw::BChunkRecord> records;
    std::string error;
    if (!nfsmw::scan_bchunks(argv[1], records, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    std::vector<nfsmw::ResourceRecord> resources;
    if (!nfsmw::resolve_bpack_resources(argv[1], records, resources, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    const std::string requested_name = normalize_resource_name(argv[2]);
    const nfsmw::ResourceRecord* selected = nullptr;
    for (const auto& resource : resources) {
        if (normalize_resource_name(resource.name) == requested_name) {
            selected = &resource;
            break;
        }
    }
    if (selected == nullptr) {
        std::cerr << "error: resource not found: " << argv[2] << "\n";
        return 1;
    }

    nfsmw::ResourceStreamCache cache(argv[1],
                                     static_cast<std::size_t>(capacity));
    std::uint64_t first_id = 0;
    if (!cache.enqueue(*selected, relative_offset, length,
                       nfsmw::StreamPriority::Normal, first_id, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }
    std::cout << "resource: " << selected->name << "\n"
              << "kind: " << nfsmw::resource_kind_name(
                                   nfsmw::classify_resource(selected->name))
              << "\n"
              << "capacity: " << capacity << " bytes\n"
              << "primary_request: " << (first_id == 0 ? "cache-hit" : "queued")
              << " id=" << first_id << "\n";

    // Add a neighbouring high-priority range to show that queue selection is
    // independent from insertion order. It is omitted when no bytes remain.
    if (length > 0 && relative_offset + length < selected->size) {
        const std::uint64_t second_offset = relative_offset + length;
        const std::uint64_t second_length = std::min<std::uint64_t>(
            length, static_cast<std::uint64_t>(selected->size) - second_offset);
        std::uint64_t second_id = 0;
        if (!cache.enqueue(*selected, second_offset, second_length,
                           nfsmw::StreamPriority::High, second_id, error)) {
            std::cerr << "error: " << error << "\n";
            return 1;
        }
        std::cout << "secondary_request: queued id=" << second_id
                  << " priority="
                  << nfsmw::stream_priority_name(nfsmw::StreamPriority::High)
                  << " offset=0x" << std::hex << second_offset << std::dec
                  << "\n";
    }

    while (cache.pending_count() != 0) {
        nfsmw::StreamResult result;
        if (!cache.process_next(result, error)) {
            std::cerr << "error: " << (result.error.empty() ? error : result.error)
                      << "\n";
            return 1;
        }
        std::cout << "processed id=" << result.request_id
                  << " offset=0x" << std::hex << result.relative_offset << std::dec
                  << " bytes=" << result.bytes.size()
                  << " cache_bytes=" << cache.cached_bytes() << "\n";
    }

    std::vector<std::uint8_t> cached;
    const bool cache_hit = cache.try_get(*selected, relative_offset, length, cached);
    std::cout << "primary_cache_lookup: " << (cache_hit ? "HIT" : "MISS")
              << " bytes=" << cached.size() << "\n";
    return 0;
}
