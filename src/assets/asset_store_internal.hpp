#pragma once
#include "nfsmw/assets/resources.hpp"
#include "nfsmw/platform/file.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace nfsmw::assets {
class AssetStore {
public:
    LanguageCatalog read_language_catalog();
    bool select_language(std::uint32_t index);
    bool resolve_data_path(const char* relative_path, char* resolved_path,
                       std::size_t resolved_capacity);
    bool contains_ascii_resource(const char* path, const char* resource_name);
    ReadProbe read_prefix(const char* path, std::uint8_t* buffer,
                      std::size_t capacity);
    BunIndexSummary scan_bun_index(const char* path);
    TpkTextureProbe read_global_texture(const char* bun_path,
                                    std::uint32_t resource_index,
                                    std::uint32_t texture_index,
                                    std::uint32_t* pixels,
                                    std::size_t pixel_capacity);
    TpkTextureProbe read_global_texture_named(const char* bun_path,
                                              const char* texture_name,
                                              std::uint32_t* pixels,
                                              std::size_t pixel_capacity);
    TpkTextureProbe read_vehicle_texture(const char* path,
                                     const char* preferred_name,
                                     std::uint32_t* pixels,
                                     std::size_t pixel_capacity);
    TpkTextureProbe read_frontend_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity);
    TpkTextureProbe read_world_texture(const char* world_path,
                                   const char* texture_name,
                                   std::uint32_t* pixels,
                                   std::size_t pixel_capacity);
    TpkTextureProbe read_platform_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity);
    FontMetricsProbe read_font_metrics(const char* path, const char* font_name);
    FngUiSummary read_frontend_fng(const char* fng_name);
    bool write_frontend_layout_map(const FngUiSummary* const* summaries,
                               std::size_t summary_count,
                               const char* output_path);
    FngUiSummary read_main_menu_fng();
    MainMenuTextSet read_main_menu_texts();
    FrontendDispatch resolve_frontend_callback(const FngUiSummary& fng,
                                           std::uint32_t selected);
private:
static constexpr std::uint32_t kBpack = 0xB3300000u;
static constexpr std::uint32_t kManifest = 0xB3310000u;
static constexpr std::uint32_t kPayload = 0xB3320000u;
static constexpr std::uint32_t kManifestAsset = 0x33310001u;
static constexpr std::uint32_t kPayloadData = 0x33320002u;
static constexpr std::uint32_t kTpkTextureInfo = 0x33310004u;
static constexpr std::size_t kHeaderSize = 8;
static constexpr std::size_t kScanWindow = 16 * 1024;
static constexpr std::size_t kTpkTextureRecordSize = 0x7c;
static constexpr std::size_t kAsciiScanWindow = 32 * 1024;
static constexpr std::size_t kAsciiNeedleCapacity = 128;
static constexpr char kExternalDataRoot[] = "ux0:/data/nfsmw/";
static constexpr char kAppDataRoot[] = "app0:/data/";
static constexpr char kLanguageConfigPath[] = "ux0:/data/nfsmw/language.cfg";

// FrontB.lzc exists in two PC layouts: some releases store one outer JDLZ
// stream, while the user's installation stores a 16 MiB chunk container with
// 148 small JDLZ members. Keep only one member in the compressed scratch
// buffer and append validated members to the bounded expanded package.
static constexpr std::size_t kFrontendCompressedCapacity = 4 * 1024 * 1024;
static constexpr std::size_t kFrontendExpandedCapacity = 10 * 1024 * 1024;
static constexpr std::size_t kFrontendScanWindow = 64 * 1024;
static constexpr std::size_t kFrontendFngCapacity = 128 * 1024;
static constexpr std::size_t kLanguageCapacity = 256 * 1024;
static constexpr std::size_t kFngSadBytes = 72;
// PlatformCrib's embedded Global\\Art\\Car_Select\\PlatformCrib.tpk uses
// the ordinary 0x7c-byte TPK records and field offsets. Its local names are
// prefixed with Q (for example QRACE_FLOOR1), which is why geometry material
// names such as FLOOR1 need a namespace lookup before they can be decoded.
static constexpr std::size_t kStandaloneTpkRecordSize = 0x7c;
static constexpr std::size_t kStandaloneTpkNameOffset = 0x0c;
static constexpr std::size_t kStandaloneTpkImageOffset = 0x30;
static constexpr std::size_t kStandaloneTpkImageSizeOffset = 0x38;
static constexpr std::size_t kStandaloneTpkWidthOffset = 0x44;
static constexpr std::size_t kStandaloneTpkHeightOffset = 0x46;
static constexpr std::size_t kStandaloneTpkMaxMetadata = 128 * 1024;
// Console TPK image_size includes mip levels. A 1024x1024 DXT3 base level is
// 1 MiB, while the complete mip chain used by PlatformCrib/FLOOR1 is about
// 1.33 MiB. Keep the full record so the decoder can consume the base level.
static constexpr std::size_t kStandaloneTpkMaxImage = 2 * 1024 * 1024;
// CarTemplateTextures_BMWM3GTRE46.tpk is stored as a JDLZ-compressed payload
// inside TEXTURES.BIN. Keep a bounded scratch pair for that resource so the
// normal BUN reader can also decode the vehicle's real base texture.
static constexpr std::size_t kCarTpkCompressedCapacity = 2 * 1024 * 1024;
static constexpr std::size_t kCarTpkExpandedCapacity = 4 * 1024 * 1024;

