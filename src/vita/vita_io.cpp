#include "nfsmw/vita_io.hpp"

#include <psp2/io/fcntl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace nfsmw::vita {
namespace {

constexpr std::uint32_t kBpack = 0xB3300000u;
constexpr std::uint32_t kManifest = 0xB3310000u;
constexpr std::uint32_t kPayload = 0xB3320000u;
constexpr std::uint32_t kManifestAsset = 0x33310001u;
constexpr std::uint32_t kPayloadData = 0x33320002u;
constexpr std::uint32_t kTpkTextureInfo = 0x33310004u;
constexpr std::size_t kHeaderSize = 8;
constexpr std::size_t kScanWindow = 16 * 1024;
constexpr std::size_t kTpkTextureRecordSize = 0x7c;
constexpr std::size_t kAsciiScanWindow = 32 * 1024;
constexpr std::size_t kAsciiNeedleCapacity = 128;
constexpr char kExternalDataRoot[] = "ux0:/data/nfsmw/";
constexpr char kAppDataRoot[] = "app0:/data/";
constexpr char kLanguageConfigPath[] = "ux0:/data/nfsmw/language.cfg";

// FrontB.lzc is about 2.9 MiB compressed and about 6.7 MiB after the outer
// JDLZ stream. These static buffers keep the Vita path exception-free and
// bounded; only the selected MainMenu.fng is interpreted afterwards.
constexpr std::size_t kFrontendCompressedCapacity = 3 * 1024 * 1024;
constexpr std::size_t kFrontendExpandedCapacity = 7 * 1024 * 1024;
constexpr std::size_t kFrontendFngCapacity = 128 * 1024;
constexpr std::size_t kLanguageCapacity = 256 * 1024;
constexpr std::size_t kFngSadBytes = 72;
// PlatformCrib's embedded Global\\Art\\Car_Select\\PlatformCrib.tpk uses
// the ordinary 0x7c-byte TPK records and field offsets. Its local names are
// prefixed with Q (for example QRACE_FLOOR1), which is why geometry material
// names such as FLOOR1 need a namespace lookup before they can be decoded.
constexpr std::size_t kStandaloneTpkRecordSize = 0x7c;
constexpr std::size_t kStandaloneTpkNameOffset = 0x0c;
constexpr std::size_t kStandaloneTpkImageOffset = 0x30;
constexpr std::size_t kStandaloneTpkImageSizeOffset = 0x38;
constexpr std::size_t kStandaloneTpkWidthOffset = 0x44;
constexpr std::size_t kStandaloneTpkHeightOffset = 0x46;
constexpr std::size_t kStandaloneTpkMaxMetadata = 128 * 1024;
// Console TPK image_size includes mip levels. A 1024x1024 DXT3 base level is
// 1 MiB, while the complete mip chain used by PlatformCrib/FLOOR1 is about
// 1.33 MiB. Keep the full record so the decoder can consume the base level.
constexpr std::size_t kStandaloneTpkMaxImage = 2 * 1024 * 1024;
// CarTemplateTextures_BMWM3GTRE46.tpk is stored as a JDLZ-compressed payload
// inside TEXTURES.BIN. Keep a bounded scratch pair for that resource so the
// normal BUN reader can also decode the vehicle's real base texture.
constexpr std::size_t kCarTpkCompressedCapacity = 2 * 1024 * 1024;
constexpr std::size_t kCarTpkExpandedCapacity = 4 * 1024 * 1024;

alignas(16) std::uint8_t frontend_compressed[kFrontendCompressedCapacity]{};
alignas(16) std::uint8_t frontend_expanded[kFrontendExpandedCapacity]{};
alignas(16) std::uint8_t frontend_fng[kFrontendFngCapacity]{};
alignas(16) std::uint8_t language_data[kLanguageCapacity]{};
alignas(16) std::uint8_t platform_tpk_metadata[kStandaloneTpkMaxMetadata]{};
alignas(16) std::uint8_t platform_tpk_image[kStandaloneTpkMaxImage]{};
alignas(16) std::uint8_t car_tpk_compressed[kCarTpkCompressedCapacity]{};
alignas(16) std::uint8_t car_tpk_expanded[kCarTpkExpandedCapacity]{};

// FrontB is shared by the logo, BasePoly, BaseStripe and font lookups. Keep
// the decompressed package alive after the first lookup so adding original UI
// resources does not decompress the 6.7 MiB frontend once per texture.
bool frontend_loaded = false;
std::size_t frontend_expanded_size = 0;

bool language_loaded = false;
bool language_valid = false;
std::size_t language_size = 0;
std::size_t language_table_base = 0;
std::size_t language_strings_base = 0;
std::uint32_t language_entry_count = 0;
char language_loaded_name[64]{};

struct LanguageCandidate {
    const char* id;
    const char* display_name;
    const char* file_names[4];
};

constexpr LanguageCandidate kLanguageCandidates[kMaxLanguageOptions] = {
    {"Danish", "DANES", {"Danish.bin", nullptr, nullptr, nullptr}},
    {"Dutch", "NEERLANDES", {"Dutch.bin", nullptr, nullptr, nullptr}},
    {"English", "INGLES", {"English.bin", nullptr, nullptr, nullptr}},
    {"Finnish", "FINES", {"Finnish.bin", nullptr, nullptr, nullptr}},
    {"French", "FRANCES", {"French.bin", nullptr, nullptr, nullptr}},
    {"German", "ALEMAN", {"German.bin", nullptr, nullptr, nullptr}},
    {"Italian", "ITALIANO", {"Italian.bin", nullptr, nullptr, nullptr}},
    {"Polish", "POLACO", {"Polish.bin", nullptr, nullptr, nullptr}},
    {"Russian", "RUSO", {"Russian.bin", nullptr, nullptr, nullptr}},
    {"Spanish", "ESPANOL", {"Spanish.bin", nullptr, nullptr, nullptr}},
    {"Swedish", "SUECO", {"Swedish.bin", nullptr, nullptr, nullptr}},
    {"Japanese", "JAPONES", {"Japanese.bin", "Japanese_Asian.bin", nullptr, nullptr}},
    {"Korean", "COREANO", {"Korean.bin", nullptr, nullptr, nullptr}},
    {"ChineseSimplified", "CHINO SIMPL.", {"Chinese.bin", "ChineseSimplified.bin", nullptr, nullptr}},
    {"ChineseTraditional", "CHINO TRAD.", {"ChineseTraditional.bin", "ChineseT.bin", "ChineseTW.bin", nullptr}},
    {"Thai", "TAILANDES", {"Thai.bin", nullptr, nullptr, nullptr}},
};

LanguageCatalog language_catalog_cache{};
bool language_catalog_loaded = false;
char active_language_id[20]{};
char active_language_path[64]{};

std::uint16_t read_u16_le(const std::uint8_t* bytes);

bool read_exact_at(SceUID file, std::uint64_t offset, std::uint8_t* bytes,
                   std::size_t count);

// Need for Speed Most Wanted (2005) TPK v4 records in GLOBALB.BUN. The
// record starts immediately after the 33310004 chunk header. The preceding
// zero/alignment bytes are part of the first record, so fields use the exact
// offsets below rather than an assumed C++ struct layout.
constexpr std::size_t kTpkNameOffset = 0x0c;
constexpr std::size_t kTpkImageOffset = 0x30;
constexpr std::size_t kTpkImageSizeOffset = 0x38;
constexpr std::size_t kTpkBaseImageSizeOffset = 0x40;
constexpr std::size_t kTpkWidthOffset = 0x44;
constexpr std::size_t kTpkHeightOffset = 0x46;
constexpr std::size_t kTpkCompressionOffset = 0x4a;
constexpr std::size_t kTpkMipMapOffset = 0x4e;

struct ChunkHeader {
    std::uint64_t offset = 0;
    std::uint32_t id = 0;
    std::uint32_t size = 0;
    std::uint64_t end = 0;
};

std::uint32_t read_u32_le(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[3]) << 24u);
}

