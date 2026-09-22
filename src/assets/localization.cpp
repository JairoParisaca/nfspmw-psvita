#include "asset_store_internal.hpp"
namespace nfsmw::assets {

bool AssetStore::ascii_equal_ignore_case(const char* left, const char* right) {
    if (left == nullptr || right == nullptr) {
        return false;
    }
    while (*left != '\0' && *right != '\0') {
        char left_value = *left++;
        char right_value = *right++;
        if (left_value >= 'A' && left_value <= 'Z') {
            left_value = static_cast<char>(left_value - 'A' + 'a');
        }
        if (right_value >= 'A' && right_value <= 'Z') {
            right_value = static_cast<char>(right_value - 'A' + 'a');
        }
        if (left_value != right_value) {
            return false;
        }
    }
    return *left == '\0' && *right == '\0';
}

bool AssetStore::ascii_contains_ignore_case(const char* text, const char* needle) {
    if (text == nullptr || needle == nullptr || needle[0] == '\0') {
        return false;
    }
    const std::size_t text_length = std::strlen(text);
    const std::size_t needle_length = std::strlen(needle);
    if (needle_length > text_length) {
        return false;
    }
    for (std::size_t start = 0; start + needle_length <= text_length;
         ++start) {
        bool match = true;
        for (std::size_t index = 0; index < needle_length; ++index) {
            char left = text[start + index];
            char right = needle[index];
            if (left >= 'A' && left <= 'Z') {
                left = static_cast<char>(left - 'A' + 'a');
            }
            if (right >= 'A' && right <= 'Z') {
                right = static_cast<char>(right - 'A' + 'a');
            }
            if (left != right) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

char AssetStore::encode_frontend_codepoint(std::uint16_t value) {
    if (value >= 0x20u && value <= 0x7eu) {
        return static_cast<char>(value);
    }
    // The PC language tables use a Latin-1 compatible byte for these
    // characters. Keep the original codepoint byte: folding Ã¡ to A (and the
    // other lowercase accented letters to uppercase) changes the visible
    // capitalization in the Vita menu.
    switch (value) {
    case 0x00a1u: case 0x00bfu:
    case 0x00c1u: case 0x00c9u: case 0x00cd: case 0x00d1u:
    case 0x00d3u: case 0x00dau: case 0x00dcu:
    case 0x00e1u: case 0x00e9u: case 0x00edu: case 0x00f1u:
    case 0x00f3u: case 0x00fau: case 0x00fcu:
        return static_cast<char>(value);
    default:
        return '?';
    }
}

bool AssetStore::read_utf16_text(const std::uint8_t* data, std::size_t size,
                     char* output, std::size_t output_capacity) {
    if (output == nullptr || output_capacity == 0) {
        return false;
    }
    std::size_t written = 0;
    for (std::size_t offset = 0; offset + 1 < size; offset += 2) {
        const std::uint16_t value = read_u16_le(data + offset);
        if (value == 0) {
            break;
        }
        if (written + 1 >= output_capacity) {
            return false;
        }
        output[written++] = encode_frontend_codepoint(value);
    }
    output[written] = '\0';
    return written > 0;
}

bool AssetStore::load_language_table(const char* relative_path) {
    if (relative_path == nullptr || relative_path[0] == '\0') {
        return false;
    }
    if (language_loaded &&
        std::strcmp(language_loaded_name, relative_path) == 0) {
        return language_valid;
    }
    language_loaded = true;
    language_valid = false;
    language_size = 0;
    language_entry_count = 0;
    language_table_base = 0;
    language_strings_base = 0;
    std::strncpy(language_loaded_name, relative_path,
                 sizeof(language_loaded_name) - 1);
    language_loaded_name[sizeof(language_loaded_name) - 1] = '\0';

    char path[128]{};
    if (!resolve_data_path(relative_path, path, sizeof(path))) {
        return false;
    }
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    const std::int64_t end = nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    if (end <= 0 || static_cast<std::uint64_t>(end) > kLanguageCapacity) {
        nfsmw::platform::close_file(file);
        return false;
    }
    language_size = static_cast<std::size_t>(end);
    const bool read_ok = read_exact_at(file, 0, language_data, language_size);
    nfsmw::platform::close_file(file);
    if (!read_ok || language_size < 0x18 ||
        read_u32_le(language_data) != 0x00039000u) {
        return false;
    }

    const std::size_t section_payload = 8;
    const std::uint32_t section_size = read_u32_le(language_data + 4);
    if (section_size > language_size - section_payload) {
        return false;
    }
    language_entry_count = read_u32_le(language_data + section_payload + 4);
    const std::uint32_t table_offset =
        read_u32_le(language_data + section_payload + 8);
    const std::uint32_t strings_offset =
        read_u32_le(language_data + section_payload + 12);
    language_table_base = section_payload + table_offset;
    language_strings_base = section_payload + strings_offset;
    const std::size_t section_end = section_payload + section_size;
    const std::size_t table_bytes =
        static_cast<std::size_t>(language_entry_count) * 8u;
    if (language_entry_count == 0 || language_table_base > section_end ||
        table_bytes > section_end - language_table_base ||
        language_strings_base > section_end) {
        return false;
    }
    language_valid = true;
    return true;
}

bool AssetStore::read_language_string(const char* relative_path, std::uint32_t hash,
                          char* output,
                          std::size_t output_capacity) {
    if (output == nullptr || output_capacity == 0 ||
        !load_language_table(relative_path)) {
        return false;
    }
    std::size_t first = 0;
    std::size_t last = language_entry_count;
    while (first < last) {
        const std::size_t middle = first + (last - first) / 2u;
        const std::size_t entry = language_table_base + middle * 8u;
        const std::uint32_t entry_hash = read_u32_le(language_data + entry);
        if (entry_hash < hash) {
            first = middle + 1u;
        } else {
            last = middle;
        }
    }
    if (first >= language_entry_count) {
        return false;
    }
    const std::size_t entry = language_table_base + first * 8u;
    if (read_u32_le(language_data + entry) != hash) {
        return false;
    }

    std::size_t cursor = language_strings_base +
                         read_u32_le(language_data + entry + 4);
    if (cursor >= language_size) {
        return false;
    }
    if (cursor + 1 < language_size && language_data[cursor] == 0x40u &&
        language_data[cursor + 1] == 0x00u) {
        cursor += 2;
    }
    std::size_t written = 0;
    while (cursor < language_size && language_data[cursor] != 0) {
        if (written + 1 >= output_capacity) {
            return false;
        }
        std::uint16_t value = language_data[cursor++];
        // The language tables observed in the PC release use a single-byte
        // Western code page, but accept UTF-8 accents too so the Vita text
        // path is deterministic for either extraction.
        if (value == 0xc3u && cursor < language_size) {
            const std::uint8_t continuation = language_data[cursor];
            switch (continuation) {
            case 0x81u: value = 0x00c1u; ++cursor; break;
            case 0xa1u: value = 0x00e1u; ++cursor; break;
            case 0x89u: value = 0x00c9u; ++cursor; break;
            case 0xa9u: value = 0x00e9u; ++cursor; break;
            case 0x8du: value = 0x00cd; ++cursor; break;
            case 0xadu: value = 0x00edu; ++cursor; break;
            case 0x93u: value = 0x00d3u; ++cursor; break;
            case 0xb3u: value = 0x00f3u; ++cursor; break;
            case 0x9au: value = 0x00dau; ++cursor; break;
            case 0xbau: value = 0x00fau; ++cursor; break;
            case 0x91u: value = 0x00d1u; ++cursor; break;
            case 0xb1u: value = 0x00f1u; ++cursor; break;
            default: break;
            }
        }
        output[written++] = encode_frontend_codepoint(value);
    }
    if (written == 0) {
        return false;
    }
    output[written] = '\0';
    return true;
}

[[maybe_unused]] bool AssetStore::read_preferred_language_string(
                                    std::uint32_t hash, char* output,
                                    std::size_t output_capacity,
                                    char* language_name,
                                    std::size_t language_capacity) {
    if (read_language_string("LANGUAGES/Spanish.bin", hash, output,
                             output_capacity)) {
        if (language_name != nullptr && language_capacity > 0) {
            std::strncpy(language_name, "Spanish", language_capacity - 1);
            language_name[language_capacity - 1] = '\0';
        }
        return true;
    }
    if (read_language_string("LANGUAGES/English.bin", hash, output,
                             output_capacity)) {
        if (language_name != nullptr && language_capacity > 0) {
            std::strncpy(language_name, "English", language_capacity - 1);
            language_name[language_capacity - 1] = '\0';
        }
        return true;
    }
    return false;
}

bool AssetStore::read_language_config_id(char* output, std::size_t capacity) {
    if (output == nullptr || capacity < 2) {
        return false;
    }
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(kLanguageConfigPath, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    char buffer[32]{};
    const int read = nfsmw::platform::read_file(file, buffer, sizeof(buffer) - 1);
    nfsmw::platform::close_file(file);
    if (read <= 0) {
        return false;
    }
    buffer[read] = '\0';
    std::size_t length = 0;
    while (length < sizeof(buffer) && buffer[length] != '\0' &&
           buffer[length] != '\r' && buffer[length] != '\n' &&
           buffer[length] != ' ' && buffer[length] != '\t') {
        ++length;
    }
    if (length == 0 || length + 1 > capacity) {
        return false;
    }
    std::memcpy(output, buffer, length);
    output[length] = '\0';
    return true;
}

void AssetStore::write_language_config_id(const char* id) {
    if (id == nullptr || id[0] == '\0') {
        return;
    }
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(
        kLanguageConfigPath, nfsmw::platform::WriteOnly | nfsmw::platform::Create | nfsmw::platform::Truncate, 0666);
    if (file < 0) {
        return;
    }
    char line[32]{};
    const int length = std::snprintf(line, sizeof(line), "%s\n", id);
    if (length > 0) {
        nfsmw::platform::write_file(file, line, static_cast<std::size_t>(length));
    }
    nfsmw::platform::close_file(file);
}

LanguageCatalog AssetStore::read_language_catalog_impl() {
    LanguageCatalog result{};
    char saved_id[32]{};
    read_language_config_id(saved_id, sizeof(saved_id));
    for (std::size_t candidate_index = 0;
         candidate_index < kMaxLanguageOptions; ++candidate_index) {
        const LanguageCandidate& candidate =
            kLanguageCandidates[candidate_index];
        // This Vita build ships the two complete movie sets prepared for the
        // port. Keep the selector consistent with the installed English and
        // Spanish AVI collections instead of advertising languages whose
        // localized movies are not present in MOVIES/.
        if (std::strcmp(candidate.id, "English") != 0 &&
            std::strcmp(candidate.id, "Spanish") != 0) {
            continue;
        }
        char relative_path[64]{};
        bool found = false;
        for (const char* file_name : candidate.file_names) {
            if (file_name == nullptr) {
                continue;
            }
            std::snprintf(relative_path, sizeof(relative_path),
                          "LANGUAGES/%s", file_name);
            char resolved_path[128]{};
            if (resolve_data_path(relative_path, resolved_path,
                                  sizeof(resolved_path))) {
                found = true;
                break;
            }
        }
        if (!found || result.count >= kMaxLanguageOptions) {
            continue;
        }
        LanguageOption& option = result.options[result.count++];
        option.available = true;
        std::strncpy(option.id, candidate.id, sizeof(option.id) - 1);
        std::strncpy(option.display_name, candidate.display_name,
                     sizeof(option.display_name) - 1);
        std::strncpy(option.relative_path, relative_path,
                     sizeof(option.relative_path) - 1);
    }

    result.read_ok = result.count != 0;
    if (result.count != 0) {
        result.selected = 0;
        bool saved_found = false;
        std::uint32_t spanish_index = 0;
        bool spanish_found = false;
        std::uint32_t english_index = 0;
        bool english_found = false;
        for (std::uint32_t i = 0; i < result.count; ++i) {
            if (std::strcmp(result.options[i].id, saved_id) == 0) {
                result.selected = i;
                saved_found = saved_id[0] != '\0';
            }
            if (std::strcmp(result.options[i].id, "Spanish") == 0) {
                spanish_index = i;
                spanish_found = true;
            }
            if (std::strcmp(result.options[i].id, "English") == 0) {
                english_index = i;
                english_found = true;
            }
        }
        // If there is no saved choice, Spanish is the default for this port;
        // if it is missing, English is the deterministic fallback.
        if (!saved_found) {
            result.selected = spanish_found ? spanish_index
                             : english_found ? english_index : 0;
        }
        std::strncpy(active_language_id,
                     result.options[result.selected].id,
                     sizeof(active_language_id) - 1);
        std::strncpy(active_language_path,
                     result.options[result.selected].relative_path,
                     sizeof(active_language_path) - 1);
        active_language_id[sizeof(active_language_id) - 1] = '\0';
        active_language_path[sizeof(active_language_path) - 1] = '\0';
    }
    language_catalog_cache = result;
    language_catalog_loaded = true;
    language_loaded = false;
    return result;
}

bool AssetStore::select_language_impl(std::uint32_t index) {
    if (!language_catalog_loaded) {
        read_language_catalog_impl();
    }
    if (index >= language_catalog_cache.count ||
        !language_catalog_cache.options[index].available) {
        return false;
    }
    language_catalog_cache.selected = index;
    const LanguageOption& option = language_catalog_cache.options[index];
    std::strncpy(active_language_id, option.id,
                 sizeof(active_language_id) - 1);
    std::strncpy(active_language_path, option.relative_path,
                 sizeof(active_language_path) - 1);
    active_language_id[sizeof(active_language_id) - 1] = '\0';
    active_language_path[sizeof(active_language_path) - 1] = '\0';
    language_loaded = false;
    write_language_config_id(active_language_id);
    return true;
}

LanguageCatalog AssetStore::read_language_catalog() {
    return read_language_catalog_impl();
}

bool AssetStore::select_language(std::uint32_t index) {
    return select_language_impl(index);
}

MainMenuTextSet AssetStore::read_main_menu_texts() {
    MainMenuTextSet result;
    if (!language_catalog_loaded) {
        read_language_catalog();
    }
    const char* language_path = active_language_path[0] != '\0'
        ? active_language_path
        : "LANGUAGES/English.bin";
    std::strncpy(result.language, active_language_id,
                 sizeof(result.language) - 1);
    result.language[sizeof(result.language) - 1] = '\0';
    result.career_ok = read_language_string(
        language_path, 0x5815a2b5u, result.career, sizeof(result.career));
    result.quick_race_ok = read_language_string(
        language_path, 0x54020a7au, result.quick_race,
        sizeof(result.quick_race));
    result.options_ok = read_language_string(
        language_path, 0x19a8c0afu, result.options, sizeof(result.options));
    // English.bin/Spanish.bin stores the visible main-menu word "Exit" at
    // this hash.
    result.exit_ok = read_language_string(
        language_path, 0xa9950b93u, result.exit, sizeof(result.exit));
    // A language table from an optional Multi16 core can be incomplete. Fill
    // individual missing labels from English instead of mixing the whole UI.
    if (!result.career_ok) {
        result.career_ok = read_language_string(
            "LANGUAGES/English.bin", 0x5815a2b5u, result.career,
            sizeof(result.career));
    }
    if (!result.quick_race_ok) {
        result.quick_race_ok = read_language_string(
            "LANGUAGES/English.bin", 0x54020a7au, result.quick_race,
            sizeof(result.quick_race));
    }
    if (!result.options_ok) {
        result.options_ok = read_language_string(
            "LANGUAGES/English.bin", 0x19a8c0afu, result.options,
            sizeof(result.options));
    }
    if (!result.exit_ok) {
        result.exit_ok = read_language_string(
            "LANGUAGES/English.bin", 0xa9950b93u, result.exit,
            sizeof(result.exit));
    }
    result.read_ok = result.career_ok && result.quick_race_ok &&
                     result.options_ok && result.exit_ok;
    return result;
}

}
