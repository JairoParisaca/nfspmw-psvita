#pragma once

#include <cstddef>
#include <cstdint>

namespace nfsmw::assets {

struct ReadProbe {
    bool opened = false;
    bool read_ok = false;
    std::size_t bytes_read = 0;
    std::uint32_t checksum = 0;
};

struct BunResourceRecord {
    std::uint64_t root_offset = 0;
    std::uint64_t payload_chunk_offset = 0;
    std::uint64_t data_offset = 0;
    std::uint32_t size = 0;
    std::uint64_t tpk_metadata_offset = 0;
    std::uint32_t tpk_metadata_size = 0;
    std::uint32_t tpk_texture_count = 0;
    char name[128]{};
};

constexpr std::size_t kMaxBunResources = 8;

struct BunIndexSummary {
    bool read_ok = false;
    std::uint64_t file_size = 0;
    std::uint32_t top_level_chunks = 0;
    std::uint32_t bpack_count = 0;
    std::uint32_t manifest_count = 0;
    std::uint32_t payload_count = 0;
    std::uint32_t resource_count = 0;
    BunResourceRecord resources[kMaxBunResources]{};
};

// Resolves a project-relative data path. External user data is preferred so
// large BUN/BIN files do not have to be duplicated inside the VPK; app0 is a
// fallback for small self-contained tests.
bool resolve_data_path(const char* relative_path, char* resolved_path,
                       std::size_t resolved_capacity);

// Checks for a named frontend/resource string without loading the complete
// BUN into memory. This is an intermediate step until the FNG layout parser
// is implemented.
bool contains_ascii_resource(const char* path, const char* resource_name);

// Reads only a small prefix from a resolved data file. The buffer belongs to
// the caller so the same API can later feed the streaming cache.
ReadProbe read_prefix(const char* path, std::uint8_t* buffer,
                      std::size_t capacity);

// Walks the aligned top-level chunk chain and inspects BPACK children without
// loading the complete BUN. Resource records contain offsets into app0: data.
BunIndexSummary scan_bun_index(const char* path);

struct TpkTextureProbe {
    bool read_ok = false;
    bool metadata_ok = false;
    bool texture_ok = false;
    std::uint32_t texture_count = 0;
    std::uint32_t texture_index = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t image_offset = 0;
    std::uint32_t image_size = 0;
    std::uint32_t base_image_size = 0;
    std::uint32_t compression = 0;
    std::uint32_t mipmap_levels = 0;
    char name[25]{};
};

// Glyph metrics from the game's FNTF font resource. The atlas is packed by
// the original PC tools, so a glyph is not addressed by a fixed grid cell.
// atlas_x/atlas_y and width/height select its rectangle in the TPK texture;
// advance is the logical cursor movement after drawing it.
struct FontGlyph {
    bool valid = false;
    std::uint16_t codepoint = 0;
    std::uint16_t atlas_x = 0;
    std::uint16_t atlas_y = 0;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    std::uint8_t top_offset = 0;
    std::uint16_t advance = 0;
};

constexpr std::size_t kFontGlyphCapacity = 256;

struct FontMetricsProbe {
    bool read_ok = false;
    std::uint32_t glyph_count = 0;
    std::uint16_t space_advance = 0;
    std::uint16_t line_height = 0;
    FontGlyph glyphs[kFontGlyphCapacity]{};
};

struct FngObject {
    // Offset of the FOb record in the decompressed FNG. It is retained so a
    // host/Vita log can point back to the exact binary object being mapped.
    std::uint32_t source_offset = 0;
    std::uint32_t fob_hash = 0;
    std::uint32_t object_hash = 0;
    std::uint32_t node_id = 0;
    std::uint32_t parent_id = 0;
    std::uint32_t type = 0;
    // For image objects, OP's fourth word is the resource-request index in
    // the FNG RsRq table. Keeping it lets the Vita renderer resolve the
    // original FrontB texture instead of substituting a primitive.
    std::uint32_t resource_index = 0xffffffffu;
    std::uint32_t if_value = 0;
    std::uint32_t world_object_index = 0xffffffffu;
    bool has_text = false;
    // Raw FEng Sb value. Its semantics are not assumed here: in the
    // extracted MainMenu.fng it is a small selector (for example 0x0f or
    // 0x18), not a verified language-table hash.
    bool has_sb = false;
    std::uint32_t sb_value = 0;
    bool has_rect = false;
    bool has_if = false;
    bool visible_candidate = true;
    bool has_world_position = false;
    bool has_world_rect = false;
    bool has_state_visibility = false;
    bool state_visibility_candidate = true;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float world_x = 0.0f;
    float world_y = 0.0f;
    float world_width = 0.0f;
    float world_height = 0.0f;
    float canvas_x = 0.0f;
    float canvas_y = 0.0f;
    float scale_x = 1.0f;
    float scale_y = 1.0f;
    char text[64]{};
};

constexpr std::size_t kMaxFngObjects = 192;
constexpr std::size_t kMaxFngReceiverRoutes = 256;
constexpr std::size_t kMaxFngStates = 96;
constexpr std::size_t kMaxFngFiWords = 8;

// A bounded, diagnostic representation of one FEng Scrp state. The MW
// records are preserved instead of being flattened into the provisional
// renderer. visibility_candidate and the Kd rectangle are deliberately
// named as candidates until every FI opcode is cross-checked against more
// FNGs; target_hash/variant/flags are the raw values from the file.
struct FngStateRecord {
    // Offset and size identify the complete Scrp record in the FNG stream.
    std::uint32_t source_offset = 0;
    std::uint32_t record_size = 0;
    std::uint32_t target_hash = 0;
    std::uint32_t variant = 0;
    std::uint32_t flags = 0;
    std::uint32_t flag_argument = 0;
    std::uint32_t transition = 0;
    std::uint32_t object_index = 0xffffffffu;
    std::uint32_t fi_word_count = 0;
    std::uint32_t fi_words[kMaxFngFiWords]{};
    bool has_target = false;
    bool has_flags = false;
    bool has_transition = false;
    bool visibility_candidate = true;
    bool has_rect_candidate = false;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct FngReceiverRoute {
    std::uint32_t message_hash = 0;
    std::uint32_t receiver_index = 0;
    std::uint32_t receiver_hash = 0;
    std::uint32_t receiver_type = 0;
};

struct FngUiSummary {
    bool read_ok = false;
    bool outer_decompressed = false;
    bool main_menu_found = false;
    std::uint32_t compressed_bytes = 0;
    std::uint32_t decompressed_bytes = 0;
    std::uint32_t fng_bytes = 0;
    std::uint32_t object_count = 0;
    std::uint32_t label_count = 0;
    std::uint32_t image_count = 0;
    std::uint32_t state_count = 0;
    std::uint32_t message_record_count = 0;
    std::uint32_t receiver_route_count = 0;
    std::uint32_t visible_object_count = 0;
    std::uint32_t hidden_object_count = 0;
    bool layout_bounds_valid = false;
    float layout_min_x = 0.0f;
    float layout_min_y = 0.0f;
    float layout_max_x = 0.0f;
    float layout_max_y = 0.0f;
    char fng_name[32]{};
    FngObject objects[kMaxFngObjects]{};
    FngStateRecord states[kMaxFngStates]{};
    FngReceiverRoute receiver_routes[kMaxFngReceiverRoutes]{};
};

// These are the actions that the Vita frontend can dispatch after a Ru
// receiver has accepted an input message. The enum deliberately describes
// game actions, not guessed engine function addresses.
enum class FrontendAction : std::uint8_t {
    None,
    OpenCareer,
    OpenQuickRace,
    OpenOptions,
    OpenGarage,
    BackToMainMenu,
    Exit,
};

struct FrontendDispatch {
    bool callback_found = false;
    bool exact_route_match = false;
    FrontendAction action = FrontendAction::None;
    std::uint32_t message_hash = 0;
    std::uint32_t receiver_index = 0;
    std::uint32_t receiver_hash = 0;
    std::uint32_t receiver_type = 0;
    char target_fng[32]{};
};

// The PC Multi16 selector changes the active language tables and, when
// available, the dubbed movie/speech assets. Vita keeps the same data-driven
// part without touching speed.exe: each option points to one LANGUAGES/*.bin
// file, and missing optional files remain unavailable instead of crashing.
constexpr std::size_t kMaxLanguageOptions = 16;

struct LanguageOption {
    bool available = false;
    char id[20]{};
    char display_name[32]{};
    char relative_path[64]{};
};

struct LanguageCatalog {
    bool read_ok = false;
    std::uint32_t count = 0;
    std::uint32_t selected = 0;
    LanguageOption options[kMaxLanguageOptions]{};
};

struct MainMenuTextSet {
    bool read_ok = false;
    bool career_ok = false;
    bool quick_race_ok = false;
    bool options_ok = false;
    bool exit_ok = false;
    char language[32]{};
    char career[32]{};
    char quick_race[32]{};
    char options[32]{};
    char exit[32]{};
};

// Reads the first texture record for Global\\GlobalTextures.tpk from the
// BUN's TPK metadata child and decodes its base DXT3 image into the caller's
// framebuffer-format pixel buffer. No complete BUN/TPK is loaded in memory.
TpkTextureProbe read_global_texture(const char* bun_path,
                                    std::uint32_t resource_index,
                                    std::uint32_t texture_index,
                                    std::uint32_t* pixels,
                                    std::size_t pixel_capacity);

// Resolves a texture by its original TPK name across all BPACK resources in
// a global BUN. This keeps callers independent of edition-specific record
// ordering while retaining the bounded range reader above.
TpkTextureProbe read_global_texture_named(const char* bun_path,
                                          const char* texture_name,
                                          std::uint32_t* pixels,
                                          std::size_t pixel_capacity);

// Reads one texture from a vehicle TEXTURES.BIN. Vehicle texture bundles use
// a sequence of independently JDLZ-compressed TPK records rather than the
// BUN index used by GLOBALB.BUN. If preferred_name is non-empty, that name is
// selected when present; otherwise the first valid original texture is used.
TpkTextureProbe read_vehicle_texture(const char* path,
                                     const char* preferred_name,
                                     std::uint32_t* pixels,
                                     std::size_t pixel_capacity);

// Reads a named DXT texture from the FrontEndTextures.tpk bChunk embedded in
// the decompressed FrontB.lzc. This is used for the original FEng font atlases
// instead of replacing them with a hand-drawn bitmap font.
TpkTextureProbe read_frontend_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity);

