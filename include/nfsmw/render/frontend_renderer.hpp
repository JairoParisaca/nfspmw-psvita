#pragma once
#include "nfsmw/assets/resources.hpp"
#include "nfsmw/menu_asset_paths.hpp"
#include "nfsmw/frontend/screen.hpp"
#include <cstddef>
#include <cstdint>
namespace nfsmw::render {
using frontend::FrontendScreen;
// One explicit owner for the frontend's buffers. Allocate statically, not on
// the Vita stack. Copying would invalidate the stored font/material references.
class FrontendRenderer {
public:
    FrontendRenderer() = default;
    FrontendRenderer(const FrontendRenderer&) = delete;
    FrontendRenderer& operator=(const FrontendRenderer&) = delete;
    void initialize(const char* globala_path, const char* globalb_path,
                    const nfsmw::assets::LanguageCatalog& language_catalog);
    bool refresh_language_fonts(const nfsmw::assets::LanguageCatalog& languages);
    std::uint32_t* pixels() { return framebuffer; }
    void draw(const nfsmw::assets::FngUiSummary& fng,
              const nfsmw::assets::MainMenuTextSet& texts,
              const nfsmw::assets::LanguageCatalog& languages,
              FrontendScreen screen, unsigned selected, bool confirmed,
              bool profile_created);
    void video(const std::uint32_t* pixels, unsigned width, unsigned height);
private:
static constexpr unsigned kScreenWidth = 960;
static constexpr unsigned kScreenHeight = 544;
static constexpr unsigned kScreenPitch = kScreenWidth;
static constexpr unsigned kLogicalWidth = 640;
static constexpr unsigned kLogicalHeight = 480;
// FEng positions are authored in a 640x480 logical canvas. Do not stretch
// each axis independently to 960x544: that changes the original proportions
// and moves the car/logo relative to the menu. Keep a uniform 4:3 viewport
// centered in the Vita framebuffer; the surrounding pixels remain available
// for the crib background.
static constexpr unsigned kViewportHeight = kScreenHeight;
static constexpr unsigned kViewportWidth =
    (kViewportHeight * kLogicalWidth) / kLogicalHeight;
static constexpr unsigned kViewportLeft = (kScreenWidth - kViewportWidth) / 2u;
static constexpr unsigned kViewportTop = 0;
// Decode at half resolution for the Vita3K development path. The video is
// presented at 960x480 below, but scalar YUV conversion then touches four
// times fewer pixels. A future Vita GPU video path can restore full size.
static constexpr unsigned kVideoWidth = 480;
static constexpr unsigned kVideoHeight = 240;
static constexpr unsigned kVideoDisplayWidth = 960;
static constexpr unsigned kVideoDisplayHeight = 480;
static constexpr int kAudioBufferFrames = 1024;
// PlatformCrib.BIN is a standalone scene of about 10.6 MiB; the same buffer
// is reused for the platform and BMW so the Vita does not keep two copies.
static constexpr std::size_t kMenuCarGeometryCapacity = 12 * 1024 * 1024;
// GEOMETRY.BIN is made of several original LOD/material blocks. 64 was
// enough for the first probe but silently truncated later car parts.
static constexpr unsigned kMaxMenuCarMeshes = 256;
static constexpr unsigned kMaxMenuWorldMeshes = 96;
static constexpr unsigned kMaxMenuCarTriangles = 18000;
static constexpr unsigned kMaxPlatformMaterialTextures = 8;
static constexpr unsigned kMaxVehicleMaterialTextures = 8;
static constexpr unsigned kFrontendAssetCount = 12;
static constexpr std::size_t kFrontendAssetPixelCapacity = 512 * 512;

// The display API accepts a 32-bit A8B8G8R8 framebuffer. Keeping this buffer
// static and 256-byte aligned makes it suitable for the Vita display service.
alignas(256) std::uint32_t framebuffer[kScreenPitch * kScreenHeight];
// The original crib and BMW are rendered once into this scene layer.  The
// geometry buffer is intentionally reused between PlatformCrib.BIN and the
// BMW GEOMETRY.BIN, so keeping the composed framebuffer avoids reopening and
// reparsing both original files on every menu redraw.
alignas(256) std::uint32_t crib_scene_pixels[kScreenPitch * kScreenHeight];
bool crib_scene_layer_ready = false;
alignas(256) std::uint32_t mw_logo_pixels[512 * 128];
alignas(256) std::uint32_t frontend_logo_pixels[512 * 128];
alignas(256) std::uint32_t ea_pixels[64 * 32];
alignas(256) std::uint32_t base_poly_pixels[512 * 512];
alignas(256) std::uint32_t base_stripe_pixels[512 * 128];
alignas(256) std::uint32_t font_body_pixels[256 * 256];
alignas(256) std::uint32_t font_title_pixels[512 * 512];
alignas(256) std::uint32_t platform_texture_pixels[1024 * 1024];
alignas(256) std::uint32_t platform_floor_pixels[1024 * 1024];
// World meshes refer to materials by name (0x00134C02). Keep a small decoded
// cache so switching between BRICK1/FLOOR1/CONCRETE/etc. does not reopen and
// decompress the embedded PlatformCrib TPK every frame.
alignas(256) std::uint32_t platform_material_pixels[
    kMaxPlatformMaterialTextures][1024 * 1024];
alignas(256) std::uint32_t car_texture_pixels[1024 * 1024];
// Vehicle meshes reference several original material textures (BODY, MISC,
// INTERIOR, BADGING, etc.). Keep the cache generic so another vehicle can be
// selected later without adding a renderer or a texture table per car.
alignas(256) std::uint32_t vehicle_material_pixels[
    kMaxVehicleMaterialTextures][1024 * 1024];
// The small FrontB decorations are kept decoded so the menu can reuse them
// every frame without rescanning/decompressing the frontend archive.
alignas(256) std::uint32_t frontend_asset_pixels[
    kFrontendAssetCount][kFrontendAssetPixelCapacity];

alignas(16) std::uint8_t menu_car_geometry[kMenuCarGeometryCapacity];
alignas(256) float menu_car_depth[kScreenPitch * kScreenHeight];

const nfsmw::assets::TpkTextureProbe* active_body_font = nullptr;
const nfsmw::assets::TpkTextureProbe* active_title_font = nullptr;
const nfsmw::assets::FontMetricsProbe* active_body_metrics = nullptr;
const nfsmw::assets::FontMetricsProbe* active_title_metrics = nullptr;
const std::uint32_t* active_body_font_pixels = nullptr;
const std::uint32_t* active_title_font_pixels = nullptr;

nfsmw::assets::TpkTextureProbe frontend_asset_probes[kFrontendAssetCount]{};
nfsmw::assets::TpkTextureProbe platform_texture;
nfsmw::assets::TpkTextureProbe platform_floor_texture;
nfsmw::assets::TpkTextureProbe car_texture;
nfsmw::vita::MenuVehicleAssetPaths menu_vehicle_paths;
char active_world_path[128] =
    "FRONTEND/PLATFORMS/PlatformCrib.BIN";
const nfsmw::assets::TpkTextureProbe* active_geometry_texture = nullptr;
const std::uint32_t* active_geometry_texture_pixels = nullptr;
bool active_geometry_uses_platform_materials = false;
bool active_geometry_uses_vehicle_materials = false;
char active_vehicle_texture_path[128]{};

const char* kFrontendAssetNames[kFrontendAssetCount] = {
    "PC_key_1.tga", "PC_key_Q.tga", "Splatter_01.tga", "GRAF_04.tga",
    "ROGER_TAG_3.tga", "MW_GRIT_01.tga", "ARROW_SKINNIER.tga", "TAG_1.tga",
    "Main_Icon_Car_Select.tga", "Crosshair_Corner.tga",
    "Cross.tga", "Circle.tga",
};

struct MenuCarMesh {
    std::uint32_t index_offset = 0;
    std::uint32_t index_count = 0;
    std::uint32_t vertex_offset = 0;
    std::uint32_t vertex_count = 0;
    std::uint32_t vertex_stride = 36;
    char material_name[25]{};
};

struct MenuCarScene {
    bool load_attempted = false;
    bool loaded = false;
    bool bounds_initialized = false;
    std::size_t geometry_size = 0;
    unsigned mesh_count = 0;
    float min_x = 0.0f;
    float min_y = 0.0f;
    float min_z = 0.0f;
    float max_x = 0.0f;
    float max_y = 0.0f;
    float max_z = 0.0f;
    MenuCarMesh meshes[kMaxMenuCarMeshes]{};
};

MenuCarScene menu_car_scene;
#ifndef NFSMW_MENU_VEHICLE_DIRECTORY
#define NFSMW_MENU_VEHICLE_DIRECTORY "BMWM3GTRE46"
#endif
static constexpr char kMenuVehicleDirectory[] = NFSMW_MENU_VEHICLE_DIRECTORY;

// MainMenu.fng stores image positions as object centers.  The previous menu
// code used hand-tuned rectangles for the logo and car icon, which made the
// composition drift from the original whenever the logical canvas changed.
// Resolve the FNG resource request here and apply its inherited scale at the
// last possible moment, immediately before the 640x480 -> Vita transform.
struct FngImageSource {
    const nfsmw::assets::TpkTextureProbe* probe = nullptr;
    const std::uint32_t* pixels = nullptr;
};

static constexpr std::uint32_t kWorldRootTag = 0x80134000u;
static constexpr std::uint32_t kWorldInstanceGroupTag = 0x80134010u;
static constexpr std::uint32_t kWorldGeometryTag = 0x80134100u;
static constexpr std::uint32_t kWorldMeshHeaderTag = 0x00134900u;
static constexpr std::uint32_t kWorldExtraVertexBufferTag = 0x00134b01u;
static constexpr std::uint32_t kWorldVertexBufferTag = 0x00134b02u;
static constexpr std::uint32_t kWorldIndexBufferTag = 0x00134b03u;
static constexpr std::uint32_t kWorldMaterialTag = 0x00134c02u;

static constexpr unsigned kMaxWorldDescriptors = 64;
static constexpr unsigned kMaxWorldVertexStreams = 32;

struct WorldSubmeshDescriptor {
    std::uint32_t vertex_count = 0;
    std::uint32_t triangle_count = 0;
    std::uint32_t index_offset = 0;
    std::uint32_t index_count = 0;
    std::uint32_t render_flags = 0;
    // The 0x68-byte descriptor stores the material table index at +0x30.
    // It is not the ordinal of the descriptor in the geometry block.
    std::uint32_t material_index = 0;
    std::uint32_t stream_index = 0;
    std::uint32_t vertex_offset = 0;
};

struct WorldVertexStream {
    std::size_t offset = 0;
    std::size_t byte_count = 0;
    std::uint32_t vertex_count = 0;
    std::uint32_t vertex_stride = 0;
    bool used = false;
};

struct PlatformMaterialTexture {
    bool attempted = false;
    bool loaded = false;
    char material_name[25]{};
    nfsmw::assets::TpkTextureProbe probe;
};

PlatformMaterialTexture platform_material_cache[
    kMaxPlatformMaterialTextures]{};

struct VehicleMaterialTexture {
    bool attempted = false;
    bool loaded = false;
    char material_name[25]{};
    nfsmw::assets::TpkTextureProbe probe;
};

VehicleMaterialTexture vehicle_material_cache[kMaxVehicleMaterialTextures]{};


nfsmw::assets::TpkTextureProbe logo, ea, base_poly, base_stripe, font_body, font_title;
nfsmw::assets::FontMetricsProbe body_metrics, title_metrics;
const std::uint32_t* active_logo_pixels = nullptr;

