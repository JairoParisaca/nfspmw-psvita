#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

struct Section {
    std::string tag;
    std::size_t offset = 0;
    std::size_t payload_offset = 0;
    std::uint32_t size = 0;
};

void usage(const char* executable) {
    std::cout << "Usage: " << executable << " FILE.fng\n"
              << "Inspects the FEng header, sections and resource names.\n";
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

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& data,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24u);
}

bool matches(const std::vector<std::uint8_t>& data,
             std::size_t offset,
             const std::string& tag) {
    if (offset + tag.size() > data.size()) {
        return false;
    }
    for (std::size_t i = 0; i < tag.size(); ++i) {
        if (data[offset + i] != static_cast<std::uint8_t>(tag[i])) {
            return false;
        }
    }
    return true;
}

bool find_section(const std::vector<std::uint8_t>& data,
                  const std::string& tag,
                  std::size_t begin,
                  Section& section) {
    for (std::size_t offset = begin; offset + tag.size() + 4 <= data.size();
         ++offset) {
        if (!matches(data, offset, tag)) {
            continue;
        }

        // Res is encoded as "Res" + 0xcc + size. The other sections used
        // here store their size directly after a four-byte tag.
        const std::size_t size_offset = tag == "Res" ? offset + 4 : offset + 4;
        const std::size_t payload_offset = size_offset + 4;
        if (payload_offset > data.size()) {
            continue;
        }
        if (tag == "Res" && data[offset + 3] != 0xcc) {
            continue;
        }

        const std::uint32_t size = read_u32_le(data, size_offset);
        if (size > data.size() - payload_offset) {
            continue;
        }
        section = {tag, offset, payload_offset, size};
        return true;
    }
    return false;
}

bool is_printable(std::uint8_t value) {
    return value >= 0x20u && value <= 0x7eu;
}

std::vector<std::string> read_strings(const std::vector<std::uint8_t>& data,
                                      std::size_t offset,
                                      std::size_t size) {
    std::vector<std::string> strings;
    const std::size_t end = offset + size;
    std::string current;
    for (std::size_t i = offset; i < end; ++i) {
        if (is_printable(data[i])) {
            current.push_back(static_cast<char>(data[i]));
            continue;
        }
        if (current.size() >= 3) {
            strings.push_back(current);
        }
        current.clear();
    }
    if (current.size() >= 3) {
        strings.push_back(current);
    }
    return strings;
}

void print_section(const Section& section) {
    std::cout << "section: " << section.tag << " offset=0x" << std::hex
              << section.offset << " payload=0x" << section.payload_offset
              << std::dec << " bytes=" << section.size << "\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    std::vector<std::uint8_t> data;
    if (!read_file(argv[1], data)) {
        std::cerr << "error: cannot read " << argv[1] << "\n";
        return 1;
    }
    if (data.size() < 8 || data[0] != 'F' || data[1] != 'E' ||
        data[2] != 'n') {
        std::cerr << "error: not an FEng file (expected FEn header)\n";
        return 1;
    }

    const std::uint32_t declared_size = read_u32_le(data, 4);
    std::cout << "feng_magic: FEn\n"
              << "declared_payload_bytes: " << declared_size << "\n"
              << "file_bytes: " << data.size() << "\n";

    Section type_section;
    Section resources_section;
    Section resource_names;
    Section resource_requests;
    if (find_section(data, "TypS", 0, type_section)) {
        print_section(type_section);
    }
    if (find_section(data, "Res", 0, resources_section)) {
        print_section(resources_section);
    }
    if (find_section(data, "RsNm", resources_section.payload_offset,
                     resource_names)) {
        print_section(resource_names);
        const std::vector<std::string> names = read_strings(
            data, resource_names.payload_offset, resource_names.size);
        std::cout << "resource_names: " << names.size() << "\n";
        for (const std::string& name : names) {
            std::cout << "resource: " << name << "\n";
        }
    }
    if (find_section(data, "RsRq", resources_section.payload_offset,
                     resource_requests)) {
        print_section(resource_requests);
    }

    return 0;
}