float read_f32_le(const std::uint8_t* bytes) {
    const std::uint32_t bits = read_u32_le(bytes);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool bytes_match(const std::uint8_t* data, std::size_t size,
                 std::size_t offset, const char* text) {
    const std::size_t length = std::strlen(text);
    if (offset > size || length > size - offset) {
        return false;
    }
    return std::memcmp(data + offset, text, length) == 0;
}

bool ascii_equal_ignore_case(const char* left, const char* right) {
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

bool ascii_contains_ignore_case(const char* text, const char* needle) {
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

bool decompress_jdlz_buffer(const std::uint8_t* input,
                            std::size_t input_size,
                            std::uint8_t* output,
                            std::size_t output_capacity,
                            std::size_t& output_size) {
    output_size = 0;
    if (input == nullptr || output == nullptr || input_size < 16 ||
        !bytes_match(input, input_size, 0, "JDLZ") || input[4] != 0x02u ||
        input[5] != 0x10u) {
        return false;
    }
    const std::uint32_t declared_output = read_u32_le(input + 8);
    const std::uint32_t declared_input = read_u32_le(input + 12);
    if (declared_output == 0 || declared_output > output_capacity ||
        declared_input < 16 || declared_input > input_size) {
        return false;
    }

    std::size_t input_position = 16;
    std::size_t output_position = 0;
    int flags1 = 1;
    int flags2 = 1;
    while (input_position < declared_input &&
           output_position < declared_output) {
        if (flags1 == 1) {
            if (input_position >= declared_input) {
                return false;
            }
            flags1 = static_cast<int>(input[input_position++]) | 0x100;
        }
        if (flags2 == 1) {
            if (input_position >= declared_input) {
                return false;
            }
            flags2 = static_cast<int>(input[input_position++]) | 0x100;
        }

        if ((flags1 & 1) != 0) {
            if (input_position + 2 > declared_input) {
                return false;
            }
            const std::uint8_t first = input[input_position++];
            const std::uint8_t second = input[input_position++];
            std::size_t distance = 0;
            std::size_t length = 0;
            if ((flags2 & 1) != 0) {
                length = static_cast<std::size_t>(second) |
                         (static_cast<std::size_t>(first & 0xf0u) << 4u);
                length += 3;
                distance = static_cast<std::size_t>(first & 0x0fu) + 1;
            } else {
                distance = static_cast<std::size_t>(second) |
                           (static_cast<std::size_t>(first & 0xe0u) << 3u);
                distance += 17;
                length = static_cast<std::size_t>(first & 0x1fu) + 3;
            }
            if (distance == 0 || distance > output_position ||
                length > declared_output - output_position) {
                return false;
            }
            for (std::size_t i = 0; i < length; ++i) {
                output[output_position + i] =
                    output[output_position + i - distance];
            }
            output_position += length;
            flags2 >>= 1;
        } else {
            if (input_position >= declared_input) {
                return false;
            }
            output[output_position++] = input[input_position++];
        }
        flags1 >>= 1;
    }

    if (output_position != declared_output) {
        return false;
    }
    output_size = output_position;
    return true;
}

char encode_frontend_codepoint(std::uint16_t value) {
    if (value >= 0x20u && value <= 0x7eu) {
        return static_cast<char>(value);
    }
    // The PC language tables use a Latin-1 compatible byte for these
    // characters. Keep the original codepoint byte: folding á to A (and the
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

bool read_utf16_text(const std::uint8_t* data, std::size_t size,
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

bool load_language_table(const char* relative_path) {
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
    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return false;
    }
    const SceOff end = sceIoLseek(file, 0, SCE_SEEK_END);
    if (end <= 0 || static_cast<std::uint64_t>(end) > kLanguageCapacity) {
        sceIoClose(file);
        return false;
    }
    language_size = static_cast<std::size_t>(end);
    const bool read_ok = read_exact_at(file, 0, language_data, language_size);
    sceIoClose(file);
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

bool read_language_string(const char* relative_path, std::uint32_t hash,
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

[[maybe_unused]] bool read_preferred_language_string(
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

bool read_language_config_id(char* output, std::size_t capacity) {
    if (output == nullptr || capacity < 2) {
        return false;
    }
    const SceUID file = sceIoOpen(kLanguageConfigPath, SCE_O_RDONLY, 0);
    if (file < 0) {
        return false;
    }
    char buffer[32]{};
    const int read = sceIoRead(file, buffer, sizeof(buffer) - 1);
    sceIoClose(file);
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

void write_language_config_id(const char* id) {
    if (id == nullptr || id[0] == '\0') {
        return;
    }
    const SceUID file = sceIoOpen(
        kLanguageConfigPath, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (file < 0) {
        return;
    }
    char line[32]{};
    const int length = std::snprintf(line, sizeof(line), "%s\n", id);
    if (length > 0) {
        sceIoWrite(file, line, static_cast<std::size_t>(length));
    }
    sceIoClose(file);
}

LanguageCatalog read_language_catalog_impl() {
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

bool select_language_impl(std::uint32_t index) {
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

bool field_at(const std::uint8_t* data, std::size_t begin,
              std::size_t end, std::size_t offset, const char* tag,
              std::uint16_t& field_size) {
    if (!bytes_match(data, end, offset, tag) || offset < begin ||
        offset + 4 > end) {
        return false;
    }
    field_size = read_u16_le(data + offset + 2);
    return field_size <= end - (offset + 4);
}

bool inside_sad(const std::uint8_t* data, std::size_t begin,
                std::size_t offset) {
    const std::size_t first = offset > kFngSadBytes
        ? offset - kFngSadBytes
        : begin;
    for (std::size_t candidate = first; candidate <= offset; ++candidate) {
        if (candidate >= begin && bytes_match(data, offset + 1, candidate,
                                              "SAD") &&
            offset < candidate + kFngSadBytes) {
            return true;
        }
    }
    return false;
}

bool finite_layout_value(float value);

void parse_fng_object(const std::uint8_t* data, std::size_t payload,
                      std::size_t end, nfsmw::vita::FngObject& object) {
    for (std::size_t offset = payload; offset + 4 <= end; ++offset) {
        if (inside_sad(data, payload, offset)) {
            continue;
        }
        std::uint16_t size = 0;
        if (field_at(data, payload, end, offset, "Ot", size) && size >= 4) {
            object.type = read_u32_le(data + offset + 4);
        } else if (field_at(data, payload, end, offset, "Oh", size) &&
                   size >= 4) {
            object.object_hash = read_u32_le(data + offset + 4);
        } else if (field_at(data, payload, end, offset, "OP", size) &&
                   size >= 4) {
            object.node_id = read_u32_le(data + offset + 4);
            if (size >= 16) {
                object.resource_index = read_u32_le(data + offset + 4 + 12);
            }
        } else if (field_at(data, payload, end, offset, "PA", size) &&
                   size >= 4) {
            object.parent_id = read_u32_le(data + offset + 4);
        } else if (field_at(data, payload, end, offset, "If", size) &&
                   size >= 4) {
            object.if_value = read_u32_le(data + offset + 4);
            object.has_if = true;
            // This is a visibility/appearance candidate only. In MW the
            // complete meaning is selected by the active Scrp/FI state;
            // retaining the raw If value avoids hiding objects prematurely.
            object.visible_candidate = object.if_value != 0;
        } else if (field_at(data, payload, end, offset, "Sb", size) &&
                   size >= 4) {
            // Preserve the raw selector. The extracted FNG shows small Sb
            // values, so interpreting it as a localization hash here would
            // silently bind labels to the wrong Spanish.bin entries.
            object.sb_value = read_u32_le(data + offset + 4);
            object.has_sb = true;
        } else if (field_at(data, payload, end, offset, "St", size)) {
            object.has_text = read_utf16_text(
                data + offset + 4, size, object.text, sizeof(object.text));
        }
    }

    for (std::size_t offset = payload; offset + kFngSadBytes <= end; ++offset) {
        if (!bytes_match(data, end, offset, "SAD")) {
            continue;
        }
        object.x = read_f32_le(data + offset + 0x20);
        object.y = read_f32_le(data + offset + 0x24);
        object.width = read_f32_le(data + offset + 0x28);
        object.height = read_f32_le(data + offset + 0x2c);
        object.scale_x = read_f32_le(data + offset + 0x3c);
        object.scale_y = read_f32_le(data + offset + 0x40);
        if (!finite_layout_value(object.scale_x) || object.scale_x <= 0.0f) {
            object.scale_x = 1.0f;
        }
        if (!finite_layout_value(object.scale_y) || object.scale_y <= 0.0f) {
            object.scale_y = 1.0f;
        }
        object.has_rect = true;
        break;
    }
    if (object.node_id == 0) {
        object.node_id = object.fob_hash;
    }
}

bool finite_layout_value(float value) {
    return std::isfinite(value) && std::fabs(value) < 8192.0f;
}

bool read_fng_field_u32(const std::uint8_t* data, std::size_t begin,
                        std::size_t end, const char* tag,
                        std::uint32_t& value) {
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        std::uint16_t field_size = 0;
        if (!field_at(data, begin, end, offset, tag, field_size) ||
            field_size < 4) {
            continue;
        }
        value = read_u32_le(data + offset + 4);
        return true;
    }
    return false;
}

bool read_fng_field(const std::uint8_t* data, std::size_t begin,
                    std::size_t end, const char* tag,
                    const std::uint8_t*& payload, std::uint16_t& size) {
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        if (!field_at(data, begin, end, offset, tag, size)) {
            continue;
        }
        payload = data + offset + 4;
        return true;
    }
    return false;
}

void parse_kd_rect_candidate(const std::uint8_t* bytes, std::size_t size,
                             nfsmw::vita::FngStateRecord& state) {
    if (bytes == nullptr || size < 16) {
        return;
    }
    // Kd is an opcode payload, not a plain rectangle record. Search aligned
    // float quads and keep only plausible logical-canvas dimensions. The raw
    // Scrp/FI fields remain authoritative until the opcode table is complete.
    for (std::size_t offset = 0; offset + 16 <= size; offset += 4) {
        const float x = read_f32_le(bytes + offset + 0);
        const float y = read_f32_le(bytes + offset + 4);
        const float width = read_f32_le(bytes + offset + 8);
        const float height = read_f32_le(bytes + offset + 12);
        if (!finite_layout_value(x) || !finite_layout_value(y) ||
            !finite_layout_value(width) || !finite_layout_value(height) ||
            width <= 0.5f || height <= 0.5f || width > 4096.0f ||
            height > 4096.0f) {
            continue;
        }
        state.x = x;
        state.y = y;
        state.width = width;
        state.height = height;
        state.has_rect_candidate = true;
        return;
    }
}

void parse_fng_fi_words(const std::uint8_t* data, std::size_t begin,
                        std::size_t end, nfsmw::vita::FngStateRecord& state) {
    // FI is a typed opcode payload. Older code only kept its first two words,
    // which lost the remaining arguments used by profile/menu state changes.
    // Preserve every aligned u32 in the bounded record; the first word is the
    // raw visibility/operation mask and the second is its argument.
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        std::uint16_t field_size = 0;
        if (!field_at(data, begin, end, offset, "FI", field_size) ||
            field_size < 4 || (field_size % 4u) != 0) {
            continue;
        }
        const std::size_t remaining_words =
            nfsmw::vita::kMaxFngFiWords - state.fi_word_count;
        const std::size_t word_count = std::min<std::size_t>(
            field_size / 4u, remaining_words);
        for (std::size_t word = 0; word < word_count; ++word) {
            state.fi_words[state.fi_word_count++] =
                read_u32_le(data + offset + 4u + word * 4u);
        }
        if (state.fi_word_count != 0) {
            state.flags = state.fi_words[0];
            state.flag_argument = state.fi_word_count > 1
                ? state.fi_words[1] : 0;
            state.has_flags = true;
            state.visibility_candidate =
                (state.flags & 0x80000000u) == 0;
        }
        offset += 4u + field_size - 1u;
    }
}

void parse_fng_states(const std::uint8_t* data, std::size_t begin,
                      std::size_t end, nfsmw::vita::FngUiSummary& result) {
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        if (!bytes_match(data, end, offset, "Scrp")) {
            continue;
        }
        const std::uint32_t record_size = read_u32_le(data + offset + 4);
        const std::size_t payload = offset + 8;
        if (record_size == 0 || record_size > end - payload) {
            continue;
        }
        if (result.state_count < nfsmw::vita::kMaxFngStates) {
            nfsmw::vita::FngStateRecord& state =
                result.states[result.state_count++];
            state.source_offset = static_cast<std::uint32_t>(offset);
            state.record_size = record_size;
            const std::uint8_t* sh_payload = nullptr;
            std::uint16_t sh_size = 0;
            if (read_fng_field(data, payload, payload + record_size, "Sh",
                               sh_payload, sh_size) && sh_size >= 4) {
                state.target_hash = read_u32_le(sh_payload);
                state.has_target = true;
                if (sh_size >= 16) {
                    state.variant = read_u32_le(sh_payload + sh_size - 4);
                }
            }

            parse_fng_fi_words(data, payload, payload + record_size, state);

            state.has_transition = read_fng_field_u32(
                data, payload, payload + record_size, "To", state.transition);
            const std::uint8_t* kd_payload = nullptr;
            std::uint16_t kd_size = 0;
            if (read_fng_field(data, payload, payload + record_size, "Kd",
                               kd_payload, kd_size)) {
                parse_kd_rect_candidate(kd_payload, kd_size, state);
            }
        }
        offset = payload + record_size - 1;
    }
}

std::uint32_t find_fng_object(const nfsmw::vita::FngUiSummary& result,
                              std::uint32_t id) {
    for (std::size_t i = 0; i < result.object_count; ++i) {
        const nfsmw::vita::FngObject& object = result.objects[i];
        if (object.object_hash == id || object.fob_hash == id ||
            object.node_id == id) {
            return static_cast<std::uint32_t>(i);
        }
    }
    return 0xffffffffu;
}

std::uint32_t find_parent_object(const nfsmw::vita::FngUiSummary& result,
                                 std::uint32_t parent_id) {
    if (parent_id == 0) {
        return 0xffffffffu;
    }
    return find_fng_object(result, parent_id);
}

void resolve_fng_layout(nfsmw::vita::FngUiSummary& result) {
    result.visible_object_count = 0;
    result.hidden_object_count = 0;
    result.layout_bounds_valid = false;
    result.layout_min_x = 0.0f;
    result.layout_min_y = 0.0f;
    result.layout_max_x = 0.0f;
    result.layout_max_y = 0.0f;

    for (std::size_t i = 0; i < result.object_count; ++i) {
        nfsmw::vita::FngObject& object = result.objects[i];
        const bool own_position = object.has_rect &&
            finite_layout_value(object.x) && finite_layout_value(object.y);
        if (!own_position && object.parent_id == 0) {
            continue;
        }
        // Image children in FrontB commonly carry their transform on the
        // parent container and have no SAD record of their own. Start at the
        // child origin and accumulate the parent chain instead of dropping
        // those original resources from the layout.
        object.world_x = own_position ? object.x : 0.0f;
        object.world_y = own_position ? object.y : 0.0f;
        object.world_width = object.has_rect && finite_layout_value(object.width)
            ? object.width : 0.0f;
        object.world_height = object.has_rect && finite_layout_value(object.height)
            ? object.height : 0.0f;
        bool visited[nfsmw::vita::kMaxFngObjects]{};
        std::uint32_t parent_id = object.parent_id;
        for (std::size_t depth = 0; depth < nfsmw::vita::kMaxFngObjects;
             ++depth) {
            const std::uint32_t parent = find_parent_object(result, parent_id);
            if (parent == 0xffffffffu || parent >= result.object_count ||
                visited[parent]) {
                break;
            }
            visited[parent] = true;
            const nfsmw::vita::FngObject& parent_object = result.objects[parent];
            if (parent_object.has_rect &&
                finite_layout_value(parent_object.x) &&
                finite_layout_value(parent_object.y)) {
                object.world_x += parent_object.x;
                object.world_y += parent_object.y;
                object.scale_x *= parent_object.scale_x;
                object.scale_y *= parent_object.scale_y;
            }
            parent_id = parent_object.parent_id;
        }
        // Width/height are not populated for every MW FEng object (labels
        // commonly carry their dimensions in the font/resource). Position
        // and rect validity are therefore reported separately.
        object.has_world_position = true;
        // Most Wanted FEng uses a centered logical origin. Convert the
        // accumulated transform to the 640x480 logical canvas; the Vita
        // renderer will apply its final scale/letterbox transform later.
        object.canvas_x = object.world_x + 320.0f;
        object.canvas_y = object.world_y + 240.0f;
        object.has_world_rect = object.world_width > 0.0f &&
                                object.world_height > 0.0f;

        const float right = object.canvas_x + object.world_width;
        const float bottom = object.canvas_y + object.world_height;
        if (!result.layout_bounds_valid) {
            result.layout_min_x = object.canvas_x;
            result.layout_min_y = object.canvas_y;
            result.layout_max_x = right;
            result.layout_max_y = bottom;
            result.layout_bounds_valid = true;
        } else {
            result.layout_min_x = std::min(result.layout_min_x,
                                           object.canvas_x);
            result.layout_min_y = std::min(result.layout_min_y,
                                           object.canvas_y);
            result.layout_max_x = std::max(result.layout_max_x, right);
            result.layout_max_y = std::max(result.layout_max_y, bottom);
        }
    }
    for (std::size_t i = 0; i < result.state_count; ++i) {
        nfsmw::vita::FngStateRecord& state = result.states[i];
        if (state.has_target) {
            state.object_index = find_fng_object(result, state.target_hash);
        }
    }

    // A FEng object may be controlled by several Scrp records. Keep the
    // aggregate as diagnostic data: it tells the renderer whether an object
    // has a state-controlled visibility candidate without pretending that we
    // have already decoded the complete FI opcode state machine.
    for (std::size_t i = 0; i < result.object_count; ++i) {
        nfsmw::vita::FngObject& object = result.objects[i];
        bool has_state = false;
        bool any_visible = false;
        for (std::size_t state_index = 0;
             state_index < result.state_count; ++state_index) {
            const nfsmw::vita::FngStateRecord& state =
                result.states[state_index];
            if (state.object_index != i || !state.has_flags) {
                continue;
            }
            has_state = true;
            any_visible = any_visible || state.visibility_candidate;
        }
        object.has_state_visibility = has_state;
        object.state_visibility_candidate = any_visible;
        const bool visible = has_state ? any_visible : object.visible_candidate;
        if (visible) {
            ++result.visible_object_count;
        } else {
            ++result.hidden_object_count;
        }
    }
}

void parse_fng_receiver_routes(const std::uint8_t* data, std::size_t size,
                               nfsmw::vita::FngUiSummary& result) {
    for (std::size_t offset = 0; offset + 8 <= size; ++offset) {
        if (!bytes_match(data, size, offset, "MsgR")) {
            continue;
        }
        const std::uint32_t record_size = read_u32_le(data + offset + 4);
        const std::size_t payload = offset + 8;
        if (record_size > size - payload) {
            continue;
        }
        ++result.message_record_count;
        const std::size_t end = payload + record_size;
        std::uint32_t message_hash = 0;
        std::uint32_t receiver_index = 0;
        std::uint32_t receiver_hash = 0;
        bool have_message = false;
        bool have_receiver_index = false;
        bool have_receiver_hash = false;
        for (std::size_t cursor = payload; cursor + 4 <= end;) {
            const char* field_tag = nullptr;
            if (bytes_match(data, end, cursor, "Mi")) {
                field_tag = "Mi";
            } else if (bytes_match(data, end, cursor, "Ri")) {
                field_tag = "Ri";
            } else if (bytes_match(data, end, cursor, "Ru")) {
                field_tag = "Ru";
            } else if (bytes_match(data, end, cursor, "Rt")) {
                field_tag = "Rt";
            }
            if (field_tag == nullptr) {
                ++cursor;
                continue;
            }
            const std::uint16_t field_size = read_u16_le(data + cursor + 2);
            if (field_size > end - (cursor + 4)) {
                ++cursor;
                continue;
            }
            if (field_size >= 4) {
                const std::uint32_t value = read_u32_le(data + cursor + 4);
                if (field_tag[0] == 'M') {
                    message_hash = value;
                    have_message = true;
                } else if (field_tag[1] == 'i') {
                    receiver_index = value;
                    have_receiver_index = true;
                } else if (field_tag[1] == 'u') {
                    receiver_hash = value;
                    have_receiver_hash = true;
                } else if (have_receiver_index && have_receiver_hash &&
                           have_message &&
                           result.receiver_route_count <
                               nfsmw::vita::kMaxFngReceiverRoutes) {
                    nfsmw::vita::FngReceiverRoute& route =
                        result.receiver_routes[result.receiver_route_count++];
                    route.message_hash = message_hash;
                    route.receiver_index = receiver_index;
                    route.receiver_hash = receiver_hash;
                    route.receiver_type = value;
                    have_receiver_index = false;
                    have_receiver_hash = false;
                }
            }
            cursor += 4u + field_size;
        }
        offset = end - 1u;
    }
}

bool parse_fng(const std::uint8_t* data, std::size_t size,
               nfsmw::vita::FngUiSummary& result) {
    if (data == nullptr || size < 8 || !bytes_match(data, size, 0, "FEn")) {
        return false;
    }
    result.fng_bytes = static_cast<std::uint32_t>(size);
    for (std::size_t section = 0; section + 8 <= size; ++section) {
        if (!bytes_match(data, size, section, "Obj") ||
            data[section + 3] != 0xccu) {
            continue;
        }
        const std::uint32_t section_size = read_u32_le(data + section + 4);
        const std::size_t payload = section + 8;
        if (section_size > size - payload) {
            continue;
        }
        const std::size_t section_end = payload + section_size;
        for (std::size_t offset = payload; offset + 16 <= section_end;
             ++offset) {
            if (!bytes_match(data, section_end, offset, "FOb") ||
                !bytes_match(data, section_end, offset + 8, "ObjD")) {
                continue;
            }
            const std::uint32_t object_size = read_u32_le(data + offset + 12);
            const std::size_t object_payload = offset + 16;
            if (object_size > section_end - object_payload) {
                continue;
            }
            if (result.object_count < nfsmw::vita::kMaxFngObjects) {
                nfsmw::vita::FngObject& object =
                    result.objects[result.object_count++];
                object.source_offset = static_cast<std::uint32_t>(offset);
                object.fob_hash = read_u32_le(data + offset + 3);
                parse_fng_object(data, object_payload,
                                 object_payload + object_size, object);
                if (object.type == 2u && object.has_text) {
                    ++result.label_count;
                }
                if (object.type == 1u) {
                    ++result.image_count;
                }
            }
            offset = object_payload + object_size - 1;
        }
        result.main_menu_found = result.object_count > 0;
        parse_fng_states(data, payload, section_end, result);
        resolve_fng_layout(result);
        parse_fng_receiver_routes(data, size, result);
        return result.main_menu_found;
    }
    return false;
}

bool contains_bytes(const std::uint8_t* data, std::size_t size,
                    const char* text) {
    const std::size_t needle = std::strlen(text);
    if (needle == 0 || needle > size) {
        return false;
    }
    for (std::size_t offset = 0; offset + needle <= size; ++offset) {
        if (std::memcmp(data + offset, text, needle) == 0) {
            return true;
        }
    }
    return false;
}

std::uint16_t read_u16_le(const std::uint8_t* bytes) {
    return static_cast<std::uint16_t>(bytes[0]) |
           static_cast<std::uint16_t>(bytes[1] << 8u);
}

bool read_exact_at(SceUID file, std::uint64_t offset, std::uint8_t* bytes,
                   std::size_t count) {
    if (sceIoLseek(file, static_cast<SceOff>(offset), SCE_SEEK_SET) !=
        static_cast<SceOff>(offset)) {
        return false;
    }
    std::size_t completed = 0;
    while (completed < count) {
        const SceSSize read =
            sceIoRead(file, bytes + completed,
                      static_cast<SceSize>(count - completed));
        if (read <= 0) {
            return false;
        }
        completed += static_cast<std::size_t>(read);
    }
    return true;
}

bool read_chunk_header(SceUID file, std::uint64_t file_size,
                       std::uint64_t offset, ChunkHeader& result) {
    if (offset > file_size || file_size - offset < kHeaderSize) {
        return false;
    }
    std::uint8_t bytes[kHeaderSize]{};
    if (!read_exact_at(file, offset, bytes, sizeof(bytes))) {
        return false;
    }
    result.offset = offset;
    result.id = read_u32_le(bytes);
    result.size = read_u32_le(bytes + 4);
    if (result.size > file_size - offset - kHeaderSize) {
        return false;
    }
    result.end = offset + kHeaderSize + result.size;
    return result.end > offset;
}

// PlatformCrib is a standalone geometry container, not a top-level BUN. Its
// BPACK/manifest/payload children still use the ordinary aligned bChunk
// headers. Scan them in bounded windows so the Vita never needs to duplicate
// the complete 11 MiB file just to locate the embedded TPK.
bool find_chunk_in_range(SceUID file, std::uint64_t file_size,
                         std::uint64_t begin, std::uint64_t end,
                         std::uint32_t wanted_id, ChunkHeader& result) {
    if (begin >= end || end > file_size) {
        return false;
    }
    std::uint8_t window[kScanWindow + kHeaderSize]{};
    std::uint64_t block_offset = begin & ~static_cast<std::uint64_t>(3u);
    while (block_offset < end) {
        const std::uint64_t remaining = end - block_offset;
        const std::size_t primary = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, kScanWindow));
        const std::size_t requested = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, primary + kHeaderSize));
        if (!read_exact_at(file, block_offset, window, requested)) {
            return false;
        }
        for (std::size_t local = 0;
             local + kHeaderSize <= requested && local < primary; local += 4u) {
            const std::uint64_t offset = block_offset + local;
            if (offset < begin || offset + kHeaderSize > end) {
                continue;
            }
            const std::uint32_t id = read_u32_le(window + local);
            if (id != wanted_id) {
                continue;
            }
            const std::uint32_t size = read_u32_le(window + local + 4u);
            if (size > end - offset - kHeaderSize) {
                continue;
            }
            result = ChunkHeader{offset, id, size,
                                 offset + kHeaderSize + size};
            return true;
        }
        block_offset += primary;
    }
    return false;
}

bool has_resource_path(const char* text, std::size_t length) {
    bool separator = false;
    bool extension = false;
    for (std::size_t i = 0; i < length; ++i) {
        separator = separator || text[i] == '\\' || text[i] == '/';
        extension = extension || text[i] == '.';
    }
    return separator && extension;
}

void choose_resource_name(SceUID file, const ChunkHeader& entry,
                          BunResourceRecord& resource) {
    if (entry.size == 0 || entry.size > 512) {
        return;
    }
    std::uint8_t bytes[512]{};
    if (!read_exact_at(file, entry.offset + kHeaderSize, bytes, entry.size)) {
        return;
    }

    char candidate[128]{};
    std::size_t candidate_length = 0;
    for (std::size_t i = 0; i < entry.size; ++i) {
        const std::uint8_t byte = bytes[i];
        if (byte >= 0x20 && byte <= 0x7e &&
            candidate_length + 1 < sizeof(candidate)) {
            candidate[candidate_length++] = static_cast<char>(byte);
            continue;
        }
        if (candidate_length >= 4 &&
            has_resource_path(candidate, candidate_length)) {
            std::memcpy(resource.name, candidate, candidate_length);
            resource.name[candidate_length] = '\0';
            return;
        }
        candidate_length = 0;
    }
    if (candidate_length >= 4 &&
        has_resource_path(candidate, candidate_length)) {
        std::memcpy(resource.name, candidate, candidate_length);
        resource.name[candidate_length] = '\0';
    }
}

void scan_bpack_children(SceUID file, const ChunkHeader& root,
                         BunIndexSummary& summary,
                         BunResourceRecord& resource) {
    std::uint8_t window[kScanWindow + kHeaderSize]{};
    std::uint64_t block_offset = root.offset + kHeaderSize;
    while (block_offset < root.end) {
        const std::uint64_t remaining = root.end - block_offset;
        const std::size_t primary = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, kScanWindow));
        const std::size_t requested = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, primary + kHeaderSize));
        if (!read_exact_at(file, block_offset, window, requested)) {
            return;
        }

        for (std::size_t local = 0; local + kHeaderSize <= requested &&
                                    local < primary; local += 4) {
            const std::uint64_t offset = block_offset + local;
            const std::uint32_t id = read_u32_le(window + local);
            const std::uint32_t size = read_u32_le(window + local + 4);
            if (offset > root.end || root.end - offset < kHeaderSize ||
                size > root.end - offset - kHeaderSize) {
                continue;
            }
            const ChunkHeader child{offset, id, size,
                                    offset + kHeaderSize + size};
            if (id == kManifest) {
                ++summary.manifest_count;
            } else if (id == kPayload) {
                ++summary.payload_count;
                if (resource.payload_chunk_offset == 0) {
                    resource.payload_chunk_offset = offset;
                }
            } else if (id == kManifestAsset && resource.name[0] == '\0') {
                choose_resource_name(file, child, resource);
            } else if (id == kPayloadData && resource.data_offset == 0) {
                resource.data_offset = offset + kHeaderSize;
                resource.size = size;
            } else if (id == kTpkTextureInfo &&
                       resource.tpk_metadata_offset == 0) {
                resource.tpk_metadata_offset = offset + kHeaderSize;
                resource.tpk_metadata_size = size;
                resource.tpk_texture_count =
                    static_cast<std::uint32_t>(size / kTpkTextureRecordSize);
            }
        }
        block_offset += primary;
    }
}

