#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct ObjectSection {
    std::size_t offset = 0;
    std::size_t payload_offset = 0;
    std::size_t end = 0;
    std::uint32_t size = 0;
};

struct Field {
    std::string tag;
    std::size_t offset = 0;
    std::uint16_t size = 0;
};

void usage(const char* executable) {
    std::cout << "Usage: " << executable << " FILE.fng\n"
              << "Reports FNG Obj/FOb/ObjD records, hashes, labels and "
                 "state-field candidates.\n";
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

std::uint16_t read_u16_le(const std::vector<std::uint8_t>& data,
                          std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset]) |
           static_cast<std::uint16_t>(data[offset + 1] << 8u);
}

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& data,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24u);
}

float read_f32_le(const std::vector<std::uint8_t>& data,
                  std::size_t offset) {
    const std::uint32_t bits = read_u32_le(data, offset);
    float value = 0.0f;
    static_assert(sizeof(value) == sizeof(bits), "unexpected float size");
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool matches(const std::vector<std::uint8_t>& data,
             std::size_t offset,
             const char* text) {
    for (std::size_t i = 0; text[i] != '\0'; ++i) {
        if (offset + i >= data.size() ||
            data[offset + i] != static_cast<std::uint8_t>(text[i])) {
            return false;
        }
    }
    return true;
}

std::string hex_u32(std::uint32_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0') << value
           << std::dec;
    return output.str();
}

std::string hex_bytes(const std::vector<std::uint8_t>& data,
                      std::size_t offset,
                      std::size_t size,
                      std::size_t limit = 32) {
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    const std::size_t count = size < limit ? size : limit;
    for (std::size_t i = 0; i < count; ++i) {
        if (i != 0) {
            output << ' ';
        }
        output << std::setw(2)
               << static_cast<unsigned int>(data[offset + i]);
    }
    if (count != size) {
        output << " ...";
    }
    return output.str();
}

std::string read_utf16(const std::vector<std::uint8_t>& data,
                       std::size_t offset,
                       std::size_t size) {
    std::string result;
    for (std::size_t i = 0; i + 1 < size; i += 2) {
        const std::uint16_t value = read_u16_le(data, offset + i);
        if (value == 0) {
            break;
        }
        if (value >= 0x20 && value <= 0x7e) {
            result.push_back(static_cast<char>(value));
        } else {
            result.push_back('?');
        }
    }
    return result;
}

bool is_known_field_tag(const std::vector<std::uint8_t>& data,
                        std::size_t offset) {
    static const std::set<std::string> tags = {
        "Ot", "Oh", "OP", "PA", "St", "If", "Sc", "To", "Kd",
        "Ru", "Rt", "Ri", "Sh", "FI", "Mi", "Sb", "Sg", "AT",
    };
    if (offset + 2 > data.size()) {
        return false;
    }
    return tags.find(std::string(reinterpret_cast<const char*>(&data[offset]), 2)) !=
           tags.end();
}

bool valid_field_at(const std::vector<std::uint8_t>& data,
                    std::size_t offset,
                    std::size_t end,
                    Field& field) {
    if (offset + 4 > end || !is_known_field_tag(data, offset)) {
        return false;
    }
    const std::uint16_t size = read_u16_le(data, offset + 2);
    if (size > end - (offset + 4)) {
        return false;
    }
    field.tag = std::string(reinterpret_cast<const char*>(&data[offset]), 2);
    field.offset = offset;
    field.size = size;
    return true;
}

bool inside_sad_record(const std::vector<std::uint8_t>& data,
                       std::size_t begin,
                       std::size_t offset) {
    const std::size_t search_begin = offset > 72 ? offset - 72 : begin;
    for (std::size_t candidate = search_begin; candidate <= offset; ++candidate) {
        if (candidate < begin || !matches(data, candidate, "SAD")) {
            continue;
        }
        if (offset < candidate + 72) {
            return true;
        }
    }
    return false;
}

void print_numeric_candidates(const std::vector<std::uint8_t>& data,
                              std::size_t payload,
                              std::size_t size) {
    std::cout << " values=";
    for (std::size_t offset = 0; offset + 4 <= size; offset += 4) {
        const std::uint32_t integer = read_u32_le(data, payload + offset);
        const float real = read_f32_le(data, payload + offset);
        std::cout << (offset == 0 ? "" : ",") << hex_u32(integer);
        if (std::isfinite(real) && std::fabs(real) < 10000.0f) {
            std::cout << "/" << std::fixed << std::setprecision(3) << real
                      << std::defaultfloat;
        }
    }
}

void print_field(const std::vector<std::uint8_t>& data,
                 const Field& field) {
    const std::size_t payload = field.offset + 4;
    std::cout << "    field: " << field.tag << " offset=0x" << std::hex
              << field.offset << std::dec << " bytes=" << field.size;

    if ((field.tag == "Ot" || field.tag == "Oh" || field.tag == "Mi") &&
        field.size >= 4) {
        std::cout << " u32=" << hex_u32(read_u32_le(data, payload));
    }
    if (field.tag == "St") {
        std::cout << " text=\"" << read_utf16(data, payload, field.size)
                  << "\"";
    }
    if (field.tag == "OP" || field.tag == "PA") {
        std::cout << (field.tag == "OP" ? " metadata_candidates="
                                        : " parent_link_candidate=");
        print_numeric_candidates(data, payload, field.size);
        std::cout << " (schema_pending)";
    }
    if (field.tag == "If" || field.tag == "To" || field.tag == "Kd" ||
        field.tag == "Sc" || field.tag == "Ru" || field.tag == "Rt" ||
        field.tag == "Ri" || field.tag == "Sh" || field.tag == "FI" ||
        field.tag == "AT") {
        print_numeric_candidates(data, payload, field.size);
    }
    if (field.tag != "St" && field.tag != "OP" && field.tag != "PA" &&
        field.size > 0 && field.size <= 32) {
        std::cout << " raw=" << hex_bytes(data, payload, field.size);
    }
    std::cout << "\n";
}

std::size_t print_fields(const std::vector<std::uint8_t>& data,
                         std::size_t payload,
                         std::size_t end) {
    std::size_t count = 0;
    // Fields are not all adjacent: records such as SAD use their own
    // fixed-layout encoding. Scan only for known two-character fields and
    // report them as candidates inside the bounded ObjD payload.
    for (std::size_t offset = payload; offset + 4 <= end; ++offset) {
        if (inside_sad_record(data, payload, offset)) {
            continue;
        }
        Field field;
        if (!valid_field_at(data, offset, end, field)) {
            continue;
        }
        print_field(data, field);
        ++count;
    }
    return count;
}

const char* object_type_name(std::uint32_t type) {
    switch (type) {
    case 1:
        return "image";
    case 2:
        return "label";
    case 5:
        return "container";
    case 7:
        return "movie";
    case 8:
        return "effect";
    case 9:
        return "cbv_image";
    case 10:
        return "animated_image";
    case 11:
        return "simple_image";
    default:
        return "unknown";
    }
}

bool find_field_u32(const std::vector<std::uint8_t>& data,
                    std::size_t payload,
                    std::size_t end,
                    const char* tag,
                    std::uint32_t& value) {
    for (std::size_t offset = payload; offset + 8 <= end; ++offset) {
        if (inside_sad_record(data, payload, offset) ||
            data[offset] != static_cast<std::uint8_t>(tag[0]) ||
            data[offset + 1] != static_cast<std::uint8_t>(tag[1]) ||
            read_u16_le(data, offset + 2) != 4) {
            continue;
        }
        value = read_u32_le(data, offset + 4);
        return true;
    }
    return false;
}

float read_f32_or_zero(const std::vector<std::uint8_t>& data,
                       std::size_t offset,
                       std::size_t end) {
    return offset + 4 <= end ? read_f32_le(data, offset) : 0.0f;
}

void print_sad_records(const std::vector<std::uint8_t>& data,
                       std::size_t payload,
                       std::size_t end) {
    for (std::size_t offset = payload; offset + 72 <= end; ++offset) {
        if (!matches(data, offset, "SAD")) {
            continue;
        }

        std::cout << "    appearance_record: SAD offset=0x" << std::hex
                  << offset << std::dec << " bytes=72"
                  << " color=(" << static_cast<unsigned int>(data[offset + 4])
                  << "," << static_cast<unsigned int>(data[offset + 8]) << ","
                  << static_cast<unsigned int>(data[offset + 12]) << ","
                  << static_cast<unsigned int>(data[offset + 16]) << ")"
                  << " rect_local_candidates=(x="
                  << read_f32_or_zero(data, offset + 0x20, end)
                  << ",y=" << read_f32_or_zero(data, offset + 0x24, end)
                  << ",w=" << read_f32_or_zero(data, offset + 0x28, end)
                  << ",h=" << read_f32_or_zero(data, offset + 0x2c, end)
                  << ") scale_candidates=("
                  << read_f32_or_zero(data, offset + 0x38, end) << ","
                  << read_f32_or_zero(data, offset + 0x3c, end) << ","
                  << read_f32_or_zero(data, offset + 0x40, end) << ","
                  << read_f32_or_zero(data, offset + 0x44, end) << ")\n";
    }
}

bool find_object_section(const std::vector<std::uint8_t>& data,
                         ObjectSection& section) {
    for (std::size_t offset = 0; offset + 8 <= data.size(); ++offset) {
        if (!matches(data, offset, "Obj") || data[offset + 3] != 0xcc) {
            continue;
        }
        const std::uint32_t size = read_u32_le(data, offset + 4);
        const std::size_t payload = offset + 8;
        if (size <= data.size() - payload) {
            section = {offset, payload, payload + size, size};
            return true;
        }
    }
    return false;
}

void report_state_records(const std::vector<std::uint8_t>& data,
                          const ObjectSection& section) {
    for (std::size_t offset = section.payload_offset;
         offset + 8 <= section.end;
         ++offset) {
        if (matches(data, offset, "Scrp") || matches(data, offset, "MsgR")) {
            const std::uint32_t size = read_u32_le(data, offset + 4);
            const std::size_t payload = offset + 8;
            if (size > section.end - payload) {
                continue;
            }
            std::cout << "state_record: "
                      << (matches(data, offset, "Scrp") ? "Scrp" : "MsgR")
                      << " offset=0x" << std::hex << offset << std::dec
                      << " bytes=" << size << "\n";
            print_fields(data, payload, payload + size);
            offset = payload + size - 1;
        }
    }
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
    if (data.size() < 8 || !matches(data, 0, "FEn")) {
        std::cerr << "error: not an FEng file (expected FEn header)\n";
        return 1;
    }

    ObjectSection section;
    if (!find_object_section(data, section)) {
        std::cerr << "error: Obj section not found\n";
        return 1;
    }

    std::cout << "objects_section: offset=0x" << std::hex << section.offset
              << " payload=0x" << section.payload_offset << " end=0x"
              << section.end << std::dec << " bytes=" << section.size << "\n";

    std::size_t object_count = 0;
    for (std::size_t offset = section.payload_offset;
         offset + 16 <= section.end;
         ++offset) {
        if (!matches(data, offset, "FOb") ||
            !matches(data, offset + 8, "ObjD")) {
            continue;
        }

        const std::uint32_t object_hash = read_u32_le(data, offset + 3);
        const std::uint32_t object_size = read_u32_le(data, offset + 12);
        const std::size_t payload = offset + 16;
        if (object_size > section.end - payload) {
            continue;
        }

        std::uint32_t type = 0;
        const bool has_type = find_field_u32(data, payload, payload + object_size,
                                             "Ot", type);
        std::cout << "object: index=" << object_count++ << " fob_offset=0x"
                  << std::hex << offset << " fob_hash=" << hex_u32(object_hash)
                  << " objd_offset=0x" << offset + 8 << std::dec
                  << " bytes=" << object_size;
        if (has_type) {
            std::cout << " type=" << type << " (" << object_type_name(type)
                      << ")";
        }
        std::cout << "\n";
        print_fields(data, payload, payload + object_size);
        print_sad_records(data, payload, payload + object_size);
        offset = payload + object_size - 1;
    }

    std::cout << "objects: " << object_count << "\n";
    report_state_records(data, section);
    std::cout << "note: OP/PA and state fields are reported as candidates; "
                 "their exact MW schema still needs cross-checking against "
                 "another FNG.\n";
    return 0;
}