  // Reads a texture from the console-style TPK embedded in any world BIN.
  // The world header's 0x88 field points to a padding marker before the
  // embedded BPACK; the metadata records are then decoded using the same
  // DXT1/DXT3 rules as the platform TPK.
  TpkTextureProbe read_world_texture(const char* world_path,
                                     const char* texture_name,
                                     std::uint32_t* pixels,
                                     std::size_t pixel_capacity);

  // Convenience wrapper for the main PlatformCrib showroom.
  TpkTextureProbe read_platform_texture(const char* texture_name,
                                        std::uint32_t* pixels,
                                        std::size_t pixel_capacity);

// Reads the FNTF metric table belonging to a font resource embedded in a
// BUN or language BIN. The table is used together with FONT_MW_BODY or
// FONT_MW_TITLE instead of assuming a regular character grid.
FontMetricsProbe read_font_metrics(const char* path, const char* font_name);

// Reads FrontB.lzc from the external data folder, decompresses its outer JDLZ
// stream, selects the nested MainMenu.fng stream and reconstructs its first
// UI object tree. The implementation is bounded and keeps only the buffers
// required for the frontend screen; it does not load the complete game.
FngUiSummary read_main_menu_fng();

// Loads any named extracted FNG from FRONTEND/fng/ when the optional folder is
// packaged, then falls back to the same FNG inside FrontB.lzc. Reconstructs
// its object and MsgR receiver table; the caller owns only the bounded summary.
FngUiSummary read_frontend_fng(const char* fng_name);

// Writes a bounded, human-readable map for the supplied FNG summaries. The
// file is intended for Vita3K/VitaShell inspection while the state machine is
// being reconstructed; it contains raw Scrp offsets, object hashes, state
// visibility candidates and 640x480 canvas coordinates.
bool write_frontend_layout_map(const FngUiSummary* const* summaries,
                               std::size_t summary_count,
                               const char* output_path);

// Builds the language list from the files installed in LANGUAGES and loads
// the persisted choice from ux0:/data/nfsmw/language.cfg. Spanish is the
// default when no choice has been saved; English is the final fallback.
LanguageCatalog read_language_catalog();

// Changes the active language table and persists its id. The next call to
// read_main_menu_texts/read_font_metrics uses the selected .bin file.
bool select_language(std::uint32_t index);

// Resolves the four boot-menu labels from the active language table. These
// are the verified MAIN_* language hashes, not the MsgR routing IDs.
MainMenuTextSet read_main_menu_texts();

// Resolves a selected frontend item through the parsed Ru route table and
// returns the concrete navigation callback. If the current FNG has not yet
// yielded an exact receiver_index match, callback_found remains true only
// for the verified logical boot binding and exact_route_match is false. This
// keeps the port usable while the remaining Scrp/Ri semantics are validated.
FrontendDispatch resolve_frontend_callback(const FngUiSummary& fng,
                                           std::uint32_t selected);

} // namespace nfsmw::assets