    bool ensure_menu_vehicle_paths();
    unsigned logical_x(unsigned value);
    unsigned logical_y(unsigned value);
    void fill_rect_logical(unsigned left, unsigned top, unsigned width,
                       unsigned height, std::uint32_t color);
    FngImageSource frontend_fng_image_source(
    std::uint32_t resource_index,
    const nfsmw::assets::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::assets::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::assets::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local);
    bool draw_fng_image_object(
    const nfsmw::assets::FngUiSummary& fng,
    const nfsmw::assets::FngObject& object,
    const nfsmw::assets::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::assets::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::assets::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local);
    bool draw_fng_main_menu_images(
    const nfsmw::assets::FngUiSummary& fng,
    const nfsmw::assets::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::assets::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::assets::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local);
    void draw_frontend_panel(const nfsmw::assets::TpkTextureProbe& base_poly,
                         const std::uint32_t* base_poly_pixels_local,
                         unsigned left, unsigned top, unsigned width,
                         unsigned height, std::uint32_t fallback_color);
    void draw_frontend_stripe(const nfsmw::assets::TpkTextureProbe& base_stripe,
                          const std::uint32_t* base_stripe_pixels_local,
                          unsigned left, unsigned top, unsigned width,
                          unsigned height, std::uint32_t fallback_color);
    void fill_rect(unsigned left, unsigned top, unsigned width, unsigned height,
               std::uint32_t color);
    std::uint32_t display_rgba(std::uint8_t red, std::uint8_t green,
                           std::uint8_t blue, std::uint8_t alpha);
    std::uint32_t menu_car_u32(std::size_t offset);
    float menu_car_f32(std::size_t offset);
    bool menu_car_vertex_stream_plausible(std::size_t offset,
                                      std::size_t byte_count,
                                      std::size_t stride);
    bool menu_car_simple_vertex_stream_plausible(std::size_t offset,
                                             std::size_t byte_count);
    bool is_menu_car_geometry_chunk(std::uint32_t id);
    bool copy_world_material_name(const std::uint8_t* data, std::size_t size,
                              char* destination, std::size_t capacity);
    bool world_chunk_bounds(std::size_t offset, std::size_t end,
                        std::uint32_t size);
    bool world_padding_11(const std::uint8_t* data, std::size_t size);
    std::size_t world_padding_11_length(const std::uint8_t* data,
                                    std::size_t size);
    bool world_descriptor_flags(std::uint32_t flags);
    void add_menu_car_mesh(MenuCarScene& scene, const MenuCarMesh& mesh);
    bool load_menu_geometry_scene(const char* relative_path);
    bool load_menu_car_scene();
    void load_menu_car_texture();
    bool build_platform_tpk_name(const char* material_name, char* destination,
                             std::size_t capacity);
    nfsmw::assets::TpkTextureProbe read_named_world_texture(
    const char* world_path, const char* material_name, std::uint32_t* pixels,
    std::size_t pixel_capacity);
    void reset_platform_material_cache();
    void activate_platform_material(const MenuCarMesh& mesh);
    void reset_vehicle_material_cache();
    void activate_vehicle_material(const MenuCarMesh& mesh);
    bool load_menu_world_scene(const char* world_path, const char* background_name,
                           const char* floor_name);
    bool load_menu_platform_scene();
    int menu_car_screen_x(float logical_value);
    int menu_car_screen_y(float logical_value);
    bool rasterize_menu_car_triangle(float x0, float y0, float z0, float x1,
                                 float y1, float z1, float x2, float y2,
                                 float z2, std::uint32_t color,
                                 float u0 = 0.0f, float v0 = 0.0f,
                                 float u1 = 0.0f, float v1 = 0.0f,
                                 float u2 = 0.0f, float v2 = 0.0f,
                                 const nfsmw::assets::TpkTextureProbe* texture =
                                     nullptr,
                                 const std::uint32_t* texture_pixels =
                                     nullptr);
    unsigned draw_menu_geometry_scene(float logical_center_x, float logical_base_y,
                                  float target_width, float target_height,
                                  float angle, unsigned max_triangles,
                                  unsigned max_meshes);
    void draw_menu_world(const char* world_path, const char* background_name,
                     const char* floor_name);
    void draw_menu_platform();
    void draw_menu_car();
    [[maybe_unused]] void draw_checker(unsigned left, unsigned top, unsigned width,
                                   unsigned height, unsigned cell);
    [[maybe_unused]] void draw_texture(const std::uint32_t* pixels, unsigned width,
                                   unsigned height, unsigned left, unsigned top,
                                   unsigned scale);
    void draw_texture_logical(const std::uint32_t* pixels, unsigned width,
                          unsigned height, unsigned left, unsigned top,
                          unsigned target_width, unsigned target_height);
    int logical_signed_x(int value);
    int logical_signed_y(int value);
    void draw_texture_logical_signed(const std::uint32_t* pixels, unsigned width,
                                 unsigned height, int left, int top,
                                 unsigned target_width,
                                 unsigned target_height);
    void draw_video_frame(const std::uint32_t* pixels, unsigned width,
                      unsigned height);
    void glyph_rows(char value, std::uint8_t rows[7]);
    void draw_text(const char* text, unsigned left, unsigned top, unsigned scale,
               std::uint32_t color);
    void blend_font_pixel(unsigned left, unsigned top, unsigned width,
                      unsigned height, std::uint8_t alpha,
                      std::uint32_t color);
    void draw_font_text_logical(const char* text, unsigned left, unsigned top,
                            unsigned scale, std::uint32_t color,
                            const nfsmw::assets::TpkTextureProbe& font,
                            const std::uint32_t* pixels,
                            const nfsmw::assets::FontMetricsProbe& metrics);
    void draw_body_text(const char* text, unsigned left, unsigned top,
                    unsigned scale, std::uint32_t color);
    bool is_original_fng_metadata_label(const char* text);
    void draw_original_fng_labels(const nfsmw::assets::FngUiSummary& fng,
                              FrontendScreen screen);
    void draw_title_text(const char* text, unsigned left, unsigned top,
                     unsigned scale, std::uint32_t color);
    const char* frontend_screen_title(FrontendScreen screen);
    bool fng_has_text(const nfsmw::assets::FngUiSummary& fng, const char* text);
    void draw_pc_main_menu_overlay(
    const nfsmw::assets::MainMenuTextSet& texts, unsigned selected,
    const nfsmw::assets::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::assets::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local);
    void draw_fng_tree(const nfsmw::assets::FngUiSummary& fng,
                   const nfsmw::assets::MainMenuTextSet& texts,
                   const nfsmw::assets::LanguageCatalog& languages,
                   FrontendScreen screen,
                   unsigned selected, bool confirmed,
                   bool profile_created,
                   const nfsmw::assets::TpkTextureProbe& base_poly,
                   const std::uint32_t* base_poly_pixels_local,
                   const nfsmw::assets::TpkTextureProbe& base_stripe,
                   const std::uint32_t* base_stripe_pixels_local);
    void draw_scene_screen(bool active, bool bun_ok, bool frontend_ok,
                       unsigned selected, bool confirmed,
                       const nfsmw::assets::TpkTextureProbe& logo,
                       const std::uint32_t* logo_pixels,
                       const nfsmw::assets::TpkTextureProbe& ea,
                       const std::uint32_t* ea_pixels_local,
                       const nfsmw::assets::TpkTextureProbe& base_poly,
                       const std::uint32_t* base_poly_pixels_local,
                       const nfsmw::assets::TpkTextureProbe& base_stripe,
                       const std::uint32_t* base_stripe_pixels_local,
                       const nfsmw::assets::FngUiSummary& fng,
                       const nfsmw::assets::MainMenuTextSet& texts,
                       const nfsmw::assets::LanguageCatalog& languages,
                       FrontendScreen screen, bool profile_created);
};
}