std::uint32_t display_rgba(std::uint8_t red, std::uint8_t green,
                           std::uint8_t blue, std::uint8_t alpha) {
    // SCE_DISPLAY_PIXELFORMAT_A8B8G8R8 is stored in memory as R,G,B,A.
    return static_cast<std::uint32_t>(red) |
           (static_cast<std::uint32_t>(green) << 8u) |
           (static_cast<std::uint32_t>(blue) << 16u) |
           (static_cast<std::uint32_t>(alpha) << 24u);
}

std::uint8_t expand_5_to_8(std::uint32_t value) {
    return static_cast<std::uint8_t>((value << 3u) | (value >> 2u));
}

std::uint8_t expand_6_to_8(std::uint32_t value) {
    return static_cast<std::uint8_t>((value << 2u) | (value >> 4u));
}

void decode_dxt3_color_block(const std::uint8_t* block, std::uint32_t* pixels,
                             std::uint32_t width, std::uint32_t height,
                             std::uint32_t block_x, std::uint32_t block_y) {
    const std::uint16_t color0 = read_u16_le(block + 8);
    const std::uint16_t color1 = read_u16_le(block + 10);
    const std::uint8_t r0 = expand_5_to_8((color0 >> 11u) & 0x1fu);
    const std::uint8_t g0 = expand_6_to_8((color0 >> 5u) & 0x3fu);
    const std::uint8_t b0 = expand_5_to_8(color0 & 0x1fu);
    const std::uint8_t r1 = expand_5_to_8((color1 >> 11u) & 0x1fu);
    const std::uint8_t g1 = expand_6_to_8((color1 >> 5u) & 0x3fu);
    const std::uint8_t b1 = expand_5_to_8(color1 & 0x1fu);

    const std::uint8_t red[4] = {
        r0,
        r1,
        static_cast<std::uint8_t>((2u * r0 + r1) / 3u),
        static_cast<std::uint8_t>((r0 + 2u * r1) / 3u),
    };
    const std::uint8_t green[4] = {
        g0,
        g1,
        static_cast<std::uint8_t>((2u * g0 + g1) / 3u),
        static_cast<std::uint8_t>((g0 + 2u * g1) / 3u),
    };
    const std::uint8_t blue[4] = {
        b0,
        b1,
        static_cast<std::uint8_t>((2u * b0 + b1) / 3u),
        static_cast<std::uint8_t>((b0 + 2u * b1) / 3u),
    };
    const std::uint32_t indices = read_u32_le(block + 12);

    for (std::uint32_t y = 0; y < 4; ++y) {
        const std::uint16_t alpha_row = read_u16_le(block + y * 2u);
        for (std::uint32_t x = 0; x < 4; ++x) {
            const std::uint32_t output_x = block_x + x;
            const std::uint32_t output_y = block_y + y;
            if (output_x >= width || output_y >= height) {
                continue;
            }
            const std::uint32_t color_index =
                (indices >> (2u * (4u * y + x))) & 0x3u;
            const std::uint8_t alpha = static_cast<std::uint8_t>(
                ((alpha_row >> (4u * x)) & 0xfu) * 17u);
            pixels[output_y * width + output_x] = display_rgba(
                red[color_index], green[color_index], blue[color_index], alpha);
        }
    }
}