alignas(16) std::uint8_t frontend_compressed[kFrontendCompressedCapacity]{};
alignas(16) std::uint8_t frontend_expanded[kFrontendExpandedCapacity]{};
alignas(16) std::uint8_t frontend_scan[kFrontendScanWindow + 16]{};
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

static constexpr LanguageCandidate kLanguageCandidates[kMaxLanguageOptions] = {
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

// Need for Speed Most Wanted (2005) TPK v4 records in GLOBALB.BUN. The
// record starts immediately after the 33310004 chunk header. The preceding
// zero/alignment bytes are part of the first record, so fields use the exact
// offsets below rather than an assumed C++ struct layout.
static constexpr std::size_t kTpkNameOffset = 0x0c;
static constexpr std::size_t kTpkImageOffset = 0x30;
static constexpr std::size_t kTpkImageSizeOffset = 0x38;
static constexpr std::size_t kTpkBaseImageSizeOffset = 0x40;
static constexpr std::size_t kTpkWidthOffset = 0x44;
static constexpr std::size_t kTpkHeightOffset = 0x46;
static constexpr std::size_t kTpkCompressionOffset = 0x4a;
static constexpr std::size_t kTpkMipMapOffset = 0x4e;

struct ChunkHeader {
    std::uint64_t offset = 0;
    std::uint32_t id = 0;
    std::uint32_t size = 0;
    std::uint64_t end = 0;
};

// PlatformCrib is a standalone geometry container, not a top-level BUN. Its
// BPACK/manifest/payload children still use the ordinary aligned bChunk
// headers. Scan them in bounded windows so the Vita never needs to duplicate
// the complete 11 MiB file just to locate the embedded TPK.
    std::uint32_t read_u32_le(const std::uint8_t* bytes);
    float read_f32_le(const std::uint8_t* bytes);
    bool bytes_match(const std::uint8_t* data, std::size_t size,
                 std::size_t offset, const char* text);
    bool ascii_equal_ignore_case(const char* left, const char* right);
    bool ascii_contains_ignore_case(const char* text, const char* needle);
    bool decompress_jdlz_buffer(const std::uint8_t* input,
                            std::size_t input_size,
                            std::uint8_t* output,
                            std::size_t output_capacity,
                            std::size_t& output_size);
    bool load_frontend_package();
    char encode_frontend_codepoint(std::uint16_t value);
    bool read_utf16_text(const std::uint8_t* data, std::size_t size,
                     char* output, std::size_t output_capacity);
    bool load_language_table(const char* relative_path);
    bool read_language_string(const char* relative_path, std::uint32_t hash,
                          char* output,
                          std::size_t output_capacity);
    [[maybe_unused]] bool read_preferred_language_string(
                                    std::uint32_t hash, char* output,
                                    std::size_t output_capacity,
                                    char* language_name,
                                    std::size_t language_capacity);
    bool read_language_config_id(char* output, std::size_t capacity);
    void write_language_config_id(const char* id);
    LanguageCatalog read_language_catalog_impl();
    bool select_language_impl(std::uint32_t index);
    bool field_at(const std::uint8_t* data, std::size_t begin,
              std::size_t end, std::size_t offset, const char* tag,
              std::uint16_t& field_size);
    bool inside_sad(const std::uint8_t* data, std::size_t begin,
                std::size_t offset);
    void parse_fng_object(const std::uint8_t* data, std::size_t payload,
                      std::size_t end, nfsmw::assets::FngObject& object);
    bool finite_layout_value(float value);
    bool read_fng_field_u32(const std::uint8_t* data, std::size_t begin,
                        std::size_t end, const char* tag,
                        std::uint32_t& value);
    bool read_fng_field(const std::uint8_t* data, std::size_t begin,
                    std::size_t end, const char* tag,
                    const std::uint8_t*& payload, std::uint16_t& size);
    void parse_kd_rect_candidate(const std::uint8_t* bytes, std::size_t size,
                             nfsmw::assets::FngStateRecord& state);
    void parse_fng_fi_words(const std::uint8_t* data, std::size_t begin,
                        std::size_t end, nfsmw::assets::FngStateRecord& state);
    void parse_fng_states(const std::uint8_t* data, std::size_t begin,
                      std::size_t end, nfsmw::assets::FngUiSummary& result);
    std::uint32_t find_fng_object(const nfsmw::assets::FngUiSummary& result,
                              std::uint32_t id);
    std::uint32_t find_parent_object(const nfsmw::assets::FngUiSummary& result,
                                 std::uint32_t parent_id);
    void resolve_fng_layout(nfsmw::assets::FngUiSummary& result);
    void parse_fng_receiver_routes(const std::uint8_t* data, std::size_t size,
                               nfsmw::assets::FngUiSummary& result);
    bool parse_fng(const std::uint8_t* data, std::size_t size,
               nfsmw::assets::FngUiSummary& result);
    bool contains_bytes(const std::uint8_t* data, std::size_t size,
                    const char* text);
    std::uint16_t read_u16_le(const std::uint8_t* bytes);
    bool read_exact_at(nfsmw::platform::FileHandle file, std::uint64_t offset, std::uint8_t* bytes,
                   std::size_t count);
    bool read_chunk_header(nfsmw::platform::FileHandle file, std::uint64_t file_size,
                       std::uint64_t offset, ChunkHeader& result);
    bool find_chunk_in_range(nfsmw::platform::FileHandle file, std::uint64_t file_size,
                         std::uint64_t begin, std::uint64_t end,
                         std::uint32_t wanted_id, ChunkHeader& result);
    bool has_resource_path(const char* text, std::size_t length);
    void choose_resource_name(nfsmw::platform::FileHandle file, const ChunkHeader& entry,
                          BunResourceRecord& resource);
    void scan_bpack_children(nfsmw::platform::FileHandle file, const ChunkHeader& root,
                         BunIndexSummary& summary,
                         BunResourceRecord& resource);
    std::uint32_t display_rgba(std::uint8_t red, std::uint8_t green,
                           std::uint8_t blue, std::uint8_t alpha);
    std::uint8_t expand_5_to_8(std::uint32_t value);
    std::uint8_t expand_6_to_8(std::uint32_t value);
    void decode_dxt3_color_block(const std::uint8_t* block, std::uint32_t* pixels,
                             std::uint32_t width, std::uint32_t height,
                             std::uint32_t block_x, std::uint32_t block_y);
    bool decode_dxt3(nfsmw::platform::FileHandle file, std::uint64_t image_offset,
                 std::uint32_t image_size, std::uint32_t width,
                 std::uint32_t height, std::uint32_t* pixels,
                 std::size_t pixel_capacity);
    bool decode_dxt3_memory(const std::uint8_t* image, std::size_t image_size,
                        std::uint32_t width, std::uint32_t height,
                        std::uint32_t* pixels, std::size_t pixel_capacity);
    void decode_dxt1_color_block(const std::uint8_t* block, std::uint32_t* pixels,
                             std::uint32_t width, std::uint32_t height,
                             std::uint32_t block_x, std::uint32_t block_y);
    bool decode_dxt1_memory(const std::uint8_t* image, std::size_t image_size,
                        std::uint32_t width, std::uint32_t height,
                        std::uint32_t* pixels, std::size_t pixel_capacity);
    std::uint64_t find_tpk_data_start(nfsmw::platform::FileHandle file, std::uint64_t data_offset,
                                  std::uint32_t data_size);
    bool decode_raw_rgba(nfsmw::platform::FileHandle file, std::uint64_t image_offset,
                     std::uint32_t image_size, std::uint32_t width,
                     std::uint32_t height, std::uint32_t* pixels,
                     std::size_t pixel_capacity);
    std::uint32_t fnv1a(const std::uint8_t* bytes, std::size_t count);
    bool is_safe_relative_path(const char* path);
    bool make_data_path(const char* root, const char* relative_path,
                    char* output, std::size_t output_capacity);
    bool data_file_exists(const char* path);
    bool contains_ascii(nfsmw::platform::FileHandle file, std::uint64_t file_size,
                    const char* resource_name);
    bool read_frontend_fng_file(const char* path, const char* fng_name,
                            FngUiSummary& result);
};
AssetStore& asset_store();
} // namespace nfsmw::assets
