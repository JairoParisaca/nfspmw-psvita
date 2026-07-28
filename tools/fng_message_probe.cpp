#include <cstdint>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct LanguageEntry {
    std::uint32_t hash = 0;
    std::uint32_t string_offset = 0;
};

struct LanguageTable {
    const std::vector<std::uint8_t>* data = nullptr;
    std::size_t strings_base = 0;
    std::vector<LanguageEntry> entries;
};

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

std::string hex_u32(std::uint32_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0') << value
           << std::dec;
    return output.str();
}

bool has_tag(const std::vector<std::uint8_t>& data,
             std::size_t offset,
             const char* tag) {
    return offset + 2 <= data.size() &&
           data[offset] == static_cast<std::uint8_t>(tag[0]) &&
           data[offset + 1] == static_cast<std::uint8_t>(tag[1]);
}

bool has_record_tag(const std::vector<std::uint8_t>& data,
                    std::size_t offset,
                    const char* tag) {
    return offset + 4 <= data.size() &&
           data[offset] == static_cast<std::uint8_t>(tag[0]) &&
           data[offset + 1] == static_cast<std::uint8_t>(tag[1]) &&
           data[offset + 2] == static_cast<std::uint8_t>(tag[2]) &&
           data[offset + 3] == static_cast<std::uint8_t>(tag[3]);
}

bool is_message_field(const std::vector<std::uint8_t>& data,
                      std::size_t offset) {
    return has_tag(data, offset, "Mi") || has_tag(data, offset, "MC") ||
           has_tag(data, offset, "Ri") || has_tag(data, offset, "Ru") ||
           has_tag(data, offset, "Rt");
}

bool load_language_table(const std::vector<std::uint8_t>& data,
                         LanguageTable& table) {
    // English.bin starts with the 0x39000 language section. Its four
    // offsets are relative to the section payload (file offset 8).
    if (data.size() < 0x18 || read_u32_le(data, 0) != 0x00039000u) {
        return false;
    }

    const std::size_t section_payload = 8;
    const std::uint32_t section_size = read_u32_le(data, 4);
    if (section_size > data.size() - section_payload) {
        return false;
    }

    const std::uint32_t string_count = read_u32_le(data, section_payload + 4);
    const std::uint32_t table_offset = read_u32_le(data, section_payload + 8);
    const std::uint32_t strings_offset = read_u32_le(data, section_payload + 12);
    const std::size_t table_base = section_payload + table_offset;
    const std::size_t strings_base = section_payload + strings_offset;
    const std::size_t table_bytes = static_cast<std::size_t>(string_count) * 8u;
    const std::size_t section_end = section_payload + section_size;

    if (string_count == 0 || table_base > section_end ||
        table_bytes > section_end - table_base || strings_base > section_end) {
        return false;
    }

    table.data = &data;
    table.strings_base = strings_base;
    table.entries.reserve(string_count);
    for (std::uint32_t index = 0; index < string_count; ++index) {
        const std::size_t entry = table_base + static_cast<std::size_t>(index) * 8u;
        table.entries.push_back({read_u32_le(data, entry),
                                 read_u32_le(data, entry + 4)});
    }
    return true;
}

const LanguageEntry* find_language_entry(const LanguageTable& table,
                                         std::uint32_t hash) {
    std::size_t first = 0;
    std::size_t last = table.entries.size();
    while (first < last) {
        const std::size_t middle = first + (last - first) / 2u;
        if (table.entries[middle].hash < hash) {
            first = middle + 1u;
        } else {
            last = middle;
        }
    }
    if (first < table.entries.size() && table.entries[first].hash == hash) {
        return &table.entries[first];
    }
    return nullptr;
}

std::uint32_t byte_swap_u32(std::uint32_t value) {
    return ((value & 0x000000ffu) << 24u) |
           ((value & 0x0000ff00u) << 8u) |
           ((value & 0x00ff0000u) >> 8u) |
           ((value & 0xff000000u) >> 24u);
}

std::string decode_language_string(const LanguageTable& table,
                                   const LanguageEntry& entry) {
    const std::vector<std::uint8_t>& data = *table.data;
    const std::size_t offset = table.strings_base + entry.string_offset;
    if (offset >= data.size()) {
        return {};
    }

    // A few entries carry a two-byte marker before the visible ASCII text
    // (for example 40 00). Keep the parser byte-oriented and omit that
    // marker, while preserving punctuation in the actual string.
    std::size_t cursor = offset;
    if (cursor + 1 < data.size() && data[cursor] == 0x40u &&
        data[cursor + 1] == 0x00u) {
        cursor += 2;
    }

    std::string result;
    while (cursor < data.size() && data[cursor] != 0) {
        const std::uint8_t value = data[cursor++];
        if (value >= 0x20u && value <= 0x7eu) {
            result.push_back(static_cast<char>(value));
        } else {
            result.push_back('?');
        }
        if (result.size() >= 255u) {
            break;
        }
    }
    return result;
}

void print_field(const std::vector<std::uint8_t>& data,
                 const char* tag,
                 std::size_t payload,
                 std::uint16_t size,
                 const LanguageTable& language) {
    std::cout << "    " << tag << " bytes=" << size;
    if (size >= 4) {
        const std::uint32_t value = read_u32_le(data, payload);
        std::cout << " value=" << hex_u32(value);
        if (tag[0] == 'M' && tag[1] == 'i') {
            const LanguageEntry* entry = find_language_entry(language, value);
            if (entry != nullptr) {
                std::cout << " text=\"" << decode_language_string(language, *entry)
                          << "\"";
            } else {
                const std::uint32_t swapped = byte_swap_u32(value);
                const LanguageEntry* swapped_entry =
                    find_language_entry(language, swapped);
                if (swapped_entry != nullptr) {
                    std::cout << " byte_swapped=" << hex_u32(swapped)
                              << " text=\""
                              << decode_language_string(language, *swapped_entry)
                              << "\"";
                } else {
                    std::cout << " text=<hash-not-found>";
                }
            }
        } else {
            const LanguageEntry* entry = find_language_entry(language, value);
            if (entry != nullptr) {
                std::cout << " language_text=\""
                          << decode_language_string(language, *entry) << "\"";
            }
        }
    }
    std::cout << "\n";
}