bool decode_dxt3(SceUID file, std::uint64_t image_offset,
                 std::uint32_t image_size, std::uint32_t width,
                 std::uint32_t height, std::uint32_t* pixels,
                 std::size_t pixel_capacity) {
    if (pixels == nullptr || width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > pixel_capacity) {
        return false;
    }
    const std::uint32_t blocks_w = (width + 3u) / 4u;
    const std::uint32_t blocks_h = (height + 3u) / 4u;
    const std::uint64_t required =
        static_cast<std::uint64_t>(blocks_w) * blocks_h * 16u;
    if (required > image_size) {
        return false;
    }

    for (std::uint32_t block_y = 0; block_y < blocks_h; ++block_y) {
        for (std::uint32_t block_x = 0; block_x < blocks_w; ++block_x) {
            const std::uint64_t block_index =
                static_cast<std::uint64_t>(block_y) * blocks_w + block_x;
            std::uint8_t block[16]{};
            if (!read_exact_at(file, image_offset + block_index * 16u,
                               block, sizeof(block))) {
                return false;
            }
            decode_dxt3_color_block(block, pixels, width, height,
                                    block_x * 4u, block_y * 4u);
        }
    }
    return true;
}

bool decode_dxt3_memory(const std::uint8_t* image, std::size_t image_size,
                        std::uint32_t width, std::uint32_t height,
                        std::uint32_t* pixels, std::size_t pixel_capacity) {
    if (image == nullptr || pixels == nullptr || width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > pixel_capacity) {
        return false;
    }
    const std::uint32_t blocks_w = (width + 3u) / 4u;
    const std::uint32_t blocks_h = (height + 3u) / 4u;
    const std::uint64_t required =
        static_cast<std::uint64_t>(blocks_w) * blocks_h * 16u;
    if (required > image_size) {
        return false;
    }
    for (std::uint32_t block_y = 0; block_y < blocks_h; ++block_y) {
        for (std::uint32_t block_x = 0; block_x < blocks_w; ++block_x) {
            const std::uint64_t block_index =
                static_cast<std::uint64_t>(block_y) * blocks_w + block_x;
            decode_dxt3_color_block(
                image + block_index * 16u, pixels, width, height,
                block_x * 4u, block_y * 4u);
        }
    }
    return true;
}

void decode_dxt1_color_block(const std::uint8_t* block, std::uint32_t* pixels,
                             std::uint32_t width, std::uint32_t height,
                             std::uint32_t block_x, std::uint32_t block_y) {
    const std::uint16_t color0 = read_u16_le(block);
    const std::uint16_t color1 = read_u16_le(block + 2u);
    const std::uint8_t r0 = expand_5_to_8((color0 >> 11u) & 0x1fu);
    const std::uint8_t g0 = expand_6_to_8((color0 >> 5u) & 0x3fu);
    const std::uint8_t b0 = expand_5_to_8(color0 & 0x1fu);
    const std::uint8_t r1 = expand_5_to_8((color1 >> 11u) & 0x1fu);
    const std::uint8_t g1 = expand_6_to_8((color1 >> 5u) & 0x3fu);
    const std::uint8_t b1 = expand_5_to_8(color1 & 0x1fu);
    const std::uint32_t indices = read_u32_le(block + 4u);

    const std::uint8_t red[4] = {
        r0, r1,
        static_cast<std::uint8_t>((2u * r0 + r1) / 3u),
        static_cast<std::uint8_t>((r0 + 2u * r1) / 3u),
    };
    const std::uint8_t green[4] = {
        g0, g1,
        static_cast<std::uint8_t>((2u * g0 + g1) / 3u),
        static_cast<std::uint8_t>((g0 + 2u * g1) / 3u),
    };
    const std::uint8_t blue[4] = {
        b0, b1,
        static_cast<std::uint8_t>((2u * b0 + b1) / 3u),
        static_cast<std::uint8_t>((b0 + 2u * b1) / 3u),
    };

    for (std::uint32_t y = 0; y < 4u; ++y) {
        for (std::uint32_t x = 0; x < 4u; ++x) {
            const std::uint32_t output_x = block_x + x;
            const std::uint32_t output_y = block_y + y;
            if (output_x >= width || output_y >= height) {
                continue;
            }
            const std::uint32_t index =
                (indices >> (2u * (4u * y + x))) & 0x3u;
            pixels[output_y * width + output_x] = display_rgba(
                red[index], green[index], blue[index], 255u);
        }
    }
}

bool decode_dxt1_memory(const std::uint8_t* image, std::size_t image_size,
                        std::uint32_t width, std::uint32_t height,
                        std::uint32_t* pixels, std::size_t pixel_capacity) {
    if (image == nullptr || pixels == nullptr || width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > pixel_capacity) {
        return false;
    }
    const std::uint32_t blocks_w = (width + 3u) / 4u;
    const std::uint32_t blocks_h = (height + 3u) / 4u;
    const std::uint64_t required =
        static_cast<std::uint64_t>(blocks_w) * blocks_h * 8u;
    if (required > image_size) {
        return false;
    }
    for (std::uint32_t block_y = 0; block_y < blocks_h; ++block_y) {
        for (std::uint32_t block_x = 0; block_x < blocks_w; ++block_x) {
            const std::size_t block_index =
                (static_cast<std::size_t>(block_y) * blocks_w + block_x) * 8u;
            decode_dxt1_color_block(image + block_index, pixels, width, height,
                                    block_x * 4u, block_y * 4u);
        }
    }
    return true;
}

std::uint64_t find_tpk_data_start(SceUID file, std::uint64_t data_offset,
                                  std::uint32_t data_size) {
    constexpr std::size_t kPrefixCapacity = 0x400;
    const std::size_t requested = std::min<std::size_t>(
        kPrefixCapacity, static_cast<std::size_t>(data_size));
    if (requested == 0) {
        return data_offset;
    }
    std::uint8_t prefix[kPrefixCapacity]{};
    if (!read_exact_at(file, data_offset, prefix, requested)) {
        return data_offset;
    }

    // TPK data children begin with repeated 0x1111 alignment words. The
    // texture placements in the metadata are relative to the first byte
    // after this padding, not to the BUN's 33320002 payload header.
    std::size_t padding = 0;
    while (padding + 1 < requested && prefix[padding] == 0x11u &&
           prefix[padding + 1] == 0x11u) {
        padding += 2;
    }
    return data_offset + padding;
}

bool decode_raw_rgba(SceUID file, std::uint64_t image_offset,
                     std::uint32_t image_size, std::uint32_t width,
                     std::uint32_t height, std::uint32_t* pixels,
                     std::size_t pixel_capacity) {
    const std::uint64_t pixel_count =
        static_cast<std::uint64_t>(width) * height;
    if (pixels == nullptr || width == 0 || height == 0 ||
        pixel_count > pixel_capacity || pixel_count * 4u > image_size) {
        return false;
    }

    std::uint8_t row[2048]{};
    const std::size_t row_bytes = static_cast<std::size_t>(width) * 4u;
    if (row_bytes > sizeof(row)) {
        return false;
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        if (!read_exact_at(file, image_offset +
                                      static_cast<std::uint64_t>(y) * row_bytes,
                           row, row_bytes)) {
            return false;
        }
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t source = static_cast<std::size_t>(x) * 4u;
            pixels[y * width + x] = display_rgba(
                row[source], row[source + 1], row[source + 2],
                row[source + 3]);
        }
    }
    return true;
}

std::uint32_t fnv1a(const std::uint8_t* bytes, std::size_t count) {
    std::uint32_t hash = 2166136261u;
    for (std::size_t i = 0; i < count; ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

bool is_safe_relative_path(const char* path) {
    if (path == nullptr || path[0] == '\0' || path[0] == '/' ||
        path[0] == '\\' || std::strstr(path, "..") != nullptr ||
        std::strchr(path, ':') != nullptr) {
        return false;
    }
    return true;
}

bool make_data_path(const char* root, const char* relative_path,
                    char* output, std::size_t output_capacity) {
    const std::size_t root_length = std::strlen(root);
    const std::size_t relative_length = std::strlen(relative_path);
    if (root_length + relative_length + 1 > output_capacity) {
        return false;
    }

    std::memcpy(output, root, root_length);
    for (std::size_t i = 0; i < relative_length; ++i) {
        const char value = relative_path[i];
        output[root_length + i] = value == '\\' ? '/' : value;
    }
    output[root_length + relative_length] = '\0';
    return true;
}

bool data_file_exists(const char* path) {
    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return false;
    }
    sceIoClose(file);
    return true;
}

bool contains_ascii(SceUID file, std::uint64_t file_size,
                    const char* resource_name) {
    if (resource_name == nullptr) {
        return false;
    }
    const std::size_t needle_size = std::strlen(resource_name);
    if (needle_size == 0 || needle_size >= kAsciiNeedleCapacity) {
        return false;
    }

    std::uint8_t window[kAsciiScanWindow + kAsciiNeedleCapacity]{};
    std::size_t carry = 0;
    std::uint64_t offset = 0;
    while (offset < file_size) {
        const std::size_t requested = static_cast<std::size_t>(std::min<
            std::uint64_t>(kAsciiScanWindow, file_size - offset));
        if (!read_exact_at(file, offset, window + carry, requested)) {
            return false;
        }

        const std::size_t available = carry + requested;
        for (std::size_t i = 0; i + needle_size <= available; ++i) {
            if (std::memcmp(window + i, resource_name, needle_size) == 0) {
                return true;
            }
        }

        const std::size_t next_carry = std::min<std::size_t>(
            needle_size - 1, available);
        if (next_carry > 0) {
            std::memmove(window, window + available - next_carry,
                         next_carry);
        }
        carry = next_carry;
        offset += requested;
    }
    return false;
}

} // namespace

LanguageCatalog read_language_catalog() {
    return read_language_catalog_impl();
}

bool select_language(std::uint32_t index) {
    return select_language_impl(index);
}

bool resolve_data_path(const char* relative_path, char* resolved_path,
                       std::size_t resolved_capacity) {
    if (resolved_path == nullptr || resolved_capacity == 0 ||
        !is_safe_relative_path(relative_path)) {
        return false;
    }
    resolved_path[0] = '\0';

    char candidate[256]{};
    const char* roots[] = {kExternalDataRoot, kAppDataRoot};
    for (const char* root : roots) {
        if (!make_data_path(root, relative_path, candidate,
                            sizeof(candidate)) ||
            !data_file_exists(candidate)) {
            continue;
        }
        const std::size_t length = std::strlen(candidate);
        if (length + 1 > resolved_capacity) {
            return false;
        }
        std::memcpy(resolved_path, candidate, length + 1);
        return true;
    }
    return false;
}

bool contains_ascii_resource(const char* path, const char* resource_name) {
    if (path == nullptr || resource_name == nullptr) {
        return false;
    }
    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return false;
    }
    const SceOff end = sceIoLseek(file, 0, SCE_SEEK_END);
    const bool found = end >= 0 && contains_ascii(
        file, static_cast<std::uint64_t>(end), resource_name);
    sceIoClose(file);
    return found;
}

ReadProbe read_prefix(const char* path, std::uint8_t* buffer,
                      std::size_t capacity) {
    ReadProbe result;
    if (path == nullptr || buffer == nullptr || capacity == 0) {
        return result;
    }

    const std::size_t requested =
        std::min<std::size_t>(capacity, static_cast<std::size_t>(0x1000));
    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return result;
    }
    result.opened = true;

    const SceSSize read =
        sceIoRead(file, buffer, static_cast<SceSize>(requested));
    sceIoClose(file);
    if (read < 0) {
        return result;
    }

    result.read_ok = true;
    result.bytes_read = static_cast<std::size_t>(read);
    result.checksum = fnv1a(buffer, result.bytes_read);
    return result;
}

BunIndexSummary scan_bun_index(const char* path) {
    BunIndexSummary summary;
    if (path == nullptr) {
        return summary;
    }

    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return summary;
    }
    const SceOff end = sceIoLseek(file, 0, SCE_SEEK_END);
    if (end < static_cast<SceOff>(kHeaderSize)) {
        sceIoClose(file);
        return summary;
    }
    summary.file_size = static_cast<std::uint64_t>(end);

    std::uint64_t offset = 0;
    while (offset + kHeaderSize <= summary.file_size) {
        ChunkHeader chunk;
        if (!read_chunk_header(file, summary.file_size, offset, chunk)) {
            sceIoClose(file);
            return summary;
        }
        ++summary.top_level_chunks;
        if (chunk.id == kBpack) {
            ++summary.bpack_count;
            if (summary.resource_count < kMaxBunResources) {
                BunResourceRecord resource;
                resource.root_offset = chunk.offset;
                scan_bpack_children(file, chunk, summary, resource);
                if (resource.name[0] != '\0' && resource.data_offset != 0) {
                    summary.resources[summary.resource_count++] = resource;
                }
            }
        }
        offset = chunk.end;
    }

    summary.read_ok = offset == summary.file_size;
    sceIoClose(file);
    return summary;
}

TpkTextureProbe read_global_texture(const char* bun_path,
                                    std::uint32_t resource_index,
                                    std::uint32_t texture_index,
                                    std::uint32_t* pixels,
                                    std::size_t pixel_capacity) {
    TpkTextureProbe result;
    const BunIndexSummary index = scan_bun_index(bun_path);
    if (!index.read_ok || resource_index >= index.resource_count) {
        return result;
    }
    const BunResourceRecord& resource = index.resources[resource_index];
    result.read_ok = resource.data_offset != 0 &&
                     resource.tpk_metadata_offset != 0;
    result.texture_count = resource.tpk_texture_count;
    result.texture_index = texture_index;
    if (!result.read_ok || texture_index >= result.texture_count) {
        return result;
    }

    const SceUID file = sceIoOpen(bun_path, SCE_O_RDONLY, 0);
    if (file < 0) {
        result.read_ok = false;
        return result;
    }

    std::uint8_t record[kTpkTextureRecordSize]{};
    const std::uint64_t record_offset =
        resource.tpk_metadata_offset +
        static_cast<std::uint64_t>(texture_index) * kTpkTextureRecordSize;
    const bool metadata_read =
        resource.tpk_metadata_size >=
            static_cast<std::uint32_t>((texture_index + 1u) *
                                       kTpkTextureRecordSize) &&
        read_exact_at(file, record_offset, record, sizeof(record));
    if (!metadata_read) {
        sceIoClose(file);
        return result;
    }

    result.metadata_ok = true;
    for (std::size_t i = 0; i < sizeof(result.name) - 1; ++i) {
        const std::uint8_t value = record[kTpkNameOffset + i];
        if (value == 0 || value < 0x20 || value > 0x7e) {
            break;
        }
        result.name[i] = static_cast<char>(value);
    }
    result.image_offset = read_u32_le(record + kTpkImageOffset);
    result.image_size = read_u32_le(record + kTpkImageSizeOffset);
    result.base_image_size = read_u32_le(record + kTpkBaseImageSizeOffset);
    result.width = read_u16_le(record + kTpkWidthOffset);
    result.height = read_u16_le(record + kTpkHeightOffset);
    result.compression = record[kTpkCompressionOffset];
    result.mipmap_levels = record[kTpkMipMapOffset];

    const std::uint64_t data_start = find_tpk_data_start(
        file, resource.data_offset, resource.size);
    const std::uint64_t data_padding = data_start - resource.data_offset;
    const std::uint64_t data_size = resource.size >= data_padding
                                         ? resource.size - data_padding
                                         : 0;
    if (pixels == nullptr || result.width == 0 || result.height == 0 ||
        data_size == 0) {
        sceIoClose(file);
        return result;
    }

    // TEXTURES.BIN stores its TPK payload as JDLZ after the alignment words.
    // Decode that payload once, then use the same texture metadata offsets as
    // the uncompressed GlobalB path.
    std::uint8_t data_prefix[16]{};
    const bool has_prefix = read_exact_at(
        file, data_start, data_prefix, sizeof(data_prefix));
    const bool is_jdlz = has_prefix && bytes_match(
        data_prefix, sizeof(data_prefix), 0, "JDLZ") &&
        data_prefix[4] == 0x02u && data_prefix[5] == 0x10u;
    if (is_jdlz) {
        const std::uint64_t compressed_size =
            static_cast<std::uint64_t>(resource.size) - data_padding;
        if (compressed_size > kCarTpkCompressedCapacity ||
            !read_exact_at(file, data_start, car_tpk_compressed,
                           static_cast<std::size_t>(compressed_size))) {
            sceIoClose(file);
            return result;
        }
        // The resource may contain alignment/trailing bytes after the JDLZ
        // stream. Use the compressed size from the JDLZ header as the exact
        // input range, just like the PC tools do.
        const std::uint32_t declared_compressed_size =
            read_u32_le(car_tpk_compressed + 12);
        if (declared_compressed_size < 16u ||
            declared_compressed_size > compressed_size) {
            sceIoClose(file);
            return result;
        }
        std::size_t expanded_size = 0;
        if (!decompress_jdlz_buffer(
                car_tpk_compressed, declared_compressed_size,
                car_tpk_expanded, kCarTpkExpandedCapacity, expanded_size) ||
            static_cast<std::uint64_t>(result.image_offset) +
                    result.image_size > expanded_size) {
            sceIoClose(file);
            return result;
        }
        const std::uint8_t* image = car_tpk_expanded + result.image_offset;
        const std::uint64_t pixel_count =
            static_cast<std::uint64_t>(result.width) * result.height;
        const std::uint64_t dxt1_size =
            static_cast<std::uint64_t>((result.width + 3u) / 4u) *
            ((result.height + 3u) / 4u) * 8u;
        if (result.compression == 0x24u) {
            result.texture_ok = decode_dxt3_memory(
                image, result.image_size, result.width, result.height,
                pixels, pixel_capacity);
        } else if (result.compression == 0x20u &&
                   pixel_count <= pixel_capacity &&
                   pixel_count * 4u <= result.image_size) {
            std::memcpy(pixels, image, static_cast<std::size_t>(pixel_count * 4u));
            result.texture_ok = true;
        } else if (result.image_size == dxt1_size) {
            result.texture_ok = decode_dxt1_memory(
                image, result.image_size, result.width, result.height,
                pixels, pixel_capacity);
        }
    } else if (static_cast<std::uint64_t>(result.image_offset) +
                   result.image_size > data_size) {
        // For an uncompressed TPK the image range is relative to the payload
        // after its alignment bytes. Reject malformed metadata before issuing
        // a Vita I/O read outside that payload.
        sceIoClose(file);
        return result;
    } else if (result.compression == 0x20u) {
        result.texture_ok = decode_raw_rgba(
            file, data_start + result.image_offset, result.image_size,
            result.width, result.height, pixels, pixel_capacity);
    } else if (result.compression == 0x24u) {
        result.texture_ok = decode_dxt3(
            file, data_start + result.image_offset,
            result.image_size, result.width, result.height, pixels,
            pixel_capacity);
    } else {
        const std::uint64_t dxt1_size =
            static_cast<std::uint64_t>((result.width + 3u) / 4u) *
            ((result.height + 3u) / 4u) * 8u;
        if (result.image_size == dxt1_size &&
            result.image_size <= kCarTpkCompressedCapacity &&
            read_exact_at(file, data_start + result.image_offset,
                          car_tpk_compressed, result.image_size)) {
            result.texture_ok = decode_dxt1_memory(
                car_tpk_compressed, result.image_size, result.width,
                result.height, pixels, pixel_capacity);
        }
    }
    sceIoClose(file);
    return result;
}

TpkTextureProbe read_vehicle_texture(const char* path,
                                     const char* preferred_name,
                                     std::uint32_t* pixels,
                                     std::size_t pixel_capacity) {
    TpkTextureProbe result;
    if (path == nullptr || path[0] == '\0' || pixels == nullptr) {
        return result;
    }

    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return result;
    }
    const SceOff file_end = sceIoLseek(file, 0, SCE_SEEK_END);
    if (file_end <= 0 || static_cast<std::uint64_t>(file_end) >
                              kCarTpkCompressedCapacity) {
        sceIoClose(file);
        return result;
    }
    const std::size_t file_size = static_cast<std::size_t>(file_end);
    if (!read_exact_at(file, 0, car_tpk_compressed, file_size)) {
        sceIoClose(file);
        return result;
    }

    struct VehicleTextureCandidate {
        bool valid = false;
        std::size_t compressed_offset = 0;
        std::size_t compressed_size = 0;
        TpkTextureProbe probe{};
    };
    VehicleTextureCandidate first{};
    VehicleTextureCandidate preferred{};
    std::uint32_t valid_count = 0;

    // A vehicle TEXTURES.BIN is a BPACK whose payload is a sequence of JDLZ
    // streams. Each stream expands to one image followed by its 0x7c-byte
    // TPK record (the record starts at expanded_size - 0x9c). It does not
    // contain the 33310004 metadata chunk used by GLOBALB.BUN, which is why
    // the old read_global_texture() path reported metadata=0 for the BMW.
    for (std::size_t offset = 0; offset + 16u <= file_size; ++offset) {
        if (!bytes_match(car_tpk_compressed, file_size, offset, "JDLZ") ||
            car_tpk_compressed[offset + 4u] != 0x02u ||
            car_tpk_compressed[offset + 5u] != 0x10u) {
            continue;
        }
        const std::uint32_t compressed_size = read_u32_le(
            car_tpk_compressed + offset + 12u);
        if (compressed_size < 16u || compressed_size > file_size - offset) {
            continue;
        }
        std::size_t expanded_size = 0;
        if (!decompress_jdlz_buffer(
                car_tpk_compressed + offset, compressed_size,
                car_tpk_expanded, kCarTpkExpandedCapacity, expanded_size) ||
            expanded_size < kStandaloneTpkRecordSize + 0x20u) {
            continue;
        }

        const std::size_t record_offset =
            expanded_size - kStandaloneTpkRecordSize - 0x20u;
        const std::uint8_t* record = car_tpk_expanded + record_offset;
        char name[25]{};
        for (std::size_t index = 0; index + 1u < sizeof(name); ++index) {
            const std::uint8_t value = record[kStandaloneTpkNameOffset + index];
            if (value == 0 || value < 0x20u || value > 0x7eu) {
                break;
            }
            name[index] = static_cast<char>(value);
        }
        if (name[0] == '\0') {
            continue;
        }

        VehicleTextureCandidate candidate;
        candidate.valid = true;
        candidate.compressed_offset = offset;
        candidate.compressed_size = compressed_size;
        candidate.probe.read_ok = true;
        candidate.probe.metadata_ok = true;
        candidate.probe.texture_count = valid_count + 1u;
        candidate.probe.texture_index = valid_count++;
        std::memcpy(candidate.probe.name, name, sizeof(candidate.probe.name));
        candidate.probe.image_offset = read_u32_le(
            record + kStandaloneTpkImageOffset);
        candidate.probe.image_size = read_u32_le(
            record + kStandaloneTpkImageSizeOffset);
        candidate.probe.base_image_size = read_u32_le(
            record + kStandaloneTpkImageSizeOffset + 0x08u);
        candidate.probe.width = read_u16_le(record + kStandaloneTpkWidthOffset);
        candidate.probe.height = read_u16_le(record + kStandaloneTpkHeightOffset);
        candidate.probe.compression = record[kTpkCompressionOffset];
        candidate.probe.mipmap_levels = record[kTpkMipMapOffset];

        const std::uint64_t block_count =
            static_cast<std::uint64_t>((candidate.probe.width + 3u) / 4u) *
            ((candidate.probe.height + 3u) / 4u);
        const std::uint64_t dxt1_size = block_count * 8u;
        const std::uint64_t dxt3_size = block_count * 16u;
        const bool valid_dimensions = candidate.probe.width != 0u &&
            candidate.probe.height != 0u && candidate.probe.width <= 2048u &&
            candidate.probe.height <= 2048u;
        const bool valid_image = candidate.probe.image_size != 0u &&
            candidate.probe.image_size <= record_offset &&
            (candidate.probe.image_size == dxt1_size ||
             candidate.probe.image_size == dxt3_size ||
             candidate.probe.image_size >=
                 static_cast<std::uint64_t>(candidate.probe.width) *
                     candidate.probe.height * 4u);
        if (!valid_dimensions || !valid_image) {
            continue;
        }
        if (!first.valid) {
            first = candidate;
        }
        if (preferred_name != nullptr &&
            ascii_contains_ignore_case(candidate.probe.name, preferred_name) &&
            !preferred.valid) {
            preferred = candidate;
        }
    }

    const VehicleTextureCandidate selected = preferred.valid ? preferred : first;
    if (!selected.valid || selected.compressed_offset + selected.compressed_size >
                               file_size) {
        sceIoClose(file);
        return result;
    }
    result = selected.probe;

    std::size_t expanded_size = 0;
    if (!decompress_jdlz_buffer(
            car_tpk_compressed + selected.compressed_offset,
            selected.compressed_size, car_tpk_expanded,
            kCarTpkExpandedCapacity, expanded_size)) {
        sceIoClose(file);
        return result;
    }
    const std::uint64_t block_count =
        static_cast<std::uint64_t>((result.width + 3u) / 4u) *
        ((result.height + 3u) / 4u);
    const std::uint64_t dxt1_size = block_count * 8u;
    const std::uint64_t dxt3_size = block_count * 16u;
    if (result.image_size > expanded_size ||
        static_cast<std::uint64_t>(result.width) * result.height >
            pixel_capacity) {
        sceIoClose(file);
        return result;
    }
    const bool use_dxt3 = result.compression == 0x24u ||
        result.image_size == dxt3_size;
    if (use_dxt3 && result.image_size >= dxt3_size) {
        result.texture_ok = decode_dxt3_memory(
            car_tpk_expanded, result.image_size, result.width, result.height,
            pixels, pixel_capacity);
    } else if (!use_dxt3 && result.image_size >= dxt1_size) {
        result.texture_ok = decode_dxt1_memory(
            car_tpk_expanded, result.image_size, result.width, result.height,
            pixels, pixel_capacity);
    }
    sceIoClose(file);
    return result;
}