void report_messages(const std::vector<std::uint8_t>& fng,
                     const LanguageTable& language) {
    std::size_t message_count = 0;
    std::size_t resolved_count = 0;
    for (std::size_t offset = 0; offset + 8 <= fng.size(); ++offset) {
        if (!has_record_tag(fng, offset, "MsgR")) {
            continue;
        }
        const std::uint32_t size = read_u32_le(fng, offset + 4);
        const std::size_t payload = offset + 8;
        if (size > fng.size() - payload) {
            continue;
        }
        const std::size_t end = payload + size;
        ++message_count;
        std::cout << "msgr: index=" << (message_count - 1u) << " offset=0x"
                  << std::hex << offset << std::dec << " bytes=" << size << "\n";

        bool found_hash = false;
        std::uint32_t message_hash = 0;
        std::uint32_t receiver_index = 0;
        std::uint32_t receiver_hash = 0;
        bool have_message = false;
        bool have_receiver_index = false;
        bool have_receiver_hash = false;
        for (std::size_t cursor = payload; cursor + 4 <= end;) {
            if (!is_message_field(fng, cursor)) {
                ++cursor;
                continue;
            }
            const std::uint16_t field_size = read_u16_le(fng, cursor + 2);
            if (field_size > end - (cursor + 4)) {
                ++cursor;
                continue;
            }
            const char tag[3] = {static_cast<char>(fng[cursor]),
                                 static_cast<char>(fng[cursor + 1]), '\0'};
            print_field(fng, tag, cursor + 4, field_size, language);
            if (tag[0] == 'M' && tag[1] == 'i' && field_size >= 4) {
                found_hash = true;
                const std::uint32_t hash = read_u32_le(fng, cursor + 4);
                message_hash = hash;
                have_message = true;
                if (find_language_entry(language, hash) != nullptr ||
                    find_language_entry(language, byte_swap_u32(hash)) != nullptr) {
                    ++resolved_count;
                }
            } else if (tag[0] == 'R' && tag[1] == 'i' && field_size >= 4) {
                receiver_index = read_u32_le(fng, cursor + 4);
                have_receiver_index = true;
            } else if (tag[0] == 'R' && tag[1] == 'u' && field_size >= 4) {
                receiver_hash = read_u32_le(fng, cursor + 4);
                have_receiver_hash = true;
            } else if (tag[0] == 'R' && tag[1] == 't' && field_size >= 4 &&
                       have_message && have_receiver_index &&
                       have_receiver_hash) {
                const std::uint32_t receiver_type =
                    read_u32_le(fng, cursor + 4);
                std::cout << "    receiver_route: message="
                          << hex_u32(message_hash) << " index="
                          << receiver_index << " receiver="
                          << hex_u32(receiver_hash) << " type="
                          << hex_u32(receiver_type) << "\n";
                have_receiver_index = false;
                have_receiver_hash = false;
            }
            cursor += 4u + field_size;
        }
        offset = end - 1u;
        if (!found_hash) {
            std::cout << "    note: no Mi hash field found\n";
        }
    }
    std::cout << "msgr_records: " << message_count << "\n"
              << "resolved_mi_hashes: " << resolved_count << "\n";
}

void usage(const char* executable) {
    std::cout << "Usage: " << executable
              << " FILE.fng LANGUAGES/English.bin [language-filter]\n"
              << "Maps MsgR Mi hashes in an FNG to localized strings.\n"
              << "With a filter, also lists matching language-table entries.\n";
}

bool contains_case_insensitive(const std::string& value,
                               const std::string& needle) {
    if (needle.empty()) {
        return true;
    }
    for (std::size_t start = 0; start + needle.size() <= value.size(); ++start) {
        bool matches = true;
        for (std::size_t index = 0; index < needle.size(); ++index) {
            const unsigned char left = static_cast<unsigned char>(value[start + index]);
            const unsigned char right = static_cast<unsigned char>(needle[index]);
            if (std::tolower(left) != std::tolower(right)) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return false;
}

void print_language_matches(const LanguageTable& language,
                            const std::string& filter) {
    std::size_t count = 0;
    for (const LanguageEntry& entry : language.entries) {
        const std::string text = decode_language_string(language, entry);
        if (!contains_case_insensitive(text, filter)) {
            continue;
        }
        std::cout << "language_match: hash=" << hex_u32(entry.hash)
                  << " text=\"" << text << "\"\n";
        ++count;
    }
    std::cout << "language_matches: " << count << "\n";
}

} // namespace

int main(int argc, char** argv) {
    if ((argc != 3 && argc != 4) || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    std::vector<std::uint8_t> fng;
    std::vector<std::uint8_t> language_data;
    if (!read_file(argv[1], fng) || !read_file(argv[2], language_data)) {
        std::cerr << "error: cannot read FNG or language file\n";
        return 1;
    }

    LanguageTable language;
    if (!load_language_table(language_data, language)) {
        std::cerr << "error: unsupported or invalid 0x39000 language section\n";
        return 1;
    }

    std::cout << "language_entries: " << language.entries.size() << "\n"
              << "language_strings_base: 0x" << std::hex << language.strings_base
              << std::dec << "\n";
    if (argc == 4) {
        print_language_matches(language, argv[3]);
    }
    report_messages(fng, language);
    return 0;
}