TpkTextureProbe read_frontend_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity) {
    TpkTextureProbe result;
    if (texture_name == nullptr || texture_name[0] == '\0') {
        return result;
    }

    if (!frontend_loaded) {
        char frontend_path[128]{};
        if (!resolve_data_path("FRONTEND/FrontB.lzc", frontend_path,
                               sizeof(frontend_path))) {
            return result;
        }
        const SceUID file = sceIoOpen(frontend_path, SCE_O_RDONLY, 0);
        if (file < 0) {
            return result;
        }
        const SceOff file_end = sceIoLseek(file, 0, SCE_SEEK_END);
        if (file_end <= 0 || static_cast<std::uint64_t>(file_end) >
                                 kFrontendCompressedCapacity) {
            sceIoClose(file);
            return result;
        }
        const std::size_t compressed_size = static_cast<std::size_t>(file_end);
        if (!read_exact_at(file, 0, frontend_compressed, compressed_size)) {
            sceIoClose(file);
            return result;
        }
        sceIoClose(file);

        if (!decompress_jdlz_buffer(frontend_compressed, compressed_size,
                                    frontend_expanded,
                                    kFrontendExpandedCapacity,
                                    frontend_expanded_size)) {
            frontend_expanded_size = 0;
            return result;
        }
        frontend_loaded = true;
    }
    const std::size_t expanded_size = frontend_expanded_size;

    // FrontB contains a bChunk BPACK with a 33310004 texture metadata child
    // and a 33320002 payload child. The metadata records are the same 0x7c
    // records used by GlobalMessageTextures.tpk.
    constexpr std::size_t kTextureRecordSize = 0x7c;
    constexpr std::size_t kTextureNameOffset = 0x0c;
    constexpr std::size_t kTextureImageOffset = 0x30;
    constexpr std::size_t kTextureImageSizeOffset = 0x38;
    constexpr std::size_t kTextureBaseImageSizeOffset = 0x40;
    constexpr std::size_t kTextureWidthOffset = 0x44;
    constexpr std::size_t kTextureHeightOffset = 0x46;
    constexpr std::size_t kTextureCompressionOffset = 0x4a;
    constexpr std::size_t kTextureMipmapOffset = 0x4e;

    const std::uint8_t* data = frontend_expanded;
    for (std::size_t root = 0; root + 8 <= expanded_size; root += 4) {
        if (read_u32_le(data + root) != kBpack) {
            continue;
        }
        const std::uint32_t root_size = read_u32_le(data + root + 4);
        const std::size_t root_payload = root + 8;
        if (root_size > expanded_size - root_payload) {
            continue;
        }
        const std::size_t root_end = root_payload + root_size;
        std::size_t manifest_payload = 0;
        std::size_t manifest_end = 0;
        std::size_t payload_payload = 0;
        std::size_t payload_end = 0;
        for (std::size_t child = root_payload; child + 8 <= root_end;
             child += 4) {
            const std::uint32_t id = read_u32_le(data + child);
            const std::uint32_t size = read_u32_le(data + child + 4);
            const std::size_t child_payload = child + 8;
            if (size > root_end - child_payload) {
                continue;
            }
            if (id == kManifest) {
                manifest_payload = child_payload;
                manifest_end = child_payload + size;
            } else if (id == kPayload) {
                payload_payload = child_payload;
                payload_end = child_payload + size;
            }
        }
        if (manifest_payload == 0 || payload_payload == 0) {
            continue;
        }

        std::size_t metadata_payload = 0;
        std::size_t metadata_end = 0;
        for (std::size_t child = manifest_payload;
             child + 8 <= manifest_end; child += 4) {
            const std::uint32_t id = read_u32_le(data + child);
            const std::uint32_t size = read_u32_le(data + child + 4);
            const std::size_t child_payload = child + 8;
            if (size > manifest_end - child_payload) {
                continue;
            }
            if (id == kTpkTextureInfo) {
                metadata_payload = child_payload;
                metadata_end = child_payload + size;
                break;
            }
        }
        if (metadata_payload == 0 || metadata_end - metadata_payload <
                                      kTextureRecordSize) {
            continue;
        }

        std::size_t data_payload = 0;
        std::size_t data_end = 0;
        for (std::size_t child = payload_payload; child + 8 <= payload_end;
             child += 4) {
            const std::uint32_t id = read_u32_le(data + child);
            const std::uint32_t size = read_u32_le(data + child + 4);
            const std::size_t child_payload = child + 8;
            if (size > payload_end - child_payload) {
                continue;
            }
            if (id == kPayloadData) {
                data_payload = child_payload;
                data_end = child_payload + size;
                break;
            }
        }
        if (data_payload == 0 || data_end <= data_payload) {
            continue;
        }

        const std::size_t texture_count =
            (metadata_end - metadata_payload) / kTextureRecordSize;
        for (std::size_t index = 0; index < texture_count; ++index) {
            const std::size_t record =
                metadata_payload + index * kTextureRecordSize;
            char name[25]{};
            for (std::size_t i = 0; i < sizeof(name) - 1; ++i) {
                const std::uint8_t value = data[record + kTextureNameOffset + i];
                if (value == 0 || value < 0x20u || value > 0x7eu) {
                    break;
                }
                name[i] = static_cast<char>(value);
            }
            if (!ascii_equal_ignore_case(name, texture_name)) {
                continue;
            }

            result.read_ok = true;
            result.metadata_ok = true;
            result.texture_count = static_cast<std::uint32_t>(texture_count);
            result.texture_index = static_cast<std::uint32_t>(index);
            std::memcpy(result.name, name, sizeof(result.name));
            result.image_offset = read_u32_le(
                data + record + kTextureImageOffset);
            result.image_size = read_u32_le(
                data + record + kTextureImageSizeOffset);
            result.base_image_size = read_u32_le(
                data + record + kTextureBaseImageSizeOffset);
            result.width = read_u16_le(data + record + kTextureWidthOffset);
            result.height = read_u16_le(data + record + kTextureHeightOffset);
            result.compression = data[record + kTextureCompressionOffset];
            result.mipmap_levels = data[record + kTextureMipmapOffset];

            std::size_t padding = 0;
            while (data_payload + padding + 1 < data_end &&
                   data[data_payload + padding] == 0x11u &&
                   data[data_payload + padding + 1] == 0x11u) {
                padding += 2;
            }
            const std::size_t image_begin = data_payload + padding +
                                             result.image_offset;
            if (image_begin < data_payload || image_begin > data_end ||
                result.image_size > data_end - image_begin) {
                return result;
            }
            const std::uint64_t block_count =
                static_cast<std::uint64_t>((result.width + 3u) / 4u) *
                ((result.height + 3u) / 4u);
            const std::uint64_t dxt1_size = block_count * 8u;
            const std::uint64_t rgba_size =
                static_cast<std::uint64_t>(result.width) * result.height * 4u;
            if (result.compression == 0x24u) {
                result.texture_ok = decode_dxt3_memory(
                    data + image_begin, result.image_size, result.width,
                    result.height, pixels, pixel_capacity);
            } else if (result.compression == 0x20u &&
                       rgba_size <= result.image_size) {
                result.texture_ok = result.width != 0u &&
                    result.height != 0u &&
                    rgba_size <=
                        static_cast<std::uint64_t>(pixel_capacity) * 4u;
                if (result.texture_ok) {
                    std::memcpy(
                        pixels, data + image_begin,
                        static_cast<std::size_t>(rgba_size));
                }
            } else if (result.image_size == dxt1_size) {
                // FrontB contains both DXT3 and DXT1 records. The previous
                // reader accepted only DXT3, which made original BasePoly,
                // BaseStripe and several FNG decorations appear missing.
                result.texture_ok = decode_dxt1_memory(
                    data + image_begin, result.image_size, result.width,
                    result.height, pixels, pixel_capacity);
            }
            return result;
        }
    }
    return result;
}

TpkTextureProbe read_world_texture(const char* world_path,
                                   const char* texture_name,
                                   std::uint32_t* pixels,
                                   std::size_t pixel_capacity) {
    TpkTextureProbe result;
    if (world_path == nullptr || world_path[0] == '\0' ||
        texture_name == nullptr || texture_name[0] == '\0' ||
        pixels == nullptr) {
        return result;
    }

    char platform_path[128]{};
    if (!resolve_data_path(world_path,
                           platform_path, sizeof(platform_path))) {
        return result;
    }
    const SceUID file = sceIoOpen(platform_path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return result;
    }
    const SceOff file_end = sceIoLseek(file, 0, SCE_SEEK_END);
    if (file_end <= 0) {
        sceIoClose(file);
        return result;
    }
    const std::uint64_t file_size = static_cast<std::uint64_t>(file_end);

    // World BIN files have a hierarchical scene header at offset zero. The
    // value at 0x88 points to a zero/padding marker immediately before the
    // embedded BPACK that owns the world's TPK. It is not a file size and it
    // is not an offset into GLOBALB.BUN.
    std::uint8_t world_header[0x90]{};
    if (file_size < sizeof(world_header) ||
        !read_exact_at(file, 0, world_header, sizeof(world_header))) {
        sceIoClose(file);
        return result;
    }
    std::uint64_t embedded_offset = read_u32_le(world_header + 0x88u);
    if (embedded_offset >= file_size) {
        sceIoClose(file);
        return result;
    }
    while (embedded_offset + kHeaderSize <= file_size) {
        std::uint8_t header[8]{};
        if (!read_exact_at(file, embedded_offset, header, sizeof(header))) {
            sceIoClose(file);
            return result;
        }
        const std::uint32_t tag = read_u32_le(header);
        const std::uint32_t size = read_u32_le(header + 4u);
        if (tag != 0u) {
            break;
        }
        // Only skip bounded zero chunks. A random zero area must not turn
        // into an unchecked walk through a multi-megabyte world asset.
        if (size >= 0x1000u ||
            embedded_offset + kHeaderSize + size > file_size) {
            sceIoClose(file);
            return result;
        }
        embedded_offset += kHeaderSize + size;
    }

    // A world BIN can contain several sibling BPACKs. The first one is often
    // the large environment atlas, while the requested scene texture may be
    // stored in a later BPACK. The previous reader inspected only the first
    // root, so PlatformCrib loaded its geometry but always reported missing
    // INDUSTRIAL_SCENE/FLOOR1 textures.
    std::uint64_t search_offset = embedded_offset;
    const std::size_t requested_name_length = std::strlen(texture_name);
    while (search_offset + kHeaderSize <= file_size) {
        ChunkHeader root;
        if (!find_chunk_in_range(file, file_size, search_offset, file_size,
                                 kBpack, root)) {
            break;
        }

        ChunkHeader manifest;
        ChunkHeader payload;
        ChunkHeader texture_info;
        ChunkHeader payload_data;
        const bool found =
            find_chunk_in_range(file, file_size, root.offset + kHeaderSize,
                                root.end, kManifest, manifest) &&
            find_chunk_in_range(file, file_size, root.offset + kHeaderSize,
                                root.end, kPayload, payload) &&
            find_chunk_in_range(file, file_size, manifest.offset + kHeaderSize,
                                manifest.end, kTpkTextureInfo, texture_info) &&
            find_chunk_in_range(file, file_size, payload.offset + kHeaderSize,
                                payload.end, kPayloadData, payload_data);
        if (!found || texture_info.size == 0 ||
            texture_info.size > kStandaloneTpkMaxMetadata ||
            payload_data.size == 0) {
            search_offset = root.end;
            continue;
        }
        if (!read_exact_at(file, texture_info.offset + kHeaderSize,
                           platform_tpk_metadata, texture_info.size)) {
            search_offset = root.end;
            continue;
        }

        const std::size_t record_count =
            texture_info.size / kStandaloneTpkRecordSize;
        for (std::size_t index = 0; index < record_count; ++index) {
            const std::size_t record = index * kStandaloneTpkRecordSize;
            char name[25]{};
            for (std::size_t i = 0; i + 1 < sizeof(name); ++i) {
                const std::uint8_t value =
                    platform_tpk_metadata[record + kStandaloneTpkNameOffset + i];
                if (value == 0 || value < 0x20u || value > 0x7eu) {
                    break;
                }
                name[i] = static_cast<char>(value);
            }
            if (requested_name_length != std::strlen(name) ||
                std::strcmp(name, texture_name) != 0) {
                continue;
            }

            const std::uint8_t* metadata = platform_tpk_metadata + record;
            result.read_ok = true;
            result.metadata_ok = true;
            result.texture_count = static_cast<std::uint32_t>(record_count);
            result.texture_index = static_cast<std::uint32_t>(index);
            std::memcpy(result.name, name, sizeof(result.name));
            result.image_offset = read_u32_le(
                metadata + kStandaloneTpkImageOffset);
            result.image_size = read_u32_le(
                metadata + kStandaloneTpkImageSizeOffset);
            result.base_image_size = result.image_size;
            result.width = read_u16_le(metadata + kStandaloneTpkWidthOffset);
            result.height = read_u16_le(metadata + kStandaloneTpkHeightOffset);
            // Infer DXT1/DXT3 from the dimensions, payload size and the
            // console compression byte. DXT1 uses 8 bytes per 4x4 block;
            // DXT3 uses 16 bytes per block.
            const std::uint64_t block_count =
                static_cast<std::uint64_t>((result.width + 3u) / 4u) *
                ((result.height + 3u) / 4u);
            const std::uint64_t dxt1_size = block_count * 8u;
            const std::uint8_t console_format =
                metadata[kTpkCompressionOffset];
            result.compression = result.image_size > dxt1_size ||
                                 console_format == 0x24u
                ? 0x33545844u : 0x31545844u;
            result.mipmap_levels = metadata[kTpkMipMapOffset];

            const std::uint64_t payload_begin =
                payload_data.offset + kHeaderSize;
            const std::uint64_t image_end =
                static_cast<std::uint64_t>(result.image_offset) +
                static_cast<std::uint64_t>(result.image_size);
            const std::uint64_t bytes_per_block =
                result.compression == 0x33545844u ? 16u : 8u;
            const std::uint64_t expected_blocks =
                static_cast<std::uint64_t>((result.width + 3u) / 4u) *
                ((result.height + 3u) / 4u) * bytes_per_block;
            if (result.width == 0 || result.height == 0 ||
                image_end > payload_data.size ||
                result.image_size > kStandaloneTpkMaxImage ||
                expected_blocks > result.image_size ||
                static_cast<std::uint64_t>(result.width) * result.height >
                    pixel_capacity ||
                !read_exact_at(file, payload_begin + result.image_offset,
                               platform_tpk_image, result.image_size)) {
                break;
            }
            result.texture_ok = result.compression == 0x33545844u
                ? decode_dxt3_memory(platform_tpk_image, result.image_size,
                                     result.width, result.height, pixels,
                                     pixel_capacity)
                : decode_dxt1_memory(platform_tpk_image, result.image_size,
                                     result.width, result.height, pixels,
                                     pixel_capacity);
            sceIoClose(file);
            return result;
        }
        search_offset = root.end;
    }
    sceIoClose(file);
    return result;
}

TpkTextureProbe read_platform_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity) {
    TpkTextureProbe result = read_world_texture(
        "FRONTEND/PLATFORMS/PlatformCrib.BIN", texture_name, pixels,
        pixel_capacity);
    if (result.read_ok || texture_name == nullptr || texture_name[0] == '\0') {
        return result;
    }

    // Geometry material names omit the TPK namespace. PlatformCrib stores
    // these records as QRACE_FLOOR1 and QRACE_INDUSTRIAL_SCENE; keep the
    // shorter namespaces as compatibility fallbacks for other revisions.
    const char* prefixes[] = {"QRACE_", "RACE_", "E_"};
    const std::size_t length = std::strlen(texture_name);
    for (const char* prefix : prefixes) {
        char prefixed_name[64]{};
        const std::size_t prefix_length = std::strlen(prefix);
        if (length + prefix_length + 1u >= sizeof(prefixed_name)) {
            continue;
        }
        std::memcpy(prefixed_name, prefix, prefix_length);
        std::memcpy(prefixed_name + prefix_length, texture_name,
                    length + 1u);
        result = read_world_texture(
            "FRONTEND/PLATFORMS/PlatformCrib.BIN", prefixed_name, pixels,
            pixel_capacity);
        if (result.read_ok) {
            return result;
        }
    }
    return result;
}

FontMetricsProbe read_font_metrics(const char* path, const char* font_name) {
    FontMetricsProbe result;
    if (path == nullptr || font_name == nullptr || font_name[0] == '\0') {
        return result;
    }

    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return result;
    }
    const SceOff file_end = sceIoLseek(file, 0, SCE_SEEK_END);
    if (file_end <= 0) {
        sceIoClose(file);
        return result;
    }

    constexpr std::size_t kScanCapacity = 4096;
    constexpr std::size_t kFntfHeaderOffset = 0x80;
    constexpr std::size_t kFntfRecordOffset = 0x90;
    constexpr std::size_t kFntfRecordSize = 16;
    std::uint8_t scan[kScanCapacity]{};
    const std::size_t name_length = std::strlen(font_name);
    std::uint64_t name_offset = 0;
    bool name_found = false;

    // Locate the lower-case resource descriptor first. A language BIN can
    // contain several FNTF resources (Arial, title, numbers, etc.), so using
    // the first FNTF signature would select the wrong font.
    for (std::uint64_t cursor = 0;
         cursor < static_cast<std::uint64_t>(file_end) && !name_found;) {
        const std::size_t requested = std::min<std::size_t>(
            sizeof(scan), static_cast<std::size_t>(file_end) - cursor);
        if (!read_exact_at(file, cursor, scan, requested)) {
            break;
        }
        for (std::size_t i = 0; i + name_length <= requested; ++i) {
            if (std::memcmp(scan + i, font_name, name_length) == 0) {
                name_offset = cursor + i;
                name_found = true;
                break;
            }
        }
        if (name_found || requested <= name_length) {
            break;
        }
        cursor += requested - (name_length - 1);
    }
    if (!name_found) {
        sceIoClose(file);
        return result;
    }

    std::uint64_t fntf_offset = 0;
    const std::uint64_t fntf_search_end = std::min<std::uint64_t>(
        static_cast<std::uint64_t>(file_end), name_offset + 0x4000u);
    for (std::uint64_t cursor = name_offset;
         cursor + 4 <= fntf_search_end && fntf_offset == 0;) {
        const std::size_t requested = std::min<std::size_t>(
            sizeof(scan), static_cast<std::size_t>(fntf_search_end - cursor));
        if (!read_exact_at(file, cursor, scan, requested)) {
            break;
        }
        for (std::size_t i = 0; i + 4 <= requested; ++i) {
            if (scan[i] == 'F' && scan[i + 1] == 'N' &&
                scan[i + 2] == 'T' && scan[i + 3] == 'F') {
                fntf_offset = cursor + i;
                break;
            }
        }
        if (fntf_offset != 0 || requested <= 3) {
            break;
        }
        cursor += requested - 3;
    }
    if (fntf_offset == 0 ||
        fntf_offset + kFntfRecordOffset + kFntfRecordSize >=
            static_cast<std::uint64_t>(file_end)) {
        sceIoClose(file);
        return result;
    }

    std::uint8_t space_record[kFntfRecordSize]{};
    if (read_exact_at(file, fntf_offset + kFntfHeaderOffset, space_record,
                      sizeof(space_record))) {
        // The first FNTF entry is the space metrics block. It has no atlas
        // rectangle; its final u16 is the logical cursor advance.
        result.space_advance = read_u16_le(space_record + 0x0e);
    }

    // FNTF stores a sorted record stream, not a record at every possible
    // byte value. After ASCII (0x21..0x7e), the language fonts continue with
    // codepoints such as 0xa1..0xff. Iterating by codepoint made the parser
    // stop at the first gap (0x7f..0xa0), which silently removed á, é, í, ó,
    // ú and ñ from the atlas.
    constexpr std::size_t kMaxFntfRecords = 512;
    std::uint16_t previous_codepoint = 0;
    bool have_previous_codepoint = false;
    for (std::size_t record_index = 0;
         record_index < kMaxFntfRecords; ++record_index) {
        const std::uint64_t record_offset =
            fntf_offset + kFntfRecordOffset +
            static_cast<std::uint64_t>(record_index) * kFntfRecordSize;
        std::uint8_t record[kFntfRecordSize]{};
        if (record_offset + sizeof(record) >
            static_cast<std::uint64_t>(file_end) ||
            !read_exact_at(file, record_offset, record, sizeof(record))) {
            break;
        }
        const std::uint16_t codepoint = read_u16_le(record);
        if (codepoint == 0 ||
            (have_previous_codepoint && codepoint <= previous_codepoint)) {
            break;
        }
        previous_codepoint = codepoint;
        have_previous_codepoint = true;
        if (codepoint >= kFontGlyphCapacity) {
            continue;
        }
        const std::uint16_t packed_size = read_u16_le(record + 2);
        FontGlyph& glyph = result.glyphs[codepoint];
        glyph.valid = true;
        glyph.codepoint = static_cast<std::uint16_t>(codepoint);
        glyph.width = static_cast<std::uint16_t>(packed_size & 0xffu);
        glyph.height = static_cast<std::uint16_t>(packed_size >> 8u);
        glyph.atlas_x = read_u16_le(record + 4);
        glyph.atlas_y = read_u16_le(record + 6);
        // FNTF stores the vertical top bearing as the first byte of the
        // 0x0a field. It is 4 px for capitals and 8 px for x-height glyphs;
        // descenders keep that same top bearing and extend below the line.
        glyph.top_offset = record[0x0a];
        glyph.advance = read_u16_le(record + 14);
        if (glyph.width == 0 || glyph.height == 0 || glyph.advance == 0) {
            glyph.valid = false;
        } else {
            ++result.glyph_count;
            if (glyph.height > result.line_height) {
                result.line_height = glyph.height;
            }
        }
    }
    sceIoClose(file);
    result.read_ok = result.glyph_count >= 32 && result.space_advance != 0;
    return result;
}

bool read_frontend_fng_file(const char* path, const char* fng_name,
                            FngUiSummary& result) {
    if (path == nullptr || fng_name == nullptr) {
        return false;
    }
    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return false;
    }
    const SceOff file_end = sceIoLseek(file, 0, SCE_SEEK_END);
    if (file_end <= 0 ||
        static_cast<std::uint64_t>(file_end) > kFrontendFngCapacity) {
        sceIoClose(file);
        return false;
    }
    const std::size_t fng_size = static_cast<std::size_t>(file_end);
    FngUiSummary parsed;
    if (!read_exact_at(file, 0, frontend_fng, fng_size) ||
        !parse_fng(frontend_fng, fng_size, parsed)) {
        sceIoClose(file);
        return false;
    }
    sceIoClose(file);
    parsed.read_ok = true;
    parsed.decompressed_bytes = static_cast<std::uint32_t>(fng_size);
    std::strncpy(parsed.fng_name, fng_name,
                 sizeof(parsed.fng_name) - 1);
    parsed.fng_name[sizeof(parsed.fng_name) - 1] = '\0';
    result = parsed;
    return true;
}

FngUiSummary read_frontend_fng(const char* fng_name) {
    FngUiSummary result;
    if (fng_name == nullptr || fng_name[0] == '\0') {
        return result;
    }

    // The host extraction keeps the original FEn bytes intact and is much
    // cheaper at runtime than inflating the 6.7 MiB FrontB package once per
    // screen. Packaging places those files under FRONTEND/fng/; FrontB.lzc
    // remains the fallback for installations that only contain the original
    // game files.
    char extracted_relative[128]{};
    const int extracted_length = std::snprintf(
        extracted_relative, sizeof(extracted_relative), "FRONTEND/fng/%s",
        fng_name);
    if (extracted_length > 0 &&
        static_cast<std::size_t>(extracted_length) <
            sizeof(extracted_relative)) {
        char extracted_path[160]{};
        if (resolve_data_path(extracted_relative, extracted_path,
                              sizeof(extracted_path)) &&
            read_frontend_fng_file(extracted_path, fng_name, result)) {
            std::printf("[nfsmw-fng-source] %s <- extracted FRONTEND/fng/%s\n",
                        fng_name, fng_name);
            return result;
        }
    }

    char frontend_path[128]{};
    if (!resolve_data_path("FRONTEND/FrontB.lzc", frontend_path,
                           sizeof(frontend_path))) {
        return result;
    }

    const SceUID file = sceIoOpen(frontend_path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return result;
    }
    const SceOff file_end = sceIoLseek(file, 0, SCE_SEEK_END);
    if (file_end <= 0 ||
        static_cast<std::uint64_t>(file_end) >
            kFrontendCompressedCapacity) {
        sceIoClose(file);
        return result;
    }

    const std::size_t compressed_size = static_cast<std::size_t>(file_end);
    if (!read_exact_at(file, 0, frontend_compressed, compressed_size)) {
        sceIoClose(file);
        return result;
    }
    sceIoClose(file);
    result.compressed_bytes = static_cast<std::uint32_t>(compressed_size);

    std::size_t expanded_size = 0;
    if (!decompress_jdlz_buffer(frontend_compressed, compressed_size,
                                frontend_expanded,
                                kFrontendExpandedCapacity, expanded_size)) {
        return result;
    }
    result.decompressed_bytes = static_cast<std::uint32_t>(expanded_size);
    result.outer_decompressed = true;

    for (std::size_t offset = 0; offset + 16 <= expanded_size; ++offset) {
        if (!bytes_match(frontend_expanded, expanded_size, offset, "JDLZ")) {
            continue;
        }
        const std::uint32_t nested_output_size =
            read_u32_le(frontend_expanded + offset + 8);
        const std::uint32_t nested_input_size =
            read_u32_le(frontend_expanded + offset + 12);
        if (nested_input_size < 16 ||
            nested_input_size > expanded_size - offset ||
            nested_output_size > kFrontendFngCapacity) {
            continue;
        }

        std::size_t fng_size = 0;
        if (!decompress_jdlz_buffer(
                frontend_expanded + offset, nested_input_size, frontend_fng,
                kFrontendFngCapacity, fng_size)) {
            continue;
        }
        if (!bytes_match(frontend_fng, fng_size, 0, "FEn") ||
            !contains_bytes(frontend_fng, fng_size, fng_name)) {
            continue;
        }

        if (parse_fng(frontend_fng, fng_size, result)) {
            result.read_ok = true;
            std::strncpy(result.fng_name, fng_name,
                         sizeof(result.fng_name) - 1);
            result.fng_name[sizeof(result.fng_name) - 1] = '\0';
            std::printf("[nfsmw-fng] %s objects=%u states=%u routes=%u\n",
                        result.fng_name,
                        static_cast<unsigned>(result.object_count),
                        static_cast<unsigned>(result.state_count),
                        static_cast<unsigned>(result.receiver_route_count));
            std::printf(
                "[nfsmw-layout] %s visible=%u hidden=%u bounds=%u "
                "canvas=(%0.1f,%0.1f)-(%0.1f,%0.1f)\n",
                result.fng_name,
                static_cast<unsigned>(result.visible_object_count),
                static_cast<unsigned>(result.hidden_object_count),
                result.layout_bounds_valid ? 1u : 0u,
                result.layout_min_x, result.layout_min_y,
                result.layout_max_x, result.layout_max_y);
            const std::size_t state_log_count =
                std::min<std::size_t>(result.state_count, 12);
            for (std::size_t i = 0; i < state_log_count; ++i) {
                const FngStateRecord& state = result.states[i];
                std::printf(
                    "[nfsmw-fng] state[%u] target=0x%08x variant=%u "
                    "flags=0x%08x fi_words=%u visible=%u object=%u rect=%u "
                    "world=%0.1f,%0.1f\n",
                    static_cast<unsigned>(i),
                    static_cast<unsigned>(state.target_hash),
                    static_cast<unsigned>(state.variant),
                    static_cast<unsigned>(state.flags),
                    static_cast<unsigned>(state.fi_word_count),
                    state.visibility_candidate ? 1u : 0u,
                    static_cast<unsigned>(state.object_index),
                    state.has_rect_candidate ? 1u : 0u,
                    state.x, state.y);
            }
            const std::size_t object_log_count =
                std::min<std::size_t>(result.object_count, 48);
            for (std::size_t i = 0; i < object_log_count; ++i) {
                const FngObject& object = result.objects[i];
                if (!object.has_world_position && !object.has_text) {
                    continue;
                }
                std::printf(
                    "[nfsmw-layout] object[%u] off=0x%08x type=%u "
                    "parent=0x%08x if=%u state=%u visible=%u "
                    "local=%0.1f,%0.1f,%0.1f,%0.1f "
                    "canvas=%0.1f,%0.1f text=\"%s\"\n",
                    static_cast<unsigned>(i),
                    static_cast<unsigned>(object.source_offset),
                    static_cast<unsigned>(object.type),
                    static_cast<unsigned>(object.parent_id),
                    object.has_if ? 1u : 0u,
                    object.has_state_visibility ? 1u : 0u,
                    (object.has_state_visibility
                         ? object.state_visibility_candidate
                         : object.visible_candidate)
                        ? 1u
                        : 0u,
                    object.x, object.y, object.width, object.height,
                    object.canvas_x, object.canvas_y,
                    object.has_text ? object.text : "");
            }
            return result;
        }
    }
    return result;
}

bool write_frontend_layout_map(const FngUiSummary* const* summaries,
                               std::size_t summary_count,
                               const char* output_path) {
    if (summaries == nullptr || summary_count == 0 || output_path == nullptr ||
        output_path[0] == '\0') {
        return false;
    }
    const SceUID file = sceIoOpen(output_path,
                                  SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC,
                                  0666);
    if (file < 0) {
        return false;
    }

    bool write_ok = true;
    auto write_line = [&](const char* format, auto... arguments) {
        if (!write_ok) {
            return;
        }
        char line[512]{};
        const int length = std::snprintf(line, sizeof(line), format,
                                         arguments...);
        if (length <= 0 || static_cast<std::size_t>(length) >= sizeof(line) ||
            sceIoWrite(file, line, static_cast<std::size_t>(length)) != length) {
            write_ok = false;
        }
    };

    write_line("NFSMW FEng layout map\n");
    write_line("canvas=640x480\n");
    for (std::size_t summary_index = 0; summary_index < summary_count;
         ++summary_index) {
        if (summaries[summary_index] == nullptr) {
            continue;
        }
        const FngUiSummary& summary = *summaries[summary_index];
        write_line("\n[fng] name=%s read_ok=%u objects=%u states=%u "
                   "visible=%u hidden=%u bounds_valid=%u "
                   "bounds=%0.1f,%0.1f,%0.1f,%0.1f\n",
                   summary.fng_name, summary.read_ok ? 1u : 0u,
                   static_cast<unsigned>(summary.object_count),
                   static_cast<unsigned>(summary.state_count),
                   static_cast<unsigned>(summary.visible_object_count),
                   static_cast<unsigned>(summary.hidden_object_count),
                   summary.layout_bounds_valid ? 1u : 0u,
                   summary.layout_min_x, summary.layout_min_y,
                   summary.layout_max_x, summary.layout_max_y);
        for (std::size_t object_index = 0;
             object_index < summary.object_count; ++object_index) {
            const FngObject& object = summary.objects[object_index];
            if (!object.has_world_position && !object.has_text) {
                continue;
            }
            write_line(
                "object=%u offset=0x%08x fob=0x%08x oh=0x%08x "
                "node=0x%08x parent=0x%08x type=%u if=%u state=%u "
                "visible=%u local=%0.1f,%0.1f,%0.1f,%0.1f "
                "canvas=%0.1f,%0.1f text=\"%s\"\n",
                static_cast<unsigned>(object_index),
                static_cast<unsigned>(object.source_offset),
                static_cast<unsigned>(object.fob_hash),
                static_cast<unsigned>(object.object_hash),
                static_cast<unsigned>(object.node_id),
                static_cast<unsigned>(object.parent_id),
                static_cast<unsigned>(object.type), object.has_if ? 1u : 0u,
                object.has_state_visibility ? 1u : 0u,
                (object.has_state_visibility
                     ? object.state_visibility_candidate
                     : object.visible_candidate)
                    ? 1u
                    : 0u,
                object.x, object.y, object.width, object.height,
                object.canvas_x, object.canvas_y,
                object.has_text ? object.text : "");
        }
        for (std::size_t state_index = 0;
             state_index < summary.state_count; ++state_index) {
            const FngStateRecord& state = summary.states[state_index];
            write_line(
                "state=%u offset=0x%08x size=0x%08x target=0x%08x "
                "object=%u flags=0x%08x flag_arg=0x%08x visible=%u "
                "transition=0x%08x rect=%u %0.1f,%0.1f,%0.1f,%0.1f\n",
                static_cast<unsigned>(state_index),
                static_cast<unsigned>(state.source_offset),
                static_cast<unsigned>(state.record_size),
                static_cast<unsigned>(state.target_hash),
                static_cast<unsigned>(state.object_index),
                static_cast<unsigned>(state.flags),
                static_cast<unsigned>(state.flag_argument),
                state.visibility_candidate ? 1u : 0u,
                static_cast<unsigned>(state.transition),
                state.has_rect_candidate ? 1u : 0u, state.x, state.y,
                state.width, state.height);
            for (std::size_t word = 0; word < state.fi_word_count; ++word) {
                write_line("state=%u fi_word=%u value=0x%08x\n",
                           static_cast<unsigned>(state_index),
                           static_cast<unsigned>(word),
                           static_cast<unsigned>(state.fi_words[word]));
            }
        }
    }
    sceIoClose(file);
    return write_ok;
}

FngUiSummary read_main_menu_fng() {
    return read_frontend_fng("MainMenu.fng");
}

MainMenuTextSet read_main_menu_texts() {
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

FrontendDispatch resolve_frontend_callback(const FngUiSummary& fng,
                                           std::uint32_t selected) {
    FrontendDispatch result;

    // The FNG parser gives us the actual Ru records. Prefer a route whose
    // Ri value equals the logical item selected by the Vita menu. This is
    // the exact binding when the FEng receiver index is exposed directly.
    // Keep a positional candidate as diagnostic data only; the action still
    // comes from the verified menu contract below.
    const FngReceiverRoute* route = nullptr;
    for (std::size_t i = 0; i < fng.receiver_route_count; ++i) {
        if (fng.receiver_routes[i].receiver_index == selected) {
            route = &fng.receiver_routes[i];
            result.exact_route_match = true;
            break;
        }
    }
    if (route == nullptr && selected < fng.receiver_route_count) {
        route = &fng.receiver_routes[selected];
    }
    if (route != nullptr) {
        result.message_hash = route->message_hash;
        result.receiver_index = route->receiver_index;
        result.receiver_hash = route->receiver_hash;
        result.receiver_type = route->receiver_type;
    }

    // These are the real frontend destinations present in FrontB.lzc. The
    // route metadata above identifies the Ru input; this table supplies the
    // Vita-side callback that owns the transition and FNG load.
    if (std::strcmp(fng.fng_name, "MainMenu.fng") == 0) {
        switch (selected) {
        case 0:
            result.action = FrontendAction::OpenCareer;
            std::strncpy(result.target_fng, "MC_ProfileManager.fng",
                         sizeof(result.target_fng) - 1);
            break;
        case 1:
            result.action = FrontendAction::OpenQuickRace;
            std::strncpy(result.target_fng, "Car_Select.fng",
                         sizeof(result.target_fng) - 1);
            break;
        case 2:
            result.action = FrontendAction::OpenOptions;
            std::strncpy(result.target_fng, "Options.fng",
                         sizeof(result.target_fng) - 1);
            break;
        case 3:
            result.action = FrontendAction::Exit;
            break;
        default:
            break;
        }
    } else if (std::strcmp(fng.fng_name, "MC_ProfileManager.fng") == 0 &&
               selected == 0) {
        result.action = FrontendAction::OpenGarage;
        std::strncpy(result.target_fng, "GarageMain.fng",
                     sizeof(result.target_fng) - 1);
    }

    result.callback_found = result.action != FrontendAction::None;
    result.target_fng[sizeof(result.target_fng) - 1] = '\0';
    return result;
}

} // namespace nfsmw::vita
