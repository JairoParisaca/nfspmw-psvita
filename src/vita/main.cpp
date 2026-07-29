#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/audioout.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "nfsmw/vita_io.hpp"
#include "nfsmw/menu_asset_paths.hpp"
#include "nfsmw/vita_video.hpp"

namespace {

constexpr unsigned kScreenWidth = 960;
constexpr unsigned kScreenHeight = 544;
constexpr unsigned kScreenPitch = kScreenWidth;
constexpr unsigned kLogicalWidth = 640;
constexpr unsigned kLogicalHeight = 480;
// FEng positions are authored in a 640x480 logical canvas. Do not stretch
// each axis independently to 960x544: that changes the original proportions
// and moves the car/logo relative to the menu. Keep a uniform 4:3 viewport
// centered in the Vita framebuffer; the surrounding pixels remain available
// for the crib background.
constexpr unsigned kViewportHeight = kScreenHeight;
constexpr unsigned kViewportWidth =
    (kViewportHeight * kLogicalWidth) / kLogicalHeight;
constexpr unsigned kViewportLeft = (kScreenWidth - kViewportWidth) / 2u;
constexpr unsigned kViewportTop = 0;
// Decode at half resolution for the Vita3K development path. The video is
// presented at 960x480 below, but scalar YUV conversion then touches four
// times fewer pixels. A future Vita GPU video path can restore full size.
constexpr unsigned kVideoWidth = 480;
constexpr unsigned kVideoHeight = 240;
constexpr unsigned kVideoDisplayWidth = 960;
constexpr unsigned kVideoDisplayHeight = 480;
constexpr int kAudioBufferFrames = 1024;
// PlatformCrib.BIN is a standalone scene of about 10.6 MiB; the same buffer
// is reused for the platform and BMW so the Vita does not keep two copies.
constexpr std::size_t kMenuCarGeometryCapacity = 12 * 1024 * 1024;
// GEOMETRY.BIN is made of several original LOD/material blocks. 64 was
// enough for the first probe but silently truncated later car parts.
constexpr unsigned kMaxMenuCarMeshes = 256;
constexpr unsigned kMaxMenuWorldMeshes = 96;
constexpr unsigned kMaxMenuCarTriangles = 18000;
constexpr unsigned kMaxPlatformMaterialTextures = 8;
constexpr unsigned kMaxVehicleMaterialTextures = 8;
constexpr unsigned kFrontendAssetCount = 12;
constexpr std::size_t kFrontendAssetPixelCapacity = 512 * 512;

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
alignas(256) std::uint32_t video_pixels[kVideoWidth * kVideoHeight];
alignas(16) std::uint8_t menu_car_geometry[kMenuCarGeometryCapacity];
alignas(256) float menu_car_depth[kScreenPitch * kScreenHeight];

const nfsmw::vita::TpkTextureProbe* active_body_font = nullptr;
const nfsmw::vita::TpkTextureProbe* active_title_font = nullptr;
const nfsmw::vita::FontMetricsProbe* active_body_metrics = nullptr;
const nfsmw::vita::FontMetricsProbe* active_title_metrics = nullptr;
const std::uint32_t* active_body_font_pixels = nullptr;
const std::uint32_t* active_title_font_pixels = nullptr;

nfsmw::vita::TpkTextureProbe frontend_asset_probes[kFrontendAssetCount]{};
nfsmw::vita::TpkTextureProbe platform_texture;
nfsmw::vita::TpkTextureProbe platform_floor_texture;
nfsmw::vita::TpkTextureProbe car_texture;
nfsmw::vita::MenuVehicleAssetPaths menu_vehicle_paths;
char active_world_path[128] =
    "FRONTEND/PLATFORMS/PlatformCrib.BIN";
const nfsmw::vita::TpkTextureProbe* active_geometry_texture = nullptr;
const std::uint32_t* active_geometry_texture_pixels = nullptr;
bool active_geometry_uses_platform_materials = false;
bool active_geometry_uses_vehicle_materials = false;
char active_vehicle_texture_path[128]{};

void reset_vehicle_material_cache();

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
constexpr char kMenuVehicleDirectory[] = NFSMW_MENU_VEHICLE_DIRECTORY;

bool ensure_menu_vehicle_paths() {
    return menu_vehicle_paths.geometry[0] != '\0' ||
           nfsmw::vita::make_menu_vehicle_asset_paths(
               kMenuVehicleDirectory, menu_vehicle_paths);
}

unsigned logical_x(unsigned value) {
    return kViewportLeft + (value * kViewportWidth) / kLogicalWidth;
}

unsigned logical_y(unsigned value) {
    return kViewportTop + (value * kViewportHeight) / kLogicalHeight;
}

void fill_rect(unsigned left, unsigned top, unsigned width, unsigned height,
               std::uint32_t color);

void fill_rect_logical(unsigned left, unsigned top, unsigned width,
                       unsigned height, std::uint32_t color) {
    const unsigned output_left = logical_x(left);
    const unsigned output_top = logical_y(top);
    const unsigned output_right = logical_x(left + width);
    const unsigned output_bottom = logical_y(top + height);
    fill_rect(output_left, output_top,
              output_right > output_left ? output_right - output_left : 1,
              output_bottom > output_top ? output_bottom - output_top : 1,
              color);
}

void draw_texture_logical(const std::uint32_t* pixels, unsigned width,
                          unsigned height, unsigned left, unsigned top,
                          unsigned target_width, unsigned target_height);

void draw_texture_logical_signed(const std::uint32_t* pixels, unsigned width,
                                 unsigned height, int left, int top,
                                 unsigned target_width,
                                 unsigned target_height);

// MainMenu.fng stores image positions as object centers.  The previous menu
// code used hand-tuned rectangles for the logo and car icon, which made the
// composition drift from the original whenever the logical canvas changed.
// Resolve the FNG resource request here and apply its inherited scale at the
// last possible moment, immediately before the 640x480 -> Vita transform.
struct FngImageSource {
    const nfsmw::vita::TpkTextureProbe* probe = nullptr;
    const std::uint32_t* pixels = nullptr;
};

FngImageSource frontend_fng_image_source(
    std::uint32_t resource_index,
    const nfsmw::vita::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::vita::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::vita::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local) {
    switch (resource_index) {
    case 2:
        return {&base_poly, base_poly_pixels_local};
    case 3:
        return {&base_stripe, base_stripe_pixels_local};
    case 15:
        return {&logo, logo_pixels};
    case 4: case 5: case 6: case 7: case 8: case 9: case 10: case 11:
    case 13: case 14: case 16: case 17: {
        // The frontend_asset_* arrays start at resource 4, but resource 12
        // is FONT_MW_TITLE and therefore is intentionally not in that array.
        unsigned asset_index = 0;
        switch (resource_index) {
        case 4: asset_index = 0; break;
        case 5: asset_index = 1; break;
        case 6: asset_index = 2; break;
        case 7: asset_index = 3; break;
        case 8: asset_index = 4; break;
        case 9: asset_index = 5; break;
        case 10: asset_index = 6; break;
        case 11: asset_index = 7; break;
        case 13: asset_index = 8; break;
        case 14: asset_index = 9; break;
        case 16: asset_index = 10; break;
        case 17: asset_index = 11; break;
        default: break;
        }
        return {&frontend_asset_probes[asset_index],
                frontend_asset_pixels[asset_index]};
    }
    default:
        return {};
    }
}

bool draw_fng_image_object(
    const nfsmw::vita::FngUiSummary& fng,
    const nfsmw::vita::FngObject& object,
    const nfsmw::vita::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::vita::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::vita::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local) {
    if (object.type != 1 || object.resource_index == 0xffffffffu) {
        return false;
    }

    // Some FrontB image nodes carry no SAD position of their own: their
    // position and scale are inherited from a container (for example the
    // MW_Logo node is child of the x=448,y=59 alignment container). Resolve
    // that parent chain instead of replacing the FNG layout with a guessed
    // rectangle.
    float canvas_x = object.canvas_x;
    float canvas_y = object.canvas_y;
    float scale_x = object.scale_x > 0.01f ? object.scale_x : 1.0f;
    float scale_y = object.scale_y > 0.01f ? object.scale_y : 1.0f;
    bool have_anchor = object.has_world_position;
    std::uint32_t parent_id = object.parent_id;
    for (unsigned depth = 0; !have_anchor && depth < 8u; ++depth) {
        if (parent_id == 0u) {
            break;
        }
        const nfsmw::vita::FngObject* parent = nullptr;
        for (std::size_t candidate = 0; candidate < fng.object_count;
             ++candidate) {
            if (fng.objects[candidate].node_id == parent_id) {
                parent = &fng.objects[candidate];
                break;
            }
        }
        if (parent == nullptr) {
            break;
        }
        if (parent->has_world_position) {
            canvas_x = parent->canvas_x;
            canvas_y = parent->canvas_y;
            scale_x *= parent->scale_x > 0.01f ? parent->scale_x : 1.0f;
            scale_y *= parent->scale_y > 0.01f ? parent->scale_y : 1.0f;
            have_anchor = true;
        }
        parent_id = parent->parent_id;
    }
    if (!have_anchor) {
        return false;
    }
    const FngImageSource source = frontend_fng_image_source(
        object.resource_index, logo, logo_pixels, base_poly,
        base_poly_pixels_local, base_stripe, base_stripe_pixels_local);
    if (source.probe == nullptr || source.pixels == nullptr ||
        !source.probe->texture_ok || source.probe->width == 0 ||
        source.probe->height == 0) {
        return false;
    }

    unsigned target_width = static_cast<unsigned>(
        std::lround(static_cast<float>(source.probe->width) * scale_x));
    unsigned target_height = static_cast<unsigned>(
        std::lround(static_cast<float>(source.probe->height) * scale_y));
    if (target_width == 0 || target_height == 0) {
        return false;
    }

    // A SAD position belongs to the object anchor.  For image children in
    // demonstrate this), so use a signed centred rectangle.  This also
    // handles resources that are intentionally partially off-canvas.
    const int left = static_cast<int>(std::lround(canvas_x)) -
                     static_cast<int>(target_width / 2u);
    const int top = static_cast<int>(std::lround(canvas_y)) -
                    static_cast<int>(target_height / 2u);
    draw_texture_logical_signed(source.pixels, source.probe->width,
                                source.probe->height, left, top,
                                target_width, target_height);
    return true;
}

bool draw_fng_main_menu_images(
    const nfsmw::vita::FngUiSummary& fng,
    const nfsmw::vita::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::vita::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::vita::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local) {
    bool drawn = false;
    // MainMenu.fng contains alternate screens and diagnostic/statistics
    // objects.  Draw only resources whose parsed FI candidate is visible.
    // MW_Logo is the exception: its image node has If=0 because the state
    // machine selects it through the parent container, so the original logo
    // is always emitted for the main composition.
    for (std::size_t index = 0; index < fng.object_count; ++index) {
        const nfsmw::vita::FngObject& object = fng.objects[index];
        // Resolve every drawable resource declared by MainMenu.fng. The
        // renderer must not invent a panel/icon when an original request is
        // absent; unresolved resources are simply skipped below.
        if (object.resource_index < 2u || object.resource_index > 17u ||
            object.resource_index == 12u) {
            continue;
        }
        if (object.resource_index != 15 && !object.visible_candidate) {
            continue;
        }
        if (draw_fng_image_object(fng, object, logo, logo_pixels,
                                   base_poly, base_poly_pixels_local,
                                   base_stripe, base_stripe_pixels_local)) {
            drawn = true;
        }
    }
    return drawn;
}

void draw_frontend_panel(const nfsmw::vita::TpkTextureProbe& base_poly,
                         const std::uint32_t* base_poly_pixels_local,
                         unsigned left, unsigned top, unsigned width,
                         unsigned height, std::uint32_t fallback_color) {
    // BasePoly is an original FEng resource. If it is unavailable, draw
    // nothing; a synthetic rectangle would hide the real loading failure.
    (void)fallback_color;
    if (base_poly.texture_ok) {
        draw_texture_logical(base_poly_pixels_local, base_poly.width,
                             base_poly.height, left, top, width, height);
    }
}

void draw_frontend_stripe(const nfsmw::vita::TpkTextureProbe& base_stripe,
                          const std::uint32_t* base_stripe_pixels_local,
                          unsigned left, unsigned top, unsigned width,
                          unsigned height, std::uint32_t fallback_color) {
    // BaseStripe carries the original frontend rule/highlight treatment.
    // Never replace it with a generated solid-color bar.
    (void)fallback_color;
    if (base_stripe.texture_ok) {
        draw_texture_logical(base_stripe_pixels_local, base_stripe.width,
                             base_stripe.height, left, top, width, height);
    }
}

void fill_rect(unsigned left, unsigned top, unsigned width, unsigned height,
               std::uint32_t color) {
    for (unsigned y = top; y < top + height && y < kScreenHeight; ++y) {
        for (unsigned x = left; x < left + width && x < kScreenWidth; ++x) {
            framebuffer[y * kScreenPitch + x] = color;
        }
    }
}

std::uint32_t display_rgba(std::uint8_t red, std::uint8_t green,
                           std::uint8_t blue, std::uint8_t alpha) {
    return static_cast<std::uint32_t>(red) |
           (static_cast<std::uint32_t>(green) << 8u) |
           (static_cast<std::uint32_t>(blue) << 16u) |
           (static_cast<std::uint32_t>(alpha) << 24u);
}

std::uint32_t menu_car_u32(std::size_t offset) {
    if (offset + sizeof(std::uint32_t) > menu_car_scene.geometry_size) {
        return 0;
    }
    return static_cast<std::uint32_t>(menu_car_geometry[offset]) |
           (static_cast<std::uint32_t>(menu_car_geometry[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(menu_car_geometry[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(menu_car_geometry[offset + 3]) << 24u);
}

float menu_car_f32(std::size_t offset) {
    const std::uint32_t bits = menu_car_u32(offset);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool menu_car_vertex_stream_plausible(std::size_t offset,
                                      std::size_t byte_count,
                                      std::size_t stride) {
    if (stride < 12u || byte_count < stride || byte_count % stride != 0u ||
        offset > menu_car_scene.geometry_size ||
        byte_count > menu_car_scene.geometry_size - offset) {
        return false;
    }

    auto plausible_position = [](float x, float y, float z) {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
               std::fabs(x) < 20000.0f && std::fabs(y) < 20000.0f &&
               std::fabs(z) < 20000.0f;
    };
    if (!plausible_position(menu_car_f32(offset),
                            menu_car_f32(offset + 4u),
                            menu_car_f32(offset + 8u))) {
        return false;
    }
    return byte_count < stride * 2u ||
           plausible_position(menu_car_f32(offset + stride),
                              menu_car_f32(offset + stride + 4u),
                              menu_car_f32(offset + stride + 8u));
}

bool menu_car_simple_vertex_stream_plausible(std::size_t offset,
                                             std::size_t byte_count) {
    return menu_car_vertex_stream_plausible(offset, byte_count, 36u);
}

bool is_menu_car_geometry_chunk(std::uint32_t id) {
    const std::uint32_t prefix = id & 0x7fffff00u;
    return prefix == 0x00134000u || prefix == 0x00134100u ||
           prefix == 0x00134900u || prefix == 0x00134b00u ||
           prefix == 0x00134c00u || prefix == 0x00131600u ||
           prefix == 0x00139600u || prefix == 0x0013d200u ||
           prefix == 0x0013f500u;
}

constexpr std::uint32_t kWorldRootTag = 0x80134000u;
constexpr std::uint32_t kWorldInstanceGroupTag = 0x80134010u;
constexpr std::uint32_t kWorldGeometryTag = 0x80134100u;
constexpr std::uint32_t kWorldMeshHeaderTag = 0x00134900u;
constexpr std::uint32_t kWorldExtraVertexBufferTag = 0x00134b01u;
constexpr std::uint32_t kWorldVertexBufferTag = 0x00134b02u;
constexpr std::uint32_t kWorldIndexBufferTag = 0x00134b03u;
constexpr std::uint32_t kWorldMaterialTag = 0x00134c02u;

constexpr unsigned kMaxWorldDescriptors = 64;
constexpr unsigned kMaxWorldVertexStreams = 32;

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
    nfsmw::vita::TpkTextureProbe probe;
};

PlatformMaterialTexture platform_material_cache[
    kMaxPlatformMaterialTextures]{};

bool copy_world_material_name(const std::uint8_t* data, std::size_t size,
                              char* destination, std::size_t capacity) {
    if (data == nullptr || destination == nullptr || capacity < 2u) {
        return false;
    }
    destination[0] = '\0';

    // 0x00134C02 payloads are ASCII descriptors. They may have a short
    // alignment prefix and a trailing 0x10 marker, so keep only the first
    // printable run instead of treating the complete payload as a C string.
    std::size_t begin = 0;
    while (begin < size && (data[begin] < 0x20u || data[begin] > 0x7eu)) {
        ++begin;
    }
    if (begin == size) {
        return false;
    }
    std::size_t length = 0;
    while (begin + length < size && data[begin + length] >= 0x20u &&
           data[begin + length] <= 0x7eu) {
        ++length;
    }
    if (length == 0u) {
        return false;
    }
    if (length >= capacity) {
        length = capacity - 1u;
    }
    std::memcpy(destination, data + begin, length);
    destination[length] = '\0';
    return true;
}

bool world_chunk_bounds(std::size_t offset, std::size_t end,
                        std::uint32_t size) {
    return offset <= end && end - offset >= 8u &&
           static_cast<std::size_t>(size) <= end - offset - 8u;
}

bool world_padding_11(const std::uint8_t* data, std::size_t size) {
    if (data == nullptr || size < 8u) {
        return false;
    }
    for (std::size_t i = 0; i < 8u; ++i) {
        if (data[i] != 0x11u) {
            return false;
        }
    }
    return true;
}

std::size_t world_padding_11_length(const std::uint8_t* data,
                                    std::size_t size) {
    if (data == nullptr) {
        return 0u;
    }
    std::size_t length = 0u;
    while (length + 4u <= size && data[length] == 0x11u &&
           data[length + 1u] == 0x11u && data[length + 2u] == 0x11u &&
           data[length + 3u] == 0x11u) {
        length += 4u;
    }
    return length;
}

bool world_descriptor_flags(std::uint32_t flags) {
    return flags == 0x00004000u || flags == 0x00224000u ||
           flags == 0x002a4000u || flags == 0x00004180u;
}

void add_menu_car_mesh(MenuCarScene& scene, const MenuCarMesh& mesh) {
    const char* mat = mesh.material_name;
    if (std::strstr(mat, "SKY") || std::strstr(mat, "SHADOW") ||
        std::strstr(mat, "LIGHTRAY") || std::strstr(mat, "DAMAGE") ||
        std::strstr(mat, "COLLISION") ||
        std::strstr(mat, "BLINKING") || std::strstr(mat, "TRANSPARENT") ||
        std::strstr(mat, "iHAVENOCLUE") || std::strstr(mat, "Shadow_test")) {
        return; // Omitir esta malla para que no tape la cámara ni deforme el coche
    }
    if (scene.mesh_count >= kMaxMenuCarMeshes || mesh.index_count < 3 ||
        mesh.vertex_count == 0 ||
        static_cast<std::size_t>(mesh.index_offset) +
                static_cast<std::size_t>(mesh.index_count) * 2u >
            scene.geometry_size ||
        static_cast<std::size_t>(mesh.vertex_offset) +
                static_cast<std::size_t>(mesh.vertex_count) *
                    mesh.vertex_stride >
            scene.geometry_size) {
        return;
    }
    scene.meshes[scene.mesh_count++] = mesh;
    for (std::uint32_t vertex = 0; vertex < mesh.vertex_count; ++vertex) {
        const std::size_t offset = static_cast<std::size_t>(mesh.vertex_offset) +
                                   static_cast<std::size_t>(vertex) *
                                       mesh.vertex_stride;
        const float x = menu_car_f32(offset);
        const float y = menu_car_f32(offset + 4u);
        const float z = menu_car_f32(offset + 8u);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
            continue;
        }
        if (!scene.bounds_initialized) {
            scene.min_x = scene.max_x = x;
            scene.min_y = scene.max_y = y;
            scene.min_z = scene.max_z = z;
            scene.bounds_initialized = true;
        } else {
            scene.min_x = x < scene.min_x ? x : scene.min_x;
            scene.min_y = y < scene.min_y ? y : scene.min_y;
            scene.min_z = z < scene.min_z ? z : scene.min_z;
            scene.max_x = x > scene.max_x ? x : scene.max_x;
            scene.max_y = y > scene.max_y ? y : scene.max_y;
            scene.max_z = z > scene.max_z ? z : scene.max_z;
        }
    }
}

bool load_menu_geometry_scene(const char* relative_path) {
    if (menu_car_scene.load_attempted) {
        return menu_car_scene.loaded;
    }
    menu_car_scene.load_attempted = true;

    char path[128]{};
    if (!nfsmw::vita::resolve_data_path(relative_path, path, sizeof(path))) {
        return false;
    }
    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return false;
    }
    const SceOff file_end = sceIoLseek(file, 0, SCE_SEEK_END);
    if (file_end <= 0 ||
        static_cast<std::uint64_t>(file_end) > kMenuCarGeometryCapacity) {
        sceIoClose(file);
        return false;
    }
    menu_car_scene.geometry_size = static_cast<std::size_t>(file_end);
    if (sceIoLseek(file, 0, SCE_SEEK_SET) < 0 ||
        sceIoRead(file, menu_car_geometry,
                  static_cast<unsigned>(menu_car_scene.geometry_size)) !=
            static_cast<int>(menu_car_scene.geometry_size)) {
        sceIoClose(file);
        menu_car_scene.geometry_size = 0;
        return false;
    }
    sceIoClose(file);

    // PlatformCrib/CAR_LOT/SAFEHOUSE use a hierarchical world container,
    // not the flat 0x134B chunk stream used by the BMW GEOMETRY.BIN. Its
    // root is 0x80134000 and every child must be advanced by 8 + size.
    // Dispatch this format before the legacy scanner so it cannot become
    // desynchronised by interpreting the fixed header as a BPACK.
    if (menu_car_u32(0) == kWorldRootTag) {
        const std::uint32_t root_size = menu_car_u32(4);
        const std::size_t root_payload = 8u;
        const std::size_t root_end = root_payload + root_size;
        if (root_end <= menu_car_scene.geometry_size &&
            menu_car_scene.geometry_size >= 0xB8u &&
            menu_car_u32(0xB0u) == 0x00134003u) {
            const std::uint32_t manifest_size = menu_car_u32(0xB4u);
            const std::size_t body_start = 0xB8u + manifest_size;
            const std::size_t body_end =
                std::min(root_end, menu_car_scene.geometry_size);

              // One world group contains one instance header, an ID reference,
              // and a 0x80134100 geometry block. The instance's name and
              // manifest ID are not needed by the rasterizer, but each
              // geometry block carries a 0x00134C02 material descriptor. Keep
              // that real name with the mesh so the embedded PlatformCrib TPK
              // can be selected per object.
            for (std::size_t group = body_start;
                 group + 8u <= body_end;) {
                const std::uint32_t group_tag = menu_car_u32(group);
                const std::uint32_t group_size = menu_car_u32(group + 4u);
                if (!world_chunk_bounds(group, body_end, group_size)) {
                    break;
                }
                const std::size_t group_payload = group + 8u;
                const std::size_t group_end = group_payload + group_size;
                if (group_tag == kWorldInstanceGroupTag) {
                    for (std::size_t instance = group_payload;
                         instance + 8u <= group_end;) {
                        const std::uint32_t instance_tag =
                            menu_car_u32(instance);
                        const std::uint32_t instance_size =
                            menu_car_u32(instance + 4u);
                        if (!world_chunk_bounds(instance, group_end,
                                                instance_size)) {
                            break;
                        }
                        const std::size_t instance_payload = instance + 8u;
                        const std::size_t instance_end =
                            instance_payload + instance_size;
                        if (instance_tag == kWorldGeometryTag) {
                            WorldSubmeshDescriptor descriptors[
                                kMaxWorldDescriptors]{};
                            unsigned descriptor_count = 0u;
                            WorldVertexStream streams[kMaxWorldVertexStreams]{};
                            unsigned stream_count = 0u;
                            char material_names[kMaxWorldDescriptors][25]{};
                            unsigned material_count = 0u;
                            std::size_t index_offset = 0u;
                            std::size_t index_bytes = 0u;

                            for (std::size_t mesh = instance_payload;
                                 mesh + 8u <= instance_end;) {
                                const std::uint32_t mesh_tag =
                                    menu_car_u32(mesh);
                                const std::uint32_t mesh_size =
                                    menu_car_u32(mesh + 4u);
                                if (!world_chunk_bounds(mesh, instance_end,
                                                        mesh_size)) {
                                    break;
                                }
                                const std::size_t mesh_payload = mesh + 8u;
                                if (mesh_tag == kWorldVertexBufferTag &&
                                    mesh_size >= 8u + 0x68u &&
                                    world_padding_11(
                                        menu_car_geometry + mesh_payload,
                                        mesh_size) &&
                                    world_descriptor_flags(
                                        menu_car_u32(mesh_payload + 0x40u))) {
                                    // 0x00134B02 is the descriptor table for
                                    // world geometry. The first record begins
                                    // after exactly eight 0x11 bytes and each
                                    // record is 0x68 bytes. The first record's
                                    // render flags are checked against the
                                    // values observed in all 15 original
                                    // PlatformCrib geometry blocks.
                                    const std::size_t descriptor_bytes =
                                        mesh_size - 8u;
                                    if (descriptor_bytes % 0x68u == 0u) {
                                        const unsigned count = static_cast<
                                            unsigned>(descriptor_bytes / 0x68u);
                                        const unsigned limit =
                                            count < kMaxWorldDescriptors
                                                ? count : kMaxWorldDescriptors;
                                        for (unsigned i = 0u; i < limit; ++i) {
                                            const std::size_t descriptor =
                                                mesh_payload + 8u +
                                                static_cast<std::size_t>(i) *
                                                    0x68u;
                                            const std::uint32_t flags =
                                                menu_car_u32(descriptor + 0x38u);
                                            const std::uint32_t vertices =
                                                menu_car_u32(descriptor + 0x3cu);
                                            const std::uint32_t triangles =
                                                menu_car_u32(descriptor + 0x40u);
                                            const std::uint32_t indices =
                                                menu_car_u32(descriptor + 0x5cu);
                                            if (!world_descriptor_flags(flags) ||
                                                vertices == 0u || triangles == 0u ||
                                                indices != triangles * 3u) {
                                                continue;
                                            }
                                            WorldSubmeshDescriptor& output =
                                                descriptors[descriptor_count++];
                                            output.vertex_count = vertices;
                                            output.triangle_count = triangles;
                                            output.index_offset =
                                                menu_car_u32(descriptor + 0x44u);
                                            output.index_count = indices;
                                            output.render_flags = flags;
                                            output.material_index =
                                                menu_car_u32(descriptor + 0x30u);
                                            output.stream_index =
                                                menu_car_u32(descriptor + 0x34u);
                                            output.vertex_offset =
                                                menu_car_u32(descriptor + 0x48u);
                                        }
                                    }
                                } else if (mesh_tag ==
                                               kWorldExtraVertexBufferTag &&
                                           mesh_size >= 36u) {
                                     // Keep the raw stream until the
                                     // descriptor group is known. Divisibility
                                     // by 36 alone is not enough: the same
                                     // payload can also be divisible by 12,
                                     // 32, 40, 48 or 64, and some 4B01 blocks
                                     // are normal/auxiliary streams.
                                     const std::size_t prefix =
                                         world_padding_11_length(
                                             menu_car_geometry + mesh_payload,
                                            mesh_size);
                                    const std::size_t bytes =
                                        mesh_size >= prefix
                                            ? mesh_size - prefix : 0u;
                                     if (stream_count < kMaxWorldVertexStreams &&
                                         bytes >= 12u) {
                                         WorldVertexStream& stream =
                                             streams[stream_count++];
                                         stream.offset = mesh_payload + prefix;
                                         stream.byte_count = bytes;
                                     }
                                } else if (mesh_tag == kWorldIndexBufferTag &&
                                           mesh_size > 0u) {
                                    const std::size_t prefix =
                                        world_padding_11(
                                            menu_car_geometry + mesh_payload,
                                            mesh_size) ? 8u : 0u;
                                    if (mesh_size >= prefix &&
                                        ((mesh_size - prefix) % 2u) == 0u) {
                                        index_offset = mesh_payload + prefix;
                                        index_bytes = mesh_size - prefix;
                                    }
                                } else if (mesh_tag == kWorldMaterialTag &&
                                           material_count <
                                               kMaxWorldDescriptors) {
                                    (void)copy_world_material_name(
                                        menu_car_geometry + mesh_payload,
                                        mesh_size,
                                        material_names[material_count],
                                        sizeof(material_names[material_count]));
                                    if (material_names[material_count][0] != '\0') {
                                        ++material_count;
                                    }
                                }
                                mesh = mesh_payload + mesh_size;
                            }

                            if (descriptor_count != 0u && index_bytes != 0u) {
                                auto descriptor_index_min =
                                    [&](const WorldSubmeshDescriptor& desc,
                                        std::uint32_t& minimum) {
                                        const std::size_t begin =
                                            static_cast<std::size_t>(
                                                desc.index_offset) * 2u;
                                        const std::size_t bytes =
                                            static_cast<std::size_t>(
                                                desc.index_count) * 2u;
                                        if (begin > index_bytes ||
                                            bytes > index_bytes - begin ||
                                            desc.index_count == 0u) {
                                            return false;
                                        }
                                        minimum = 0xffffu;
                                        for (std::size_t cursor = begin;
                                             cursor < begin + bytes;
                                             cursor += 2u) {
                                            const std::uint32_t value =
                                                static_cast<std::uint32_t>(
                                                    menu_car_geometry[
                                                        index_offset + cursor] |
                                                    (static_cast<std::uint32_t>(
                                                         menu_car_geometry[
                                                             index_offset +
                                                             cursor + 1u])
                                                     << 8u));
                                            minimum = value < minimum ? value
                                                                      : minimum;
                                        }
                                        return minimum != 0xffffu;
                                    };

                                // An index range whose minimum is zero starts
                                // a local vertex group. Later ranges in that
                                // group use the accumulated vertex base. This
                                // is directly observable in PlatformCrib: the
                                // first group is 299 vertices, the next 357,
                                // etc. Match the group size to a validated
                                // 36-byte stream before creating draw meshes.
                                unsigned group_start = 0u;
                                while (group_start < descriptor_count) {
                                    unsigned group_end = group_start + 1u;
                                    std::uint32_t group_vertices =
                                        descriptors[group_start].vertex_count;
                                    while (group_end < descriptor_count) {
                                        const WorldSubmeshDescriptor& next =
                                            descriptors[group_end];
                                        std::uint32_t minimum = 0xffffu;
                                        if (!descriptor_index_min(next, minimum)) {
                                            break;
                                        }
                                        if (minimum == 0u) {
                                            break;
                                        }
                                        group_vertices += next.vertex_count;
                                        ++group_end;
                                    }

                                     WorldVertexStream* stream = nullptr;
                                     for (unsigned stream_index = 0u;
                                          stream_index < stream_count;
                                          ++stream_index) {
                                         if (streams[stream_index].used) {
                                             continue;
                                         }
                                         for (const std::size_t candidate :
                                              {36u, 32u, 40u, 48u, 64u}) {
                                             if (streams[stream_index].byte_count %
                                                     candidate != 0u ||
                                                 streams[stream_index].byte_count /
                                                     candidate != group_vertices ||
                                                 !menu_car_vertex_stream_plausible(
                                                     streams[stream_index].offset,
                                                     streams[stream_index].byte_count,
                                                     candidate)) {
                                                 continue;
                                             }
                                             streams[stream_index].vertex_count =
                                                 group_vertices;
                                             streams[stream_index].vertex_stride =
                                                 static_cast<std::uint32_t>(candidate);
                                             stream = &streams[stream_index];
                                             break;
                                         }
                                         if (stream != nullptr) {
                                             break;
                                         }
                                     }
                                    if (stream != nullptr) {
                                        stream->used = true;
                                        for (unsigned descriptor_index = group_start;
                                             descriptor_index < group_end;
                                             ++descriptor_index) {
                                            const WorldSubmeshDescriptor& desc =
                                                descriptors[descriptor_index];
                                            if (static_cast<std::size_t>(desc.index_offset) *
                                                    2u +
                                                    static_cast<std::size_t>(
                                                        desc.index_count) * 2u >
                                                index_bytes) {
                                                continue;
                                            }
                                            MenuCarMesh world_mesh;
                                            world_mesh.vertex_offset =
                                                static_cast<std::uint32_t>(
                                                    stream->offset);
                                             world_mesh.vertex_count =
                                                 stream->vertex_count;
                                             world_mesh.vertex_stride =
                                                 stream->vertex_stride;
                                            world_mesh.index_offset =
                                                static_cast<std::uint32_t>(
                                                    index_offset +
                                                    static_cast<std::size_t>(
                                                        desc.index_offset) * 2u);
                                            world_mesh.index_count =
                                                desc.index_count;
                                            const unsigned material_index =
                                                desc.material_index < material_count
                                                    ? desc.material_index
                                                    : descriptor_index;
                                            if (material_index < material_count) {
                                                std::memcpy(
                                                    world_mesh.material_name,
                                                    material_names[material_index],
                                                    sizeof(world_mesh.material_name));
                                            }
                                            add_menu_car_mesh(menu_car_scene,
                                                              world_mesh);
                                        }
                                    }
                                    group_start = group_end;
                                }
                            }
                        }
                        instance = instance_payload + instance_size;
                    }
                }
                group = group_payload + group_size;
            }
            menu_car_scene.loaded = menu_car_scene.mesh_count != 0;
            return menu_car_scene.loaded;
        }
    }

    // The PC car files use the same 0x68-byte descriptor records as the
    // verified frontend worlds, but they are laid out inside independent
    // 0x80134100 geometry blocks. The old loader stopped at the first 4B01
    // stream and therefore discarded most materials and submeshes. Parse one
    // geometry block at a time, match the complete vertex stream against the
    // descriptor vertex total, and emit one draw mesh per descriptor.
    // El motor de EA Black Box entrelaza múltiples buffers (Stream 0 principal, Stream 1 sombras).
    // Usamos un array de streams para evitar que los buffers auxiliares sobrescriban la geometría real.
    auto parse_car_geometry = [&](std::size_t payload, std::size_t size) {
        const std::size_t end = payload + size;
        struct CarDescriptor {
            std::uint32_t vertex_count = 0u;
            std::uint32_t triangle_count = 0u;
            std::uint32_t index_offset = 0u;
            std::uint32_t index_count = 0u;
            std::uint32_t render_flags = 0u;
            std::uint32_t material_index = 0u;
            std::uint32_t stream_index = 0u;
            std::uint32_t vertex_offset = 0u;
        } descriptors[kMaxWorldDescriptors]{};
        unsigned descriptor_count = 0u;
        char materials[kMaxWorldDescriptors][25]{};
        unsigned material_count = 0u;
        std::size_t index_base = 0u;
        std::size_t index_bytes = 0u;
        
        // Almacenamiento seguro de múltiples flujos de vértices
        WorldVertexStream streams[kMaxWorldVertexStreams]{};
        unsigned stream_count = 0u;

        for (std::size_t chunk = payload; chunk + 8u <= end;) {
            const std::uint32_t tag = menu_car_u32(chunk);
            const std::uint32_t chunk_size = menu_car_u32(chunk + 4u);
            if (!world_chunk_bounds(chunk, end, chunk_size)) {
                break;
            }
            const std::size_t chunk_payload = chunk + 8u;
            if (tag == kWorldVertexBufferTag && chunk_size >= 8u + 0x68u &&
                world_padding_11(menu_car_geometry + chunk_payload, chunk_size)) {
                const std::size_t descriptor_bytes = chunk_size - 8u;
                if (descriptor_bytes % 0x68u == 0u) {
                    const unsigned count = static_cast<unsigned>(descriptor_bytes / 0x68u);
                    const unsigned limit = count < kMaxWorldDescriptors ? count : kMaxWorldDescriptors;
                    for (unsigned i = 0u; i < limit; ++i) {
                        const std::size_t descriptor = chunk_payload + 8u + static_cast<std::size_t>(i) * 0x68u;
                        const std::uint32_t vertices = menu_car_u32(descriptor + 0x3cu);
                        const std::uint32_t triangles = menu_car_u32(descriptor + 0x40u);
                        const std::uint32_t indices = menu_car_u32(descriptor + 0x5cu);
                        if (vertices == 0u || triangles == 0u || indices != triangles * 3u ||
                            descriptor_count >= kMaxWorldDescriptors) {
                            continue;
                        }
                        CarDescriptor& output = descriptors[descriptor_count++];
                        output.vertex_count = vertices;
                        output.triangle_count = triangles;
                        output.index_offset = menu_car_u32(descriptor + 0x44u);
                        output.index_count = indices;
                        output.render_flags = menu_car_u32(descriptor + 0x38u);
                        output.material_index = menu_car_u32(descriptor + 0x30u);
                        output.stream_index = menu_car_u32(descriptor + 0x34u);
                        output.vertex_offset = menu_car_u32(descriptor + 0x48u);
                    }
                }
            } else if (tag == kWorldIndexBufferTag && chunk_size > 0u) {
                std::size_t prefix = world_padding_11_length(menu_car_geometry + chunk_payload, chunk_size);
                if (chunk_size >= prefix && (chunk_size - prefix) % 2u == 0u) {
                    index_base = chunk_payload + prefix;
                    index_bytes = chunk_size - prefix;
                }
            } else if (tag == kWorldExtraVertexBufferTag && chunk_size > 0u) {
                const std::size_t prefix = world_padding_11_length(menu_car_geometry + chunk_payload, chunk_size);
                if (chunk_size >= prefix && stream_count < kMaxWorldVertexStreams) {
                    WorldVertexStream& stream = streams[stream_count++];
                    stream.offset = chunk_payload + prefix;
                    stream.byte_count = chunk_size - prefix;
                }
            } else if (tag == kWorldMaterialTag && material_count < kMaxWorldDescriptors) {
                (void)copy_world_material_name(menu_car_geometry + chunk_payload, chunk_size,
                                               materials[material_count], sizeof(materials[material_count]));
                if (materials[material_count][0] != '\0') {
                    ++material_count;
                }
            }
            chunk = chunk_payload + chunk_size;
        }

        if (descriptor_count == 0u || index_bytes == 0u || stream_count == 0u) {
            return;
        }

        std::uint64_t total_vertices = 0u;
        for (unsigned i = 0u; i < descriptor_count; ++i) {
            total_vertices += descriptors[i].vertex_count;
        }
        if (total_vertices == 0u || total_vertices > 0xffffffffu) {
            return;
        }

        // Rescate del stream correcto: filtramos el array para hallar el que coincida con el total de vértices
        WorldVertexStream* valid_stream = nullptr;
        std::size_t stride = 0u;
        for (unsigned s = 0u; s < stream_count; ++s) {
            for (const std::size_t candidate : {36u, 32u, 40u, 48u, 64u}) {
                if (streams[s].byte_count % candidate == 0u &&
                    streams[s].byte_count / candidate == total_vertices &&
                    menu_car_vertex_stream_plausible(streams[s].offset, streams[s].byte_count, candidate)) {
                    stride = candidate;
                    valid_stream = &streams[s];
                    break;
                }
            }
            if (valid_stream != nullptr) break;
        }

        if (valid_stream == nullptr || stride == 0u) {
            return;
        }

        const std::size_t index_count = index_bytes / 2u;
        std::uint32_t maximum_index = 0u;
        for (std::size_t i = 0u; i < index_count; ++i) {
            const std::size_t at = index_base + i * 2u;
            const std::uint32_t value = menu_car_geometry[at] |
                (static_cast<std::uint32_t>(menu_car_geometry[at + 1u]) << 8u);
            maximum_index = value > maximum_index ? value : maximum_index;
        }
        if (maximum_index >= total_vertices) {
            return;
        }

        for (unsigned i = 0u; i < descriptor_count; ++i) {
            const CarDescriptor& descriptor = descriptors[i];
            const std::size_t begin = static_cast<std::size_t>(descriptor.index_offset) * 2u;
            const std::size_t bytes = static_cast<std::size_t>(descriptor.index_count) * 2u;
            if (begin > index_bytes || bytes > index_bytes - begin) {
                continue;
            }
            MenuCarMesh mesh;
            mesh.vertex_offset = static_cast<std::uint32_t>(valid_stream->offset);
            mesh.vertex_count = static_cast<std::uint32_t>(total_vertices);
            mesh.vertex_stride = static_cast<std::uint32_t>(stride);
            mesh.index_offset = static_cast<std::uint32_t>(index_base + begin);
            mesh.index_count = descriptor.index_count;
            const unsigned material_index = descriptor.material_index < material_count
                ? descriptor.material_index : i;
            if (material_index < material_count) {
                std::memcpy(mesh.material_name, materials[material_index], sizeof(mesh.material_name));
            }
            add_menu_car_mesh(menu_car_scene, mesh);
        }
    };

    for (std::size_t offset = 0u;
         offset + 8u <= menu_car_scene.geometry_size;) {
        const std::uint32_t id = menu_car_u32(offset);
        const std::uint32_t size = menu_car_u32(offset + 4u);
        if (id == kWorldGeometryTag &&
            size <= menu_car_scene.geometry_size - offset - 8u) {
            parse_car_geometry(offset + 8u, size);
            offset += 8u + size;
        } else {
            ++offset;
        }
    }
    menu_car_scene.loaded = menu_car_scene.mesh_count != 0;
    return menu_car_scene.loaded;
}

bool load_menu_car_scene() {
    menu_car_scene = MenuCarScene{};
    if (!ensure_menu_vehicle_paths()) {
        return false;
    }
    return load_menu_geometry_scene(menu_vehicle_paths.geometry);
}

void load_menu_car_texture() {
    car_texture = nfsmw::vita::TpkTextureProbe{};
    active_vehicle_texture_path[0] = '\0';
    reset_vehicle_material_cache();
    if (!ensure_menu_vehicle_paths()) {
        return;
    }
    char path[128]{};
    if (!nfsmw::vita::resolve_data_path(menu_vehicle_paths.textures, path,
                                        sizeof(path))) {
        return;
    }
    std::strncpy(active_vehicle_texture_path, path,
                 sizeof(active_vehicle_texture_path) - 1u);
    active_vehicle_texture_path[sizeof(active_vehicle_texture_path) - 1u] =
        '\0';

    // Vehicle TEXTURES.BIN is not a GLOBALB.BUN index. It contains one
    // independently compressed original texture per JDLZ stream. Prefer the
    // generic MISC/body-like material for the showroom, with a safe fallback
    // to the first valid original texture for vehicles that name it
    // differently.
    car_texture = nfsmw::vita::read_vehicle_texture(
        path, "MISC", car_texture_pixels,
        sizeof(car_texture_pixels) / sizeof(car_texture_pixels[0]));
}

bool build_platform_tpk_name(const char* material_name, char* destination,
                             std::size_t capacity) {
    if (material_name == nullptr || material_name[0] == '\0' ||
        destination == nullptr || capacity < 2u) {
        return false;
    }
    const std::size_t material_length = std::strlen(material_name);
    if (material_length + 1u > capacity) {
        return false;
    }
    // 0x00134C02 already contains the exact local TPK names used by the
    // original scene: BRICK1, FLOOR1, INDUSTRIAL_SCENE, and so on. Rewriting
    // them to QRACE_* selects a different original record from the same BIN.
    // Explicit QRACE_* descriptors remain valid because they are copied as-is.
    std::memcpy(destination, material_name, material_length);
    destination[material_length] = '\0';
    return true;
}

nfsmw::vita::TpkTextureProbe read_named_world_texture(
    const char* world_path, const char* material_name, std::uint32_t* pixels,
    std::size_t pixel_capacity) {
    nfsmw::vita::TpkTextureProbe result;
    if (world_path == nullptr || material_name == nullptr ||
        material_name[0] == '\0') {
        return result;
    }
    char tpk_name[64]{};
    if (!build_platform_tpk_name(material_name, tpk_name, sizeof(tpk_name))) {
        return result;
    }
    result = nfsmw::vita::read_world_texture(
        world_path, tpk_name, pixels, pixel_capacity);
    if (result.read_ok) {
        return result;
    }
    // Console world TPKs commonly namespace material records with QRACE_;
    // PlatformCrib stores QRACE_FLOOR1 and QRACE_INDUSTRIAL_SCENE. Try the
    // original namespaced records before declaring a material absent.
    const char* prefixes[] = {"QRACE_", "RACE_", "E_"};
    const std::size_t length = std::strlen(tpk_name);
    for (const char* prefix : prefixes) {
        char namespaced_name[64]{};
        const std::size_t prefix_length = std::strlen(prefix);
        if (length + prefix_length + 1u >= sizeof(namespaced_name)) {
            continue;
        }
        std::memcpy(namespaced_name, prefix, prefix_length);
        std::memcpy(namespaced_name + prefix_length, tpk_name,
                    length + 1u);
        result = nfsmw::vita::read_world_texture(
            world_path, namespaced_name, pixels, pixel_capacity);
        if (result.read_ok) {
            return result;
        }
    }
    return result;
}

void reset_platform_material_cache() {
    for (unsigned index = 0; index < kMaxPlatformMaterialTextures; ++index) {
        platform_material_cache[index] = PlatformMaterialTexture{};
    }
}

void activate_platform_material(const MenuCarMesh& mesh) {
    if (!active_geometry_uses_platform_materials ||
        mesh.material_name[0] == '\0') {
        return;
    }

    PlatformMaterialTexture* free_slot = nullptr;
    for (unsigned slot_index = 0;
         slot_index < kMaxPlatformMaterialTextures; ++slot_index) {
        PlatformMaterialTexture& slot = platform_material_cache[slot_index];
        if (slot.attempted &&
            std::strcmp(slot.material_name, mesh.material_name) == 0) {
            if (slot.loaded && slot.probe.texture_ok) {
                active_geometry_texture = &slot.probe;
                active_geometry_texture_pixels =
                    platform_material_pixels[slot_index];
            }
            return;
        }
        if (!slot.attempted && free_slot == nullptr) {
            free_slot = &slot;
        }
    }
    if (free_slot == nullptr) {
        // Keep the already decoded industrial atlas as a safe fallback when
        // the bounded cache is full. The geometry and vertex colours remain
        // visible even if a late decorative material is not cached.
        return;
    }

    const unsigned slot_index = static_cast<unsigned>(free_slot -
                                                        platform_material_cache);
    free_slot->attempted = true;
    std::memcpy(free_slot->material_name, mesh.material_name,
                sizeof(free_slot->material_name));

    free_slot->probe = read_named_world_texture(
        active_world_path, mesh.material_name,
        platform_material_pixels[slot_index],
        sizeof(platform_material_pixels[slot_index]) /
            sizeof(platform_material_pixels[slot_index][0]));
    free_slot->loaded = free_slot->probe.texture_ok;
    if (free_slot->loaded) {
        active_geometry_texture = &free_slot->probe;
        active_geometry_texture_pixels = platform_material_pixels[slot_index];
    }
}

struct VehicleMaterialTexture {
    bool attempted = false;
    bool loaded = false;
    char material_name[25]{};
    nfsmw::vita::TpkTextureProbe probe;
};

VehicleMaterialTexture vehicle_material_cache[kMaxVehicleMaterialTextures]{};

void reset_vehicle_material_cache() {
    for (unsigned index = 0; index < kMaxVehicleMaterialTextures; ++index) {
        vehicle_material_cache[index] = VehicleMaterialTexture{};
    }
}

void activate_vehicle_material(const MenuCarMesh& mesh) {
    if (!active_geometry_uses_vehicle_materials ||
        mesh.material_name[0] == '\0' || active_vehicle_texture_path[0] == '\0') {
        return;
    }

    VehicleMaterialTexture* free_slot = nullptr;
    for (unsigned slot_index = 0;
         slot_index < kMaxVehicleMaterialTextures; ++slot_index) {
        VehicleMaterialTexture& slot = vehicle_material_cache[slot_index];
        if (slot.attempted &&
            std::strcmp(slot.material_name, mesh.material_name) == 0) {
            if (slot.loaded && slot.probe.texture_ok) {
                active_geometry_texture = &slot.probe;
                active_geometry_texture_pixels =
                    vehicle_material_pixels[slot_index];
            }
            return;
        }
        if (!slot.attempted && free_slot == nullptr) {
            free_slot = &slot;
        }
    }
    if (free_slot == nullptr) {
        return;
    }

    const unsigned slot_index = static_cast<unsigned>(
        free_slot - vehicle_material_cache);
    free_slot->attempted = true;
    std::memcpy(free_slot->material_name, mesh.material_name,
                sizeof(free_slot->material_name));
    free_slot->probe = nfsmw::vita::read_vehicle_texture(
        active_vehicle_texture_path, mesh.material_name,
        vehicle_material_pixels[slot_index],
        sizeof(vehicle_material_pixels[slot_index]) /
            sizeof(vehicle_material_pixels[slot_index][0]));
    free_slot->loaded = free_slot->probe.texture_ok;
    if (free_slot->loaded) {
        active_geometry_texture = &free_slot->probe;
        active_geometry_texture_pixels = vehicle_material_pixels[slot_index];
    }
}

bool load_menu_world_scene(const char* world_path, const char* background_name,
                           const char* floor_name) {
    menu_car_scene = MenuCarScene{};
    if (world_path == nullptr || world_path[0] == '\0') {
        return false;
    }
    std::strncpy(active_world_path, world_path,
                 sizeof(active_world_path) - 1u);
    active_world_path[sizeof(active_world_path) - 1u] = '\0';
    reset_platform_material_cache();
    platform_texture = read_named_world_texture(
        active_world_path, background_name, platform_texture_pixels,
        sizeof(platform_texture_pixels) / sizeof(platform_texture_pixels[0]));
    platform_floor_texture = read_named_world_texture(
        active_world_path, floor_name, platform_floor_pixels,
        sizeof(platform_floor_pixels) / sizeof(platform_floor_pixels[0]));
    // A valid original TPK is useful even while a complex 0x80134100 mesh is
    // still being decoded. Do not hide INDUSTRIAL_SCENE/FLOOR1 just because
    // the geometry pass has not produced a draw mesh yet.
    const bool geometry_loaded = load_menu_geometry_scene(active_world_path);
    return geometry_loaded || platform_texture.texture_ok ||
           platform_floor_texture.texture_ok;
}

bool load_menu_platform_scene() {
    return load_menu_world_scene(
        "FRONTEND/PLATFORMS/PlatformCrib.BIN", "INDUSTRIAL_SCENE", "FLOOR1");
}

int menu_car_screen_x(float logical_value) {
    return static_cast<int>(kViewportLeft +
                            logical_value * kViewportWidth /
                                static_cast<float>(kLogicalWidth));
}

int menu_car_screen_y(float logical_value) {
    return static_cast<int>(kViewportTop +
                            logical_value * kViewportHeight /
                                static_cast<float>(kLogicalHeight));
}

bool rasterize_menu_car_triangle(float x0, float y0, float z0, float x1,
                                 float y1, float z1, float x2, float y2,
                                 float z2, std::uint32_t color,
                                 float u0 = 0.0f, float v0 = 0.0f,
                                 float u1 = 0.0f, float v1 = 0.0f,
                                 float u2 = 0.0f, float v2 = 0.0f,
                                 const nfsmw::vita::TpkTextureProbe* texture =
                                     nullptr,
                                 const std::uint32_t* texture_pixels =
                                     nullptr) {
    const float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (std::fabs(area) < 0.01f) {
        return false;
    }
    int min_x = static_cast<int>(std::floor(std::fmin(x0, std::fmin(x1, x2))));
    int max_x = static_cast<int>(std::ceil(std::fmax(x0, std::fmax(x1, x2))));
    int min_y = static_cast<int>(std::floor(std::fmin(y0, std::fmin(y1, y2))));
    int max_y = static_cast<int>(std::ceil(std::fmax(y0, std::fmax(y1, y2))));
    min_x = min_x < 0 ? 0 : min_x;
    min_y = min_y < 0 ? 0 : min_y;
    max_x = max_x >= static_cast<int>(kScreenWidth)
        ? static_cast<int>(kScreenWidth) - 1 : max_x;
    max_y = max_y >= static_cast<int>(kScreenHeight)
        ? static_cast<int>(kScreenHeight) - 1 : max_y;
    if (min_x > max_x || min_y > max_y) {
        return false;
    }
    bool touched = false;
    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float py = static_cast<float>(y) + 0.5f;
            const float w0 = ((x1 - px) * (y2 - py) -
                              (y1 - py) * (x2 - px)) / area;
            const float w1 = ((x2 - px) * (y0 - py) -
                              (y2 - py) * (x0 - px)) / area;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                continue;
            }
            const float depth = w0 * z0 + w1 * z1 + w2 * z2;
            const std::size_t pixel = static_cast<std::size_t>(y) *
                                      kScreenPitch +
                                      static_cast<std::size_t>(x);
            if (depth <= menu_car_depth[pixel]) {
                continue;
            }
            menu_car_depth[pixel] = depth;
            if (texture != nullptr && texture_pixels != nullptr &&
                texture->texture_ok && texture->width != 0 &&
                texture->height != 0) {
                const float u = w0 * u0 + w1 * u1 + w2 * u2;
                const float v = w0 * v0 + w1 * v1 + w2 * v2;
                const float wrapped_u = u - std::floor(u);
                const float wrapped_v = v - std::floor(v);
                const unsigned texture_x = static_cast<unsigned>(
                    wrapped_u * static_cast<float>(texture->width - 1u));
                const unsigned texture_y = static_cast<unsigned>(
                    wrapped_v * static_cast<float>(texture->height - 1u));
                const std::uint32_t sampled =
                    texture_pixels[texture_y * texture->width + texture_x];
                const unsigned light_red = color & 0xffu;
                const unsigned light_green = (color >> 8u) & 0xffu;
                const unsigned light_blue = (color >> 16u) & 0xffu;
                const unsigned sample_red = sampled & 0xffu;
                const unsigned sample_green = (sampled >> 8u) & 0xffu;
                const unsigned sample_blue = (sampled >> 16u) & 0xffu;
                framebuffer[pixel] = display_rgba(
                    static_cast<std::uint8_t>(sample_red * light_red / 255u),
                    static_cast<std::uint8_t>(sample_green * light_green /
                                               255u),
                    static_cast<std::uint8_t>(sample_blue * light_blue /
                                              255u),
                    255u);
            } else {
                framebuffer[pixel] = color;
            }
            touched = true;
        }
    }
    return touched;
}

unsigned draw_menu_geometry_scene(float logical_center_x, float logical_base_y,
                                  float target_width, float target_height,
                                  float angle, unsigned max_triangles,
                                  unsigned max_meshes) {
    for (std::size_t i = 0; i < kScreenPitch * kScreenHeight; ++i) {
        menu_car_depth[i] = -1000000000.0f;
    }
    const float span_x = menu_car_scene.max_x - menu_car_scene.min_x;
    const float span_y = menu_car_scene.max_y - menu_car_scene.min_y;
    const float span_z = menu_car_scene.max_z - menu_car_scene.min_z;
    // Black Box car/platform geometry uses Z as the up axis.  The previous
    // pass treated Y as up and therefore rendered the BMW almost from above,
    // exposing mainly its roof.  X/Y form the ground plane; Z is height.
    const float horizontal = std::sqrt(span_x * span_x + span_y * span_y);
    // The BMW coordinates are small world units (roughly 2.8 x 1.5 x 0.43),
    // not logical pixels. Using a fixed 0.15 scale for spans below ten made
    // the complete car sub-pixel sized, which is why the loader reported a
    // valid geometry but rasterized zero visible triangles. Fit every finite
    // model to the requested logical width; only use the small fallback for
    // a genuinely degenerate bounds box.
    float scale = horizontal > 0.01f ? target_width / horizontal : 0.15f;
    if (span_z * scale > target_height && span_z > 0.01f) {
        scale = target_height / span_z;
    }
    // Scale is logical pixels per EAGL world unit. Do not clamp it to a small
    // constant such as 0.32: the original BMW spans about 4.56 units, so that
    // clamp would reduce the real car to roughly one logical pixel. The target
    // dimensions already provide the correct scale for each original scene.
    if (!std::isfinite(scale) || scale <= 0.0f) {
        scale = 0.15f;
    } else if (scale > 4096.0f) {
        // Protect the CPU rasterizer from corrupt coordinates.
        scale = 4096.0f;
    }
    const float cosine = std::cos(angle);
    const float sine = std::sin(angle);
    const float model_center_x =
        (menu_car_scene.min_x + menu_car_scene.max_x) * 0.5f;
    const float model_center_y =
        (menu_car_scene.min_y + menu_car_scene.max_y) * 0.5f;
    unsigned triangle_budget = max_triangles;
    unsigned rendered_meshes = 0;
    unsigned drawn_triangles = 0;
    for (unsigned mesh_index = 0; mesh_index < menu_car_scene.mesh_count &&
                                   triangle_budget >= 3;
         ++mesh_index) {
        const MenuCarMesh& mesh = menu_car_scene.meshes[mesh_index];
        // Small submeshes are real car parts (wheels, mirrors, badges and
        // trim). The previous 16/48 cutoff removed most of them before the
        // rasterizer even saw them.
        if (mesh.vertex_count < 3 || mesh.index_count < 3) {
            continue;
        }
        if (++rendered_meshes > max_meshes) {
            break;
        }
        if (active_geometry_uses_platform_materials) {
            activate_platform_material(mesh);
        } else if (active_geometry_uses_vehicle_materials) {
            // Start each mesh from the generic MISC fallback. A missing
            // material must not accidentally reuse the previous mesh's
            // texture.
            active_geometry_texture = car_texture.texture_ok
                ? &car_texture : nullptr;
            active_geometry_texture_pixels = car_texture.texture_ok
                ? car_texture_pixels : nullptr;
            activate_vehicle_material(mesh);
        }
        const unsigned triangle_count =
            mesh.index_count / 3u < triangle_budget
                ? mesh.index_count / 3u : triangle_budget / 3u;
        for (unsigned triangle = 0; triangle < triangle_count; ++triangle) {
            const std::size_t index_offset =
                static_cast<std::size_t>(mesh.index_offset) +
                static_cast<std::size_t>(triangle) * 6u;
            const std::uint32_t i0 = static_cast<std::uint32_t>(
                menu_car_geometry[index_offset] |
                (static_cast<std::uint32_t>(menu_car_geometry[index_offset + 1u])
                 << 8u));
            const std::uint32_t i1 = static_cast<std::uint32_t>(
                menu_car_geometry[index_offset + 2u] |
                (static_cast<std::uint32_t>(menu_car_geometry[index_offset + 3u])
                 << 8u));
            const std::uint32_t i2 = static_cast<std::uint32_t>(
                menu_car_geometry[index_offset + 4u] |
                (static_cast<std::uint32_t>(menu_car_geometry[index_offset + 5u])
                 << 8u));
            if (i0 >= mesh.vertex_count || i1 >= mesh.vertex_count ||
                i2 >= mesh.vertex_count) {
                continue;
            }
            const std::size_t v0 = static_cast<std::size_t>(mesh.vertex_offset) +
                                   static_cast<std::size_t>(i0) *
                                       mesh.vertex_stride;
            const std::size_t v1 = static_cast<std::size_t>(mesh.vertex_offset) +
                                   static_cast<std::size_t>(i1) *
                                       mesh.vertex_stride;
            const std::size_t v2 = static_cast<std::size_t>(mesh.vertex_offset) +
                                   static_cast<std::size_t>(i2) *
                                       mesh.vertex_stride;
            const float raw_x0 = menu_car_f32(v0);
            const float raw_y0 = menu_car_f32(v0 + 4u);
            const float raw_z0 = menu_car_f32(v0 + 8u);
            const float raw_x1 = menu_car_f32(v1);
            const float raw_y1 = menu_car_f32(v1 + 4u);
            const float raw_z1 = menu_car_f32(v1 + 8u);
            const float raw_x2 = menu_car_f32(v2);
            const float raw_y2 = menu_car_f32(v2 + 4u);
            const float raw_z2 = menu_car_f32(v2 + 8u);
            const std::uint32_t color0 = menu_car_u32(v0 + 24u);
            const std::uint32_t color1 = menu_car_u32(v1 + 24u);
            const std::uint32_t color2 = menu_car_u32(v2 + 24u);
            const float uv0_u = menu_car_f32(v0 + 28u);
            const float uv0_v = menu_car_f32(v0 + 32u);
            const float uv1_u = menu_car_f32(v1 + 28u);
            const float uv1_v = menu_car_f32(v1 + 32u);
            const float uv2_u = menu_car_f32(v2 + 28u);
            const float uv2_v = menu_car_f32(v2 + 32u);
            const float x0 = raw_x0 - model_center_x;
            const float z0 = raw_z0 - menu_car_scene.min_z;
            const float x1 = raw_x1 - model_center_x;
            const float z1 = raw_z1 - menu_car_scene.min_z;
            const float x2 = raw_x2 - model_center_x;
            const float z2 = raw_z2 - menu_car_scene.min_z;
            const float ground_y0 = raw_y0 - model_center_y;
            const float ground_y1 = raw_y1 - model_center_y;
            const float ground_y2 = raw_y2 - model_center_y;
            const float rx0 = x0 * cosine - ground_y0 * sine;
            const float rz0 = x0 * sine + ground_y0 * cosine;
            const float rx1 = x1 * cosine - ground_y1 * sine;
            const float rz1 = x1 * sine + ground_y1 * cosine;
            const float rx2 = x2 * cosine - ground_y2 * sine;
            const float rz2 = x2 * sine + ground_y2 * cosine;
            // GEOMETRY.BIN stores a packed vertex color at +24.  Most of
            // the BMW body is grayscale (the blue vinyl is a separate car
            // texture), but preserving this value gives the correct body,
            // glass and trim contrast instead of painting every triangle
            // with one synthetic blue color.  A zero-alpha value is used by
            // a few auxiliary meshes, so keep a neutral material fallback.
            const float alpha = ((color0 >> 24u) & 0xffu) +
                                ((color1 >> 24u) & 0xffu) +
                                ((color2 >> 24u) & 0xffu);
            const bool has_vertex_color = alpha > 24.0f;
            const bool is_body_part = (std::strstr(mesh.material_name, "BODY") != nullptr) ||
                          (std::strstr(mesh.material_name, "RIM") != nullptr);
            const float base_red = has_vertex_color
                ? static_cast<float>((color0 & 0xffu) +
                                     (color1 & 0xffu) +
                                     (color2 & 0xffu)) / 3.0f
                : (is_body_part ? 220.0f : 150.0f);
            const float base_green = has_vertex_color
                ? static_cast<float>(((color0 >> 8u) & 0xffu) +
                                     ((color1 >> 8u) & 0xffu) +
                                     ((color2 >> 8u) & 0xffu)) / 3.0f
                : (is_body_part ? 220.0f : 175.0f);
            const float base_blue = has_vertex_color
                ? static_cast<float>(((color0 >> 16u) & 0xffu) +
                                     ((color1 >> 16u) & 0xffu) +
                                     ((color2 >> 16u) & 0xffu)) / 3.0f
                : (is_body_part ? 205.0f : 100.0f);
            const float height_ratio = (z0 + z1 + z2) /
                (3.0f * (span_z > 0.01f ? span_z : 1.0f));
            const float shade = 0.72f + 0.28f * height_ratio;
            const auto clamp_channel = [](float value) -> std::uint8_t {
                if (value <= 0.0f) {
                    return 0;
                }
                if (value >= 255.0f) {
                    return 255;
                }
                return static_cast<std::uint8_t>(value);
            };
            const std::uint8_t red = clamp_channel(base_red * shade);
            const std::uint8_t green = clamp_channel(base_green * shade);
            const std::uint8_t blue = clamp_channel(base_blue * shade);
            if (rasterize_menu_car_triangle(
                static_cast<float>(menu_car_screen_x(
                    logical_center_x + rx0 * scale)),
       static_cast<float>(menu_car_screen_y(
           logical_base_y - z0 * scale)),
                rz0, static_cast<float>(menu_car_screen_x(
                    logical_center_x + rx1 * scale)),
       static_cast<float>(menu_car_screen_y(
           logical_base_y - z1 * scale)),
                rz1, static_cast<float>(menu_car_screen_x(
                    logical_center_x + rx2 * scale)),
       static_cast<float>(menu_car_screen_y(
           logical_base_y - z2 * scale)),
                rz2, display_rgba(red, green, blue, 255), uv0_u, uv0_v,
                uv1_u, uv1_v, uv2_u, uv2_v, active_geometry_texture,
                active_geometry_texture_pixels)) {
                ++drawn_triangles;
            }
        }
        triangle_budget -= triangle_count * 3u;
    }
    return drawn_triangles;
}

void draw_menu_world(const char* world_path, const char* background_name,
                     const char* floor_name) {
    if (!load_menu_world_scene(world_path, background_name, floor_name)) {
        sceClibPrintf("[NFS-ORIGINAL] world NOT DRAWN path=%s bg=%s floor=%s "
                      "geometry=%u meshes=%u bg_tex=%u floor_tex=%u\\n",
                      world_path != nullptr ? world_path : "(null)",
                      background_name != nullptr ? background_name : "(null)",
                      floor_name != nullptr ? floor_name : "(null)",
                      menu_car_scene.loaded ? 1u : 0u,
                      menu_car_scene.mesh_count,
                      platform_texture.texture_ok ? 1u : 0u,
                      platform_floor_texture.texture_ok ? 1u : 0u);
        return;
    }
    static bool world_logged = false;
    if (!world_logged) {
        sceClibPrintf("[NFS-ORIGINAL] world DRAWN path=%s geometry=%u "
                      "meshes=%u bytes=%u bg_tex=%u floor_tex=%u\\n",
                      world_path != nullptr ? world_path : "(null)",
                      menu_car_scene.loaded ? 1u : 0u,
                      menu_car_scene.mesh_count,
                      static_cast<unsigned>(menu_car_scene.geometry_size),
                      platform_texture.texture_ok ? 1u : 0u,
                      platform_floor_texture.texture_ok ? 1u : 0u);
        world_logged = true;
    }
    // Each platform BIN carries its own console-style TPK. Use the scene's
    // decoded materials while its geometry is active, so CAR_LOT,
    // CAREER_SAFEHOUSE and the shops do not inherit PlatformCrib textures.
    // INDUSTRIAL_SCENE and FLOOR1 are original material atlases, not a
    // precomposed 2D screenshot. Stretching either one over the whole
    // framebuffer produces the pixel-noise seen in Vita3K. The original
    // frontend samples them through each mesh's UV/material binding, so use
    // a neutral vertex-colour fallback until activate_platform_material()
    // resolves the mesh-specific record.
    active_geometry_texture = nullptr;
    active_geometry_texture_pixels = nullptr;
    active_geometry_uses_platform_materials = true;
    active_geometry_uses_vehicle_materials = false;

    // The original frontend is layered in the 3D scene: material textures
    // are sampled by the meshes below, then FEng is composited above them.
    (void)draw_menu_geometry_scene(320.0f, 500.0f, 930.0f, 510.0f, 0.18f,
                                   50000, kMaxMenuWorldMeshes);
    active_geometry_uses_platform_materials = false;
    active_geometry_texture = nullptr;
    active_geometry_texture_pixels = nullptr;
}

void draw_menu_platform() {
    draw_menu_world("FRONTEND/PLATFORMS/PlatformCrib.BIN",
                    "INDUSTRIAL_SCENE", "FLOOR1");
}

void draw_menu_car() {
    active_geometry_uses_platform_materials = false;
    active_geometry_uses_vehicle_materials = true;
    active_geometry_texture = car_texture.texture_ok ? &car_texture : nullptr;
    active_geometry_texture_pixels = car_texture.texture_ok
        ? car_texture_pixels : nullptr;
    if (!load_menu_car_scene()) {
        static bool car_failed_logged = false;
        if (!car_failed_logged) {
            sceClibPrintf("[NFS-ORIGINAL] BMW NOT DRAWN geometry=0 "
                          "texture=%u meshes=%u bytes=%u\\n",
                          car_texture.texture_ok ? 1u : 0u,
                          menu_car_scene.mesh_count,
                          static_cast<unsigned>(menu_car_scene.geometry_size));
            car_failed_logged = true;
        }
        // No substitute car is drawn. This makes a failed BMW geometry or
        // material load visible in the log instead of masking it with a 2D
        // icon from another FEng state.
        active_geometry_uses_vehicle_materials = false;
        return;
    }
    // Draw the original BMW over the crib using a second depth pass. The
    // shared geometry buffer is reloaded, so memory usage stays bounded.
    const unsigned triangles = draw_menu_geometry_scene(
        320.0f, 345.0f, 410.0f, 235.0f, 0.32f,
        kMaxMenuCarTriangles, kMaxMenuCarMeshes);
    static bool car_loaded_logged = false;
    if (!car_loaded_logged) {
        sceClibPrintf("[NFS-ORIGINAL] BMW DRAWN geometry=1 texture=%u "
                      "meshes=%u triangles=%u bytes=%u\\n",
                      car_texture.texture_ok ? 1u : 0u,
                      menu_car_scene.mesh_count, triangles,
                      static_cast<unsigned>(menu_car_scene.geometry_size));
        car_loaded_logged = true;
    }
    active_geometry_uses_vehicle_materials = false;
    (void)triangles;
}

[[maybe_unused]] void draw_checker(unsigned left, unsigned top, unsigned width,
                                   unsigned height, unsigned cell) {
    const std::uint32_t dark = display_rgba(36, 36, 42, 255);
    const std::uint32_t light = display_rgba(68, 68, 76, 255);
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const bool even = ((x / cell) + (y / cell)) % 2 == 0;
            if (left + x < kScreenWidth && top + y < kScreenHeight) {
                framebuffer[(top + y) * kScreenPitch + left + x] =
                    even ? dark : light;
            }
        }
    }
}

[[maybe_unused]] void draw_texture(const std::uint32_t* pixels, unsigned width,
                                   unsigned height, unsigned left, unsigned top,
                                   unsigned scale) {
    if (pixels == nullptr || width == 0 || height == 0 || scale == 0) {
        return;
    }
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const std::uint32_t source = pixels[y * width + x];
            const std::uint32_t alpha = source >> 24u;
            if (alpha == 0) {
                continue;
            }
            const std::uint32_t source_red = source & 0xffu;
            const std::uint32_t source_green = (source >> 8u) & 0xffu;
            const std::uint32_t source_blue = (source >> 16u) & 0xffu;
            for (unsigned sy = 0; sy < scale; ++sy) {
                for (unsigned sx = 0; sx < scale; ++sx) {
                    const unsigned output_x = left + x * scale + sx;
                    const unsigned output_y = top + y * scale + sy;
                    if (output_x >= kScreenWidth ||
                        output_y >= kScreenHeight) {
                        continue;
                    }
                    const std::uint32_t destination =
                        framebuffer[output_y * kScreenPitch + output_x];
                    const std::uint32_t destination_red = destination & 0xffu;
                    const std::uint32_t destination_green =
                        (destination >> 8u) & 0xffu;
                    const std::uint32_t destination_blue =
                        (destination >> 16u) & 0xffu;
                    const std::uint32_t inverse = 255u - alpha;
                    const auto blend = [alpha, inverse](std::uint32_t src,
                                                         std::uint32_t dst) {
                        return (src * alpha + dst * inverse) / 255u;
                    };
                    framebuffer[output_y * kScreenPitch + output_x] =
                        display_rgba(
                            static_cast<std::uint8_t>(blend(
                                source_red, destination_red)),
                            static_cast<std::uint8_t>(blend(
                                source_green, destination_green)),
                            static_cast<std::uint8_t>(blend(
                                source_blue, destination_blue)),
                            255);
                }
            }
        }
    }
}

void draw_texture_logical(const std::uint32_t* pixels, unsigned width,
                          unsigned height, unsigned left, unsigned top,
                          unsigned target_width, unsigned target_height) {
    if (pixels == nullptr || width == 0 || height == 0 || target_width == 0 ||
        target_height == 0) {
        return;
    }

    const unsigned output_left = logical_x(left);
    const unsigned output_top = logical_y(top);
    const unsigned output_right = logical_x(left + target_width);
    const unsigned output_bottom = logical_y(top + target_height);
    const unsigned output_width = output_right > output_left
        ? output_right - output_left
        : 1;
    const unsigned output_height = output_bottom > output_top
        ? output_bottom - output_top
        : 1;

    for (unsigned y = 0; y < output_height; ++y) {
        const unsigned source_y = (y * height) / output_height;
        for (unsigned x = 0; x < output_width; ++x) {
            const unsigned source_x = (x * width) / output_width;
            const std::uint32_t source = pixels[source_y * width + source_x];
            const std::uint32_t alpha = source >> 24u;
            if (alpha == 0) {
                continue;
            }
            const unsigned output_x = output_left + x;
            const unsigned output_y = output_top + y;
            if (output_x >= kScreenWidth || output_y >= kScreenHeight) {
                continue;
            }
            const std::uint32_t destination =
                framebuffer[output_y * kScreenPitch + output_x];
            const std::uint32_t inverse = 255u - alpha;
            const auto blend = [alpha, inverse](std::uint32_t source_channel,
                                                std::uint32_t destination_channel) {
                return (source_channel * alpha +
                        destination_channel * inverse) / 255u;
            };
            framebuffer[output_y * kScreenPitch + output_x] = display_rgba(
                static_cast<std::uint8_t>(blend(source & 0xffu,
                                                destination & 0xffu)),
                static_cast<std::uint8_t>(blend((source >> 8u) & 0xffu,
                                                (destination >> 8u) & 0xffu)),
                static_cast<std::uint8_t>(blend((source >> 16u) & 0xffu,
                                                (destination >> 16u) & 0xffu)),
                255);
        }
    }
}

int logical_signed_x(int value) {
    return kViewportLeft + (value * static_cast<int>(kViewportWidth)) /
        static_cast<int>(kLogicalWidth);
}

int logical_signed_y(int value) {
    return kViewportTop + (value * static_cast<int>(kViewportHeight)) /
        static_cast<int>(kLogicalHeight);
}

void draw_texture_logical_signed(const std::uint32_t* pixels, unsigned width,
                                 unsigned height, int left, int top,
                                 unsigned target_width,
                                 unsigned target_height) {
    if (pixels == nullptr || width == 0 || height == 0 || target_width == 0 ||
        target_height == 0) {
        return;
    }
    const int output_left = logical_signed_x(left);
    const int output_top = logical_signed_y(top);
    const int output_right = logical_signed_x(
        left + static_cast<int>(target_width));
    const int output_bottom = logical_signed_y(
        top + static_cast<int>(target_height));
    const int output_width = output_right > output_left
        ? output_right - output_left : 1;
    const int output_height = output_bottom > output_top
        ? output_bottom - output_top : 1;
    for (int y = 0; y < output_height; ++y) {
        const unsigned source_y = static_cast<unsigned>(
            (y * static_cast<int>(height)) / output_height);
        for (int x = 0; x < output_width; ++x) {
            const unsigned source_x = static_cast<unsigned>(
                (x * static_cast<int>(width)) / output_width);
            const std::uint32_t source = pixels[source_y * width + source_x];
            const std::uint32_t alpha = source >> 24u;
            if (alpha == 0) {
                continue;
            }
            const int output_x = output_left + x;
            const int output_y = output_top + y;
            if (output_x < 0 || output_y < 0 ||
                output_x >= static_cast<int>(kScreenWidth) ||
                output_y >= static_cast<int>(kScreenHeight)) {
                continue;
            }
            const std::uint32_t destination = framebuffer[
                static_cast<unsigned>(output_y) * kScreenPitch +
                static_cast<unsigned>(output_x)];
            const std::uint32_t inverse = 255u - alpha;
            const auto blend = [alpha, inverse](std::uint32_t source_channel,
                                                std::uint32_t destination_channel) {
                return (source_channel * alpha +
                        destination_channel * inverse) / 255u;
            };
            framebuffer[static_cast<unsigned>(output_y) * kScreenPitch +
                        static_cast<unsigned>(output_x)] = display_rgba(
                static_cast<std::uint8_t>(blend(source & 0xffu,
                                                destination & 0xffu)),
                static_cast<std::uint8_t>(blend((source >> 8u) & 0xffu,
                                                (destination >> 8u) & 0xffu)),
                static_cast<std::uint8_t>(blend((source >> 16u) & 0xffu,
                                                (destination >> 16u) & 0xffu)),
                255);
        }
    }
}

void draw_video_frame(const std::uint32_t* pixels, unsigned width,
                      unsigned height) {
    if (pixels == nullptr || width == 0 || height == 0 ||
        width > kVideoDisplayWidth || height > kVideoDisplayHeight) {
        return;
    }
    const unsigned left = (kScreenWidth - kVideoDisplayWidth) / 2u;
    const unsigned top = (kScreenHeight - kVideoDisplayHeight) / 2u;
    for (unsigned y = 0; y < kScreenHeight; ++y) {
        for (unsigned x = 0; x < kScreenWidth; ++x) {
            framebuffer[y * kScreenPitch + x] = display_rgba(0, 0, 0, 255);
        }
    }
    for (unsigned y = 0; y < kVideoDisplayHeight; ++y) {
        const unsigned source_y = (y * height) / kVideoDisplayHeight;
        for (unsigned x = 0; x < kVideoDisplayWidth; ++x) {
            const unsigned source_x = (x * width) / kVideoDisplayWidth;
            framebuffer[(top + y) * kScreenPitch + left + x] =
                pixels[source_y * width + source_x];
        }
    }
}

void glyph_rows(char value, std::uint8_t rows[7]) {
    for (unsigned i = 0; i < 7; ++i) {
        rows[i] = 0;
    }
    switch (value) {
    case 'B': rows[0] = 0x1e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1e; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x1e; break;
    case 'A': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1f; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x11; break;
    case 'C': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x10; rows[3] = 0x10; rows[4] = 0x10; rows[5] = 0x11; rows[6] = 0x0e; break;
    case 'E': rows[0] = 0x1f; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x1e; rows[4] = 0x10; rows[5] = 0x10; rows[6] = 0x1f; break;
    case 'D': rows[0] = 0x1e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x1e; break;
    case 'F': rows[0] = 0x1f; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x1e; rows[4] = 0x10; rows[5] = 0x10; rows[6] = 0x10; break;
    case 'G': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x10; rows[3] = 0x17; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0f; break;
    case 'H': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1f; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x11; break;
    case 'I': rows[0] = 0x1f; rows[1] = 0x04; rows[2] = 0x04; rows[3] = 0x04; rows[4] = 0x04; rows[5] = 0x04; rows[6] = 0x1f; break;
    case 'J': rows[0] = 0x07; rows[1] = 0x02; rows[2] = 0x02; rows[3] = 0x02; rows[4] = 0x12; rows[5] = 0x12; rows[6] = 0x0c; break;
    case 'K': rows[0] = 0x11; rows[1] = 0x12; rows[2] = 0x14; rows[3] = 0x18; rows[4] = 0x14; rows[5] = 0x12; rows[6] = 0x11; break;
    case 'L': rows[0] = 0x10; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x10; rows[4] = 0x10; rows[5] = 0x10; rows[6] = 0x1f; break;
    case 'M': rows[0] = 0x11; rows[1] = 0x1b; rows[2] = 0x15; rows[3] = 0x15; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x11; break;
    case 'N': rows[0] = 0x11; rows[1] = 0x19; rows[2] = 0x19; rows[3] = 0x15; rows[4] = 0x13; rows[5] = 0x13; rows[6] = 0x11; break;
    case 'O': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0e; break;
    case 'P': rows[0] = 0x1e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1e; rows[4] = 0x10; rows[5] = 0x10; rows[6] = 0x10; break;
    case 'Q': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x15; rows[5] = 0x12; rows[6] = 0x0d; break;
    case 'R': rows[0] = 0x1e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1e; rows[4] = 0x14; rows[5] = 0x12; rows[6] = 0x11; break;
    case 'S': rows[0] = 0x0f; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x0e; rows[4] = 0x01; rows[5] = 0x01; rows[6] = 0x1e; break;
    case 'T': rows[0] = 0x1f; rows[1] = 0x04; rows[2] = 0x04; rows[3] = 0x04; rows[4] = 0x04; rows[5] = 0x04; rows[6] = 0x04; break;
    case 'U': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0e; break;
    case 'V': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x11; rows[5] = 0x0a; rows[6] = 0x04; break;
    case 'W': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x15; rows[4] = 0x15; rows[5] = 0x1b; rows[6] = 0x11; break;
    case 'X': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x0a; rows[3] = 0x04; rows[4] = 0x0a; rows[5] = 0x11; rows[6] = 0x11; break;
    case 'Y': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x0a; rows[3] = 0x04; rows[4] = 0x04; rows[5] = 0x04; rows[6] = 0x04; break;
    case 'Z': rows[0] = 0x1f; rows[1] = 0x01; rows[2] = 0x02; rows[3] = 0x04; rows[4] = 0x08; rows[5] = 0x10; rows[6] = 0x1f; break;
    case '0': rows[0] = 0x0e; rows[1] = 0x13; rows[2] = 0x15; rows[3] = 0x15; rows[4] = 0x15; rows[5] = 0x19; rows[6] = 0x0e; break;
    case '1': rows[0] = 0x04; rows[1] = 0x0c; rows[2] = 0x04; rows[3] = 0x04; rows[4] = 0x04; rows[5] = 0x04; rows[6] = 0x0e; break;
    case '2': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x01; rows[3] = 0x02; rows[4] = 0x04; rows[5] = 0x08; rows[6] = 0x1f; break;
    case '3': rows[0] = 0x1e; rows[1] = 0x01; rows[2] = 0x01; rows[3] = 0x0e; rows[4] = 0x01; rows[5] = 0x01; rows[6] = 0x1e; break;
    case '4': rows[0] = 0x02; rows[1] = 0x06; rows[2] = 0x0a; rows[3] = 0x12; rows[4] = 0x1f; rows[5] = 0x02; rows[6] = 0x02; break;
    case '5': rows[0] = 0x1f; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x1e; rows[4] = 0x01; rows[5] = 0x01; rows[6] = 0x1e; break;
    case '6': rows[0] = 0x06; rows[1] = 0x08; rows[2] = 0x10; rows[3] = 0x1e; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0e; break;
    case '7': rows[0] = 0x1f; rows[1] = 0x01; rows[2] = 0x02; rows[3] = 0x04; rows[4] = 0x08; rows[5] = 0x08; rows[6] = 0x08; break;
    case '8': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x0e; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0e; break;
    case '9': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x0f; rows[4] = 0x01; rows[5] = 0x02; rows[6] = 0x0c; break;
    case ':': rows[1] = 0x04; rows[5] = 0x04; break;
    case '%': rows[0] = 0x19; rows[1] = 0x19; rows[2] = 0x02; rows[3] = 0x04; rows[4] = 0x08; rows[5] = 0x13; rows[6] = 0x13; break;
    case '-': rows[3] = 0x1f; break;
    case '/': rows[0] = 0x01; rows[1] = 0x02; rows[2] = 0x04; rows[3] = 0x08; rows[4] = 0x10; break;
    default: break;
    }
}

void draw_text(const char* text, unsigned left, unsigned top, unsigned scale,
               std::uint32_t color) {
    if (text == nullptr || scale == 0) {
        return;
    }
    unsigned cursor = left;
    for (const char* current = text; *current != '\0'; ++current) {
        if (*current == ' ') {
            cursor += 6 * scale;
            continue;
        }
        std::uint8_t rows[7]{};
        char glyph = *current;
        if (glyph >= 'a' && glyph <= 'z') {
            glyph = static_cast<char>(glyph - ('a' - 'A'));
        }
        glyph_rows(glyph, rows);
        for (unsigned y = 0; y < 7; ++y) {
            for (unsigned x = 0; x < 5; ++x) {
                if ((rows[y] & (1u << (4u - x))) != 0) {
                    fill_rect(cursor + x * scale, top + y * scale, scale,
                              scale, color);
                }
            }
        }
        cursor += 6 * scale;
    }
}

void blend_font_pixel(unsigned left, unsigned top, unsigned width,
                      unsigned height, std::uint8_t alpha,
                      std::uint32_t color) {
    if (alpha == 0 || left >= kScreenWidth || top >= kScreenHeight) {
        return;
    }
    const unsigned right = left + width < kScreenWidth
        ? left + width
        : kScreenWidth;
    const unsigned bottom = top + height < kScreenHeight
        ? top + height
        : kScreenHeight;
    const std::uint32_t color_red = color & 0xffu;
    const std::uint32_t color_green = (color >> 8u) & 0xffu;
    const std::uint32_t color_blue = (color >> 16u) & 0xffu;
    for (unsigned y = top; y < bottom; ++y) {
        for (unsigned x = left; x < right; ++x) {
            const std::uint32_t destination = framebuffer[y * kScreenPitch + x];
            const std::uint32_t destination_red = destination & 0xffu;
            const std::uint32_t destination_green = (destination >> 8u) & 0xffu;
            const std::uint32_t destination_blue = (destination >> 16u) & 0xffu;
            const std::uint32_t inverse = 255u - alpha;
            const auto blend = [alpha, inverse](std::uint32_t source,
                                                 std::uint32_t destination) {
                return (source * alpha + destination * inverse) / 255u;
            };
            framebuffer[y * kScreenPitch + x] = display_rgba(
                static_cast<std::uint8_t>(blend(color_red, destination_red)),
                static_cast<std::uint8_t>(blend(color_green, destination_green)),
                static_cast<std::uint8_t>(blend(color_blue, destination_blue)),
                255);
        }
    }
}

void draw_font_text_logical(const char* text, unsigned left, unsigned top,
                            unsigned scale, std::uint32_t color,
                            const nfsmw::vita::TpkTextureProbe& font,
                            const std::uint32_t* pixels,
                            const nfsmw::vita::FontMetricsProbe& metrics) {
    if (text == nullptr || pixels == nullptr || !font.texture_ok ||
        !metrics.read_ok || font.width == 0 || font.height == 0 ||
        scale == 0) {
        return;
    }

    // FNTF uses a packed atlas, not a 16x16 character grid. The metric table
    // supplies each glyph's rectangle and advance; the atlas alpha is the
    // glyph mask and is tinted with the FEng color passed by the caller.
    unsigned cursor = left;
    for (const char* current = text; *current != '\0'; ++current) {
        const unsigned char code = static_cast<unsigned char>(*current);
        if (code == static_cast<unsigned char>(' ')) {
            cursor += static_cast<unsigned>(metrics.space_advance) * scale;
            continue;
        }
        if (code >= nfsmw::vita::kFontGlyphCapacity ||
            !metrics.glyphs[code].valid) {
            cursor += 8u * scale;
            continue;
        }
        const nfsmw::vita::FontGlyph& glyph = metrics.glyphs[code];
        if (glyph.atlas_x + glyph.width > font.width ||
            glyph.atlas_y + glyph.height > font.height) {
            cursor += static_cast<unsigned>(glyph.advance) * scale;
            continue;
        }
        for (unsigned y = 0; y < glyph.height; ++y) {
            for (unsigned x = 0; x < glyph.width; ++x) {
                const std::uint32_t source =
                    pixels[(glyph.atlas_y + y) * font.width +
                           glyph.atlas_x + x];
                const std::uint8_t alpha = static_cast<std::uint8_t>(
                    ((source >> 24u) * ((color >> 24u) & 0xffu)) / 255u);
                if (alpha == 0) {
                    continue;
                }
                const unsigned logical_left = cursor + x * scale;
                const unsigned logical_top =
                    top + (static_cast<unsigned>(glyph.top_offset) + y) *
                        scale;
                const unsigned output_left = logical_x(logical_left);
                const unsigned output_top = logical_y(logical_top);
                const unsigned output_right = logical_x(logical_left + scale);
                const unsigned output_bottom = logical_y(logical_top + scale);
                blend_font_pixel(output_left, output_top,
                                 output_right > output_left
                                     ? output_right - output_left
                                     : 1,
                                 output_bottom > output_top
                                     ? output_bottom - output_top
                                     : 1,
                                 alpha, color);
            }
        }
        cursor += static_cast<unsigned>(glyph.advance) * scale;
    }
}

void draw_body_text(const char* text, unsigned left, unsigned top,
                    unsigned scale, std::uint32_t color) {
    if (active_body_font != nullptr && active_body_font_pixels != nullptr &&
        active_body_metrics != nullptr) {
        draw_font_text_logical(text, left, top, scale, color,
                               *active_body_font, active_body_font_pixels,
                               *active_body_metrics);
    }
}

enum class FrontendScreen : std::uint8_t {
    Bootup,
    PressStart,
    ProfileManager,
    MainMenu,
    Career,
    Garage,
    QuickRace,
    Options,
};

bool is_original_fng_metadata_label(const char* text) {
    if (text == nullptr || text[0] == '\0') {
        return true;
    }
    // These strings are names of receivers/debug objects stored in the
    // original FNG. They are useful in the probe, but are not visible UI
    // labels in the active FrontEnd state.
    constexpr const char* kMetadata[] = {
        "global sound", "LEAVE SCREEN", "LEAVE HANDLER", "Event Handler",
        "EVENT RESPONSES", "Option title", "little timmy", "Button 1",
        "Button 2", "Button 3", "Enter Name:", "Generic Message", "Donee",
    };
    for (const char* candidate : kMetadata) {
        if (std::strcmp(text, candidate) == 0) {
            return true;
        }
    }
    // MainMenu's statistics panel is another Scrp branch. It must not be
    // composited over the boot/main-menu branch merely because both branches
    // are present in the same original FNG container.
    return std::strstr(text, "Completion:") != nullptr ||
           std::strcmp(text, "Rap Sheet:") == 0 ||
           std::strcmp(text, "Challenge Series:") == 0 ||
           std::strcmp(text, "XX/XX") == 0 ||
           std::strcmp(text, "100%") == 0;
}

void draw_original_fng_labels(const nfsmw::vita::FngUiSummary& fng,
                              FrontendScreen screen) {
    // This is deliberately a literal FEng pass: the string, transform and
    // visibility candidate all come from the extracted FNG object. It is a
    // useful first renderer for the original resource and does not invent a
    // replacement menu. Scrp/FI state selection will later narrow this pass
    // to the active branch instead of drawing all static label candidates.
    const std::uint32_t color = display_rgba(236, 236, 236, 255);
    for (std::size_t index = 0; index < fng.object_count; ++index) {
        const nfsmw::vita::FngObject& object = fng.objects[index];
        const bool active_visibility = object.has_state_visibility
            ? object.state_visibility_candidate : object.visible_candidate;
        if (object.type != 2u || !object.has_text ||
            object.text[0] == '\0' || !object.has_world_position ||
            !active_visibility ||
            is_original_fng_metadata_label(object.text)) {
            continue;
        }
        if (screen == FrontendScreen::MainMenu &&
            (std::strstr(object.text, "Completion:") != nullptr ||
             std::strcmp(object.text, "Rap Sheet:") == 0 ||
             std::strcmp(object.text, "Challenge Series:") == 0 ||
             std::strcmp(object.text, "XX/XX") == 0 ||
             std::strcmp(object.text, "100%") == 0)) {
            continue;
        }
        const int x = static_cast<int>(std::lround(object.canvas_x));
        const int y = static_cast<int>(std::lround(object.canvas_y));
        if (x < 0 || x >= static_cast<int>(kLogicalWidth) ||
            y < 0 || y >= static_cast<int>(kLogicalHeight)) {
            continue;
        }
        bool duplicate = false;
        for (std::size_t previous = 0; previous < index; ++previous) {
            const nfsmw::vita::FngObject& prior = fng.objects[previous];
            if (prior.type == 2u && prior.has_text &&
                std::strcmp(prior.text, object.text) == 0 &&
                prior.has_world_position &&
                (prior.has_state_visibility
                     ? prior.state_visibility_candidate
                     : prior.visible_candidate) &&
                std::abs(static_cast<int>(std::lround(prior.canvas_x)) - x) <=
                    8 &&
                std::abs(static_cast<int>(std::lround(prior.canvas_y)) - y) <=
                    8) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        draw_body_text(object.text, static_cast<unsigned>(x),
                       static_cast<unsigned>(y), 1u, color);
    }
}

void draw_title_text(const char* text, unsigned left, unsigned top,
                     unsigned scale, std::uint32_t color) {
    if (active_title_font != nullptr && active_title_font_pixels != nullptr &&
        active_title_metrics != nullptr) {
        draw_font_text_logical(text, left, top, scale, color,
                               *active_title_font, active_title_font_pixels,
                               *active_title_metrics);
    }
}

const char* frontend_screen_title(FrontendScreen screen) {
    switch (screen) {
    case FrontendScreen::ProfileManager:
        return "PROFILE";
    case FrontendScreen::Career:
        return "CAREER";
    case FrontendScreen::Garage:
        return "GARAGE";
    case FrontendScreen::QuickRace:
        return "QUICK RACE";
    case FrontendScreen::Options:
        return "OPTIONS";
    case FrontendScreen::MainMenu:
    default:
        return "MENU";
    }
}

bool execute_frontend_callback(const nfsmw::vita::FrontendDispatch& dispatch,
                               nfsmw::vita::FngUiSummary& active_fng,
                               FrontendScreen& screen) {
    if (!dispatch.callback_found) {
        return false;
    }
    switch (dispatch.action) {
    case nfsmw::vita::FrontendAction::OpenCareer:
        active_fng = nfsmw::vita::read_frontend_fng(dispatch.target_fng);
        screen = FrontendScreen::ProfileManager;
        return active_fng.read_ok;
    case nfsmw::vita::FrontendAction::OpenQuickRace:
        active_fng = nfsmw::vita::read_frontend_fng(dispatch.target_fng);
        screen = FrontendScreen::QuickRace;
        return active_fng.read_ok;
    case nfsmw::vita::FrontendAction::OpenOptions:
        active_fng = nfsmw::vita::read_frontend_fng(dispatch.target_fng);
        screen = FrontendScreen::Options;
        return active_fng.read_ok;
    case nfsmw::vita::FrontendAction::OpenGarage:
        active_fng = nfsmw::vita::read_frontend_fng(dispatch.target_fng);
        screen = FrontendScreen::Garage;
        return active_fng.read_ok;
    case nfsmw::vita::FrontendAction::Exit:
        return true;
    case nfsmw::vita::FrontendAction::None:
    case nfsmw::vita::FrontendAction::BackToMainMenu:
    default:
        return false;
    }
}

bool fng_has_text(const nfsmw::vita::FngUiSummary& fng, const char* text) {
    if (text == nullptr) {
        return false;
    }
    for (std::size_t i = 0; i < fng.object_count; ++i) {
        if (fng.objects[i].has_text &&
            std::strcmp(fng.objects[i].text, text) == 0) {
            return true;
        }
    }
    return false;
}

void draw_pc_main_menu_overlay(
    const nfsmw::vita::MainMenuTextSet& texts, unsigned selected,
    const nfsmw::vita::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::vita::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local) {
#if 0
    // The PC frontend is a horizontal carousel over the 3D crib.  The old
    // implementation drew the console-style four-row card here, which made
    // an otherwise valid scene look unrelated to the PC game.  Keep this
    // layer in the 640x480 FEng canvas and let the final viewport conversion
    // handle Vita's 960x544 output.
    const std::uint32_t white = display_rgba(244, 244, 244, 255);
    const std::uint32_t muted = display_rgba(164, 164, 164, 255);
    const std::uint32_t orange = display_rgba(236, 151, 25, 255);
    const std::uint32_t panel = display_rgba(3, 5, 9, 225);
    const char* labels[] = {
        texts.career_ok ? texts.career : "CAREER",
        texts.quick_race_ok ? texts.quick_race : "QUICK PLAY",
        texts.options_ok ? texts.options : "OPTIONS",
        texts.exit_ok ? texts.exit : "EXIT",
    };

    // Original frontend splat/graffiti resources.  They sit over the crib
    // and under the navigation widgets in the PC composition.
    if (frontend_asset_probes[2].texture_ok) {
        draw_texture_logical_signed(frontend_asset_pixels[2],
                                    frontend_asset_probes[2].width,
                                    frontend_asset_probes[2].height,
                                    0, 340, 315, 140);
    }
    if (frontend_asset_probes[3].texture_ok) {
        draw_texture_logical_signed(frontend_asset_pixels[3],
                                    frontend_asset_probes[3].width,
                                    frontend_asset_probes[3].height,
                                    418, 335, 220, 130);
    }
    if (frontend_asset_probes[4].texture_ok) {
        draw_texture_logical_signed(frontend_asset_pixels[4],
                                    frontend_asset_probes[4].width,
                                    frontend_asset_probes[4].height,
                                    515, 365, 125, 100);
    }

    // Original frontend grime/splatter resource.  A solid fallback keeps the
    // layout readable when an older frontend pack omits it.
    if (frontend_asset_probes[5].texture_ok) {
        draw_texture_logical_signed(frontend_asset_pixels[5],
                                    frontend_asset_probes[5].width,
                                    frontend_asset_probes[5].height,
                                    306, 331, 334, 149);
    } else {
        fill_rect_logical(306, 331, 334, 149, panel);
    }

    // Music/track card at the lower-left of the PC layout.
    draw_frontend_panel(base_poly, base_poly_pixels_local,
                        28, 403, 274, 50, panel);
    draw_frontend_stripe(base_stripe, base_stripe_pixels_local,
                         28, 403, 274, 3, orange);
    draw_body_text("NINE THOU", 47, 414, 1, white);
    draw_body_text("STYLES OF BEYOND", 47, 433, 1, muted);
    draw_body_text("TRACK", 301, 418, 1, white);

    // Navigation arrows and four compact carousel slots.  The selected slot
    // uses the original Main_Icon_Car_Select artwork; the remaining slots
    // retain the same resource at reduced size until their individual FNG
    // icon requests are decoded.
    draw_title_text("<", 320, 397, 1, muted);
    draw_title_text(">", 580, 397, 1, orange);
    const unsigned slot_x[] = {375, 428, 481, 534};
    for (unsigned i = 0; i < 4; ++i) {
        const bool is_selected = selected == i;
        if (is_selected) {
            fill_rect_logical(slot_x[i] - 7, 382, 49, 4, orange);
            fill_rect_logical(slot_x[i] - 7, 432, 49, 4, orange);
        }
        if (frontend_asset_probes[8].texture_ok) {
            const unsigned size = is_selected ? 43u : 28u;
            const int left = static_cast<int>(slot_x[i]) -
                             static_cast<int>(size / 2u);
            const int top = is_selected ? 389 : 397;
            draw_texture_logical_signed(frontend_asset_pixels[8],
                                        frontend_asset_probes[8].width,
                                        frontend_asset_probes[8].height,
                                        left, top, size, size);
        }
    }
    // The carousel item labels are ordinary FEng body labels. Using
    // FONT_MW_TITLE here produced the oversized Gothic glyphs visible in the
    // previous screenshots; the original FNG uses the body atlas for these.
    draw_body_text(labels[selected < 4 ? selected : 0], 360, 443, 1, white);

    draw_body_text("A  ACCEPT", 33, 461, 1, white);
    draw_body_text("Y  GAME STATS", 145, 461, 1, white);
#endif
    (void)texts;
    (void)selected;
    (void)base_poly;
    (void)base_poly_pixels_local;
    (void)base_stripe;
    (void)base_stripe_pixels_local;
}

void draw_fng_tree(const nfsmw::vita::FngUiSummary& fng,
                   const nfsmw::vita::MainMenuTextSet& texts,
                   const nfsmw::vita::LanguageCatalog& languages,
                   FrontendScreen screen,
                   unsigned selected, bool confirmed,
                   bool profile_created,
                   const nfsmw::vita::TpkTextureProbe& base_poly,
                   const std::uint32_t* base_poly_pixels_local,
                   const nfsmw::vita::TpkTextureProbe& base_stripe,
                   const std::uint32_t* base_stripe_pixels_local) {
    // Until the active FI/Ru state is resolved exactly, do not emit the
    // former hand-written profile/options screens. Their Spanish/English
    // strings and orange selection bars were not read from the active FNG.
    // The caller still renders original FNG image objects below.
    (void)screen;
    (void)selected;
    (void)confirmed;
    (void)profile_created;
    (void)fng;
    (void)texts;
    (void)languages;
    (void)base_poly;
    (void)base_poly_pixels_local;
    (void)base_stripe;
    (void)base_stripe_pixels_local;

    draw_original_fng_labels(fng, screen);
    return;

    // MainMenu.fng contains several nested states (statistics, dialogs and
    // option screens), not only the four entries visible at boot. Rendering
    // every St object together was therefore incorrect: it mixed states and
    // produced labels such as "Challenge Series" on top of the boot menu.
    // Keep the parsed tree loaded, but render the verified boot state until
    // its message/hash state machine is mapped.
    if (screen != FrontendScreen::MainMenu) {
        const std::uint32_t panel = display_rgba(5, 7, 12, 255);
        const std::uint32_t text_color = display_rgba(236, 236, 236, 255);
        draw_frontend_panel(base_poly, base_poly_pixels_local,
                            167, 334, 307, 133, panel);
        if (screen == FrontendScreen::ProfileManager) {
            const char* profile_title = fng_has_text(fng, "profile manager")
                ? (std::strcmp(texts.language, "Spanish") == 0
                       ? "GESTOR DE PERFIL" : "PROFILE MANAGER")
                : "PERFIL";
            draw_body_text(profile_title, 207, 346, 1, text_color);
            draw_body_text(profile_created ? "PERFIL 1" : "SIN PERFIL",
                           220, 372, 1, text_color);
            const unsigned item_count = profile_created ? 2 : 1;
            const char* items[] = {
                profile_created
                    ? (std::strcmp(texts.language, "Spanish") == 0
                           ? "CONTINUAR" : "CONTINUE")
                    : (std::strcmp(texts.language, "Spanish") == 0
                           ? "CREAR PERFIL" : "CREATE PROFILE"),
                std::strcmp(texts.language, "Spanish") == 0
                    ? "BORRAR PERFIL" : "DELETE PROFILE"};
            for (unsigned i = 0; i < item_count; ++i) {
                const unsigned row_top = 397 + i * 23;
                const bool is_selected = selected == i;
                if (is_selected) {
                    fill_rect(logical_x(185), logical_y(row_top - 3),
                              logical_x(454) - logical_x(185),
                              logical_y(row_top + 19) - logical_y(row_top - 3),
                              display_rgba(238, 145, 42, 255));
                }
                draw_body_text(items[i], 197, row_top, 1,
                               is_selected ? display_rgba(18, 22, 30, 255)
                                           : text_color);
            }
            const bool spanish = std::strcmp(texts.language, "Spanish") == 0;
            const char* accept_label = fng_has_text(fng, "Accept")
                ? (spanish ? "ACEPTAR" : "ACCEPT") : "ACEPTAR";
            const char* back_label = fng_has_text(fng, "Back")
                ? (spanish ? "ATRAS" : "BACK") : "ATRAS";
            draw_body_text(accept_label, 197, 446, 1,
                           display_rgba(140, 180, 180, 255));
            draw_body_text(back_label, 370, 446, 1,
                           display_rgba(140, 180, 180, 255));
            (void)fng;
            (void)texts;
            return;
        }
        if (screen == FrontendScreen::Options) {
            const unsigned visible_rows = 5;
            const unsigned count = languages.count;
            unsigned first = 0;
            if (count > visible_rows && selected >= visible_rows) {
                first = selected - visible_rows + 1;
            }
            draw_frontend_panel(base_poly, base_poly_pixels_local,
                                167, 334, 307, 136, panel);
            draw_body_text("IDIOMA", 207, 346, 1, text_color);
            for (unsigned row = 0; row < visible_rows && first + row < count;
                 ++row) {
                const unsigned option_index = first + row;
                const unsigned row_top = 371 + row * 21;
                const bool is_selected = selected == option_index;
                if (is_selected) {
                    fill_rect(logical_x(185), logical_y(row_top - 3),
                              logical_x(454) - logical_x(185),
                              logical_y(row_top + 18) - logical_y(row_top - 3),
                              display_rgba(238, 145, 42, 255));
                }
                draw_body_text(languages.options[option_index].display_name,
                               197, row_top, 1,
                               is_selected ? display_rgba(18, 22, 30, 255)
                                           : text_color);
            }
            if (count == 0) {
                draw_body_text("SIN IDIOMAS", 197, 382, 1, text_color);
            }
            (void)fng;
            (void)texts;
            return;
        }
        // Do not paint diagnostic labels over an original FNG. Until the
        // receiver/state table is complete, leave the real screen content
        // clean instead of presenting "ORIGINAL FNG LOADED" as if it were a
        // game label.
        (void)frontend_screen_title(screen);
        (void)fng;
        (void)texts;
        (void)selected;
        (void)confirmed;
        return;
    }

    // The provisional PC overlay (hard-coded track card, arrows, repeated
    // car icon and labels) is deliberately disabled. MainMenu.fng image
    // objects were already rendered by draw_scene_screen; until the exact
    // MsgR/FI state is mapped, do not draw a non-original approximation.
    (void)fng;
    (void)texts;
    (void)languages;
    (void)selected;
    (void)confirmed;
    (void)base_poly;
    (void)base_poly_pixels_local;
    (void)base_stripe;
    (void)base_stripe_pixels_local;
}

void draw_scene_screen(bool active, bool bun_ok, bool frontend_ok,
                       unsigned selected, bool confirmed,
                       const nfsmw::vita::TpkTextureProbe& logo,
                       const std::uint32_t* logo_pixels,
                       const nfsmw::vita::TpkTextureProbe& ea,
                       const std::uint32_t* ea_pixels_local,
                       const nfsmw::vita::TpkTextureProbe& base_poly,
                       const std::uint32_t* base_poly_pixels_local,
                       const nfsmw::vita::TpkTextureProbe& base_stripe,
                       const std::uint32_t* base_stripe_pixels_local,
                       const nfsmw::vita::FngUiSummary& fng,
                       const nfsmw::vita::MainMenuTextSet& texts,
                       const nfsmw::vita::LanguageCatalog& languages,
                       FrontendScreen screen, bool profile_created) {
    (void)active;
    (void)bun_ok;
    (void)frontend_ok;
    (void)ea;
    (void)ea_pixels_local;
    const bool show_crib_scene = screen == FrontendScreen::MainMenu ||
                                 screen == FrontendScreen::PressStart;
    const bool show_world_scene = show_crib_scene ||
                                  screen == FrontendScreen::Career ||
                                  screen == FrontendScreen::Garage ||
                                  screen == FrontendScreen::QuickRace;
    const std::uint32_t background = display_rgba(17, 25, 36, 255);

    for (unsigned y = 0; y < kScreenHeight; ++y) {
        for (unsigned x = 0; x < kScreenWidth; ++x) {
            framebuffer[y * kScreenPitch + x] = background;
        }
    }
    // The PC frontend is a 3D crib scene, not a flat logo-and-menu card. The
    // Stream the original crib platform and BMW M3 GTR E46 geometry behind
    // the FEng panels. The scene uses bounded software passes for Vita3K;
    // the source meshes are original game assets, not hand-drawn substitutes.
    const bool use_crib_scene_layer = screen == FrontendScreen::MainMenu ||
                                      screen == FrontendScreen::PressStart;
    const bool restore_crib_scene_layer = use_crib_scene_layer &&
                                          crib_scene_layer_ready;
    if (restore_crib_scene_layer) {
        std::memcpy(framebuffer, crib_scene_pixels, sizeof(framebuffer));
    } else if (show_world_scene) {
        if (screen == FrontendScreen::QuickRace) {
            draw_menu_world("FRONTEND/PLATFORMS/CAR_LOT.BIN", "SKY",
                            "CONCRETEFLOOR");
            // Car_Select is still a frontend screen, but the original menu
            // places the selected vehicle in front of the lot. Reuse the
            // generic vehicle scene pass here; the asset path is the only
            // vehicle-specific input, not the renderer.
            draw_menu_car();
        } else if (screen == FrontendScreen::Career ||
                   screen == FrontendScreen::Garage) {
            draw_menu_world("FRONTEND/PLATFORMS/CAREER_SAFEHOUSE.BIN",
                            "CRIB1_OBJECTS", "floor");
        } else {
            draw_menu_platform();
            draw_menu_car();
        }
        if (use_crib_scene_layer) {
            std::memcpy(crib_scene_pixels, framebuffer, sizeof(framebuffer));
            crib_scene_layer_ready = true;
        }
    }

    // Draw only image nodes and inherited positions from the active original
    // FNG. There is intentionally no guessed logo rectangle or diagnostic
    // header when FrontB/FNG is unavailable.
    // MainMenu.fng owns the main composition's image-resource table. Other
    // FNGs have different resource indices; feeding them through this
    // MainMenu-only resolver made MW_Logo repeat across Car_Select/Options.
    // Their text and 3D scene remain driven by their own original FNG data.
    if (fng.read_ok && std::strcmp(fng.fng_name, "MainMenu.fng") == 0) {
        (void)draw_fng_main_menu_images(
            fng, logo, logo_pixels, base_poly, base_poly_pixels_local,
            base_stripe, base_stripe_pixels_local);
    }

    if (screen == FrontendScreen::Bootup) {
        return;
    }
    if (screen == FrontendScreen::PressStart) {
        return;
    }

    if (fng.read_ok) {
        draw_fng_tree(fng, texts, languages, screen, selected, confirmed,
                      profile_created, base_poly, base_poly_pixels_local,
                      base_stripe, base_stripe_pixels_local);
    }
}

bool refresh_language_title_metrics(
    const nfsmw::vita::LanguageCatalog& languages,
    nfsmw::vita::FontMetricsProbe& metrics) {
    metrics = nfsmw::vita::FontMetricsProbe{};
    if (!languages.read_ok || languages.selected >= languages.count) {
        return false;
    }
    char path[128]{};
    if (!nfsmw::vita::resolve_data_path(
            languages.options[languages.selected].relative_path,
            path, sizeof(path))) {
        return false;
    }
    metrics = nfsmw::vita::read_font_metrics(path, "font_mw_title");
    return metrics.read_ok;
}

} // namespace

int main(int, char**) {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    const int audio_port = sceAudioOutOpenPort(
        SCE_AUDIO_OUT_PORT_TYPE_MAIN, kAudioBufferFrames, 48000,
        SCE_AUDIO_OUT_MODE_STEREO);
    alignas(64) std::int16_t audio_buffer[kAudioBufferFrames * 2]{};

    // Large game data is installed manually at ux0:/data/nfsmw/. The
    // resolver falls back to app0:/data/ so the small VPK smoke test remains
    // useful during development.
    char globala_path[128]{};
    char globalb_path[128]{};
    const bool globala_found = nfsmw::vita::resolve_data_path(
        "GLOBAL/GLOBALA.BUN", globala_path, sizeof(globala_path));
    const bool globalb_found = nfsmw::vita::resolve_data_path(
        "GLOBAL/GLOBALB.BUN", globalb_path, sizeof(globalb_path));
    const bool loading_layout_found = globala_found &&
        nfsmw::vita::contains_ascii_resource(globala_path, "loading_boot.fng");
    static const nfsmw::vita::FngUiSummary bootup_fng =
        nfsmw::vita::read_frontend_fng("MC_Bootup.fng");
    static const nfsmw::vita::FngUiSummary press_start_fng =
        nfsmw::vita::read_frontend_fng("PressStart.fng");
    static const nfsmw::vita::FngUiSummary profile_manager_fng =
        nfsmw::vita::read_frontend_fng("MC_ProfileManager.fng");
    static const nfsmw::vita::FngUiSummary main_menu =
        nfsmw::vita::read_main_menu_fng();
    const nfsmw::vita::FngUiSummary* layout_summaries[] = {
        &bootup_fng, &press_start_fng, &profile_manager_fng, &main_menu};
    // This file is deliberately external to the VPK. It gives the next
    // reverse-engineering pass a reproducible map of the original FEng
    // states as parsed on the target, including offsets and canvas positions.
    nfsmw::vita::write_frontend_layout_map(
        layout_summaries, sizeof(layout_summaries) / sizeof(layout_summaries[0]),
        "ux0:/data/nfsmw/frontend_layout_map.txt");
    nfsmw::vita::LanguageCatalog language_catalog =
        nfsmw::vita::read_language_catalog();
    nfsmw::vita::MainMenuTextSet menu_texts =
        nfsmw::vita::read_main_menu_texts();

    nfsmw::vita::TpkTextureProbe logo;
    if (globala_found) {
        logo = nfsmw::vita::read_global_texture(
            globala_path, 0, 0, mw_logo_pixels,
            sizeof(mw_logo_pixels) / sizeof(mw_logo_pixels[0]));
    }
    // MainMenu.fng references its own MW_Logo.tga. Prefer that frontend
    // resource when available; GLOBAL remains the boot-layout fallback.
    nfsmw::vita::TpkTextureProbe frontend_logo =
        nfsmw::vita::read_frontend_texture(
            "MW_Logo.tga", frontend_logo_pixels,
            sizeof(frontend_logo_pixels) / sizeof(frontend_logo_pixels[0]));
    if (!frontend_logo.texture_ok) {
        frontend_logo = nfsmw::vita::read_frontend_texture(
            "MW_Logo", frontend_logo_pixels,
            sizeof(frontend_logo_pixels) / sizeof(frontend_logo_pixels[0]));
    }
    const std::uint32_t* active_logo_pixels = mw_logo_pixels;
    if (frontend_logo.texture_ok) {
        logo = frontend_logo;
        active_logo_pixels = frontend_logo_pixels;
    }
    // MainMenu.fng uses these two shared primitives for its black panels and
    // green rules. Try the resource names emitted by the FNG first and the
    // extension form second; both naming conventions occur in clean PC data.
    nfsmw::vita::TpkTextureProbe base_poly =
        nfsmw::vita::read_frontend_texture(
            "BasePoly", base_poly_pixels,
            sizeof(base_poly_pixels) / sizeof(base_poly_pixels[0]));
    if (!base_poly.texture_ok) {
        base_poly = nfsmw::vita::read_frontend_texture(
            "BasePoly.tga", base_poly_pixels,
            sizeof(base_poly_pixels) / sizeof(base_poly_pixels[0]));
    }
    // BasePoly is stored in the original GlobalMessageTextures.tpk
    // (GLOBALA record 4), not in FrontB.lzc. The FNG only carries the
    // resource name, so keep the lookup data-driven but use the original
    // BUN/TPK that owns that name.
    if (!base_poly.texture_ok && globala_found) {
        base_poly = nfsmw::vita::read_global_texture(
            globala_path, 0, 4, base_poly_pixels,
            sizeof(base_poly_pixels) / sizeof(base_poly_pixels[0]));
    }
    nfsmw::vita::TpkTextureProbe base_stripe =
        nfsmw::vita::read_frontend_texture(
            "BaseStripe", base_stripe_pixels,
            sizeof(base_stripe_pixels) / sizeof(base_stripe_pixels[0]));
    if (!base_stripe.texture_ok) {
        base_stripe = nfsmw::vita::read_frontend_texture(
            "BaseStripe.tga", base_stripe_pixels,
            sizeof(base_stripe_pixels) / sizeof(base_stripe_pixels[0]));
    }
    // BaseStripe belongs to GlobalTextures.tpk in GLOBALB (record 27).
    if (!base_stripe.texture_ok && globalb_found) {
        base_stripe = nfsmw::vita::read_global_texture(
            globalb_path, 0, 27, base_stripe_pixels,
            sizeof(base_stripe_pixels) / sizeof(base_stripe_pixels[0]));
    }
    // FrontB's decorative assets are part of the original MainMenu tree.
    // Decode them once during startup; the renderer can then place them from
    // the FNG resource-request indices without repeatedly walking FrontB.
    for (unsigned asset = 0; asset < kFrontendAssetCount; ++asset) {
        frontend_asset_probes[asset] = nfsmw::vita::read_frontend_texture(
            kFrontendAssetNames[asset], frontend_asset_pixels[asset],
            kFrontendAssetPixelCapacity);
    }
    // The Xbox-style crib is stored beside the platform geometry. Its
    // console TPK uses records with the original texture names and DXT1/DXT3
    // payloads; prefer the industrial atlas used by the garage scene and
    // retain FLOOR1 as a real-resource fallback for incomplete releases.
    platform_texture = nfsmw::vita::read_platform_texture(
        "INDUSTRIAL_SCENE", platform_texture_pixels,
        sizeof(platform_texture_pixels) / sizeof(platform_texture_pixels[0]));
    platform_floor_texture = nfsmw::vita::read_platform_texture(
        "FLOOR1", platform_floor_pixels,
        sizeof(platform_floor_pixels) / sizeof(platform_floor_pixels[0]));
    load_menu_car_texture();
    nfsmw::vita::TpkTextureProbe ea;
    if (globalb_found) {
        ea = nfsmw::vita::read_global_texture(
            globalb_path, 0, 0, ea_pixels,
            sizeof(ea_pixels) / sizeof(ea_pixels[0]));
    }
    nfsmw::vita::TpkTextureProbe font_body;
    if (globala_found) {
        // GlobalMessageTextures.tpk record 2 is FONT_MW_BODY. The public
        // resource index confirms the record order: MW_LOGO, COP_LIGHT,
        // FONT_MW_BODY, COP_LIGHT_FLASH and BASEPOLY.
        font_body = nfsmw::vita::read_global_texture(
            globala_path, 0, 2, font_body_pixels,
            sizeof(font_body_pixels) / sizeof(font_body_pixels[0]));
    }
    const nfsmw::vita::TpkTextureProbe font_title =
        nfsmw::vita::read_frontend_texture(
            "FONT_MW_TITLE", font_title_pixels,
            sizeof(font_title_pixels) / sizeof(font_title_pixels[0]));
    const auto log_original_texture =
        [](const char* name, const nfsmw::vita::TpkTextureProbe& probe) {
            sceClibPrintf(
                "[NFS-ORIGINAL] texture=%s read=%u metadata=%u decoded=%u "
                "index=%u size=%u dims=%ux%u compression=0x%08x\\n",
                name != nullptr ? name : "(null)",
                probe.read_ok ? 1u : 0u, probe.metadata_ok ? 1u : 0u,
                probe.texture_ok ? 1u : 0u, probe.texture_index,
                probe.image_size, probe.width, probe.height, probe.compression);
        };
    log_original_texture("MW_Logo", logo);
    log_original_texture("BasePoly", base_poly);
    log_original_texture("BaseStripe", base_stripe);
    log_original_texture("PlatformCrib/INDUSTRIAL_SCENE", platform_texture);
    log_original_texture("PlatformCrib/FLOOR1", platform_floor_texture);
    log_original_texture("BMW/TEXTURES", car_texture);
    log_original_texture("GlobalB/EA", ea);
    log_original_texture("FONT_MW_BODY", font_body);
    log_original_texture("FONT_MW_TITLE", font_title);
    sceClibPrintf(
        "[NFS-ORIGINAL] FNG boot=%u press_start=%u profile=%u main_menu=%u "
        "main_objects=%u main_images=%u main_states=%u\\n",
        bootup_fng.read_ok ? 1u : 0u, press_start_fng.read_ok ? 1u : 0u,
        profile_manager_fng.read_ok ? 1u : 0u, main_menu.read_ok ? 1u : 0u,
        main_menu.object_count, main_menu.image_count, main_menu.state_count);
    char language_font_path[128]{};
    bool language_font_found = false;
    if (language_catalog.read_ok &&
        language_catalog.selected < language_catalog.count) {
        language_font_found = nfsmw::vita::resolve_data_path(
            language_catalog.options[language_catalog.selected].relative_path,
            language_font_path, sizeof(language_font_path));
    }
    if (!language_font_found) {
        language_font_found = nfsmw::vita::resolve_data_path(
            "LANGUAGES/English.bin", language_font_path,
            sizeof(language_font_path));
    }
    nfsmw::vita::FontMetricsProbe body_metrics;
    if (globala_found) {
        body_metrics = nfsmw::vita::read_font_metrics(
            globala_path, "font_mw_body");
    }
    nfsmw::vita::FontMetricsProbe title_metrics;
    if (language_font_found) {
        title_metrics = nfsmw::vita::read_font_metrics(
            language_font_path, "font_mw_title");
    }
    active_body_font = &font_body;
    active_title_font = &font_title;
    active_body_metrics = &body_metrics;
    active_title_metrics = &title_metrics;
    active_body_font_pixels = font_body_pixels;
    active_title_font_pixels = font_title_pixels;

    // The selected language controls localized movie names too. The clean
    // release has English VP6 movies only; packaging copies the available
    // VP60 AVI files and this player falls back to English when a localized
    // movie is absent. The original PC frontend has three relevant
    // movie assets: EA logo, PSA, and the idle attract movie.
    nfsmw::vita::VitaVideo ealogo_video;
    nfsmw::vita::VitaVideo psa_video;
    nfsmw::vita::VitaVideo attract_movie_video;
    nfsmw::vita::VitaVideo* current_video = nullptr;
    unsigned movie_stage = 0;
    FrontendScreen movie_return_screen = FrontendScreen::PressStart;
    unsigned movie_return_selected = 0;
    auto open_movie_stage = [&](unsigned stage) {
        ealogo_video.close();
        psa_video.close();
        attract_movie_video.close();
        current_video = nullptr;
        bool opened = false;
        if (stage == 0) {
            opened = ealogo_video.open_movie("ealogo", menu_texts.language);
        } else if (stage == 1) {
            opened = psa_video.open_movie("psa", menu_texts.language);
        } else if (stage == 2) {
            opened = attract_movie_video.open_movie(
                "attract_movie", menu_texts.language);
        }
        if (opened) {
            movie_stage = stage;
            current_video = stage == 0
                ? &ealogo_video
                : stage == 1 ? &psa_video : &attract_movie_video;
        }
        return opened;
    };
    bool video_frame_ready = false;
    if (open_movie_stage(0) || open_movie_stage(1)) {
        video_frame_ready = current_video->decode_next(
            video_pixels, sizeof(video_pixels) / sizeof(video_pixels[0]),
            kVideoWidth, kVideoHeight);
    }

    auto pump_audio = [&]() {
        if (audio_port < 0 || current_video == nullptr ||
            !current_video->is_open() || !current_video->has_audio()) {
            return;
        }
        const int remaining = sceAudioOutGetRestSample(audio_port);
        if (remaining >= kAudioBufferFrames) {
            return;
        }
        std::size_t frames = 0;
        if (!current_video->take_audio(audio_buffer, kAudioBufferFrames,
                                       frames)) {
            return;
        }
        if (frames < kAudioBufferFrames) {
            std::memset(audio_buffer + frames * 2u, 0,
                        (kAudioBufferFrames - frames) * 2u *
                            sizeof(audio_buffer[0]));
        }
        sceAudioOutOutput(audio_port, audio_buffer);
    };
    pump_audio();

    const bool frontend_layout_found = bootup_fng.read_ok &&
                                       press_start_fng.read_ok &&
                                       profile_manager_fng.read_ok &&
                                       main_menu.read_ok &&
                                       loading_layout_found &&
                                       menu_texts.read_ok &&
                                       font_body.texture_ok &&
                                       font_title.texture_ok &&
                                       body_metrics.read_ok &&
                                       title_metrics.read_ok;
    const bool bun_ok = logo.read_ok && ea.read_ok;
    unsigned selected = 0;
    bool confirmed = false;
    bool profile_created = false;
    std::uint32_t boot_frames = 0;
    std::uint32_t idle_frames = 0;
    FrontendScreen screen = FrontendScreen::Bootup;
    nfsmw::vita::FngUiSummary active_fng = bootup_fng;
    if (screen == FrontendScreen::Bootup && video_frame_ready) {
        draw_video_frame(video_pixels, kVideoWidth, kVideoHeight);
    } else {
        draw_scene_screen(false, bun_ok, frontend_layout_found, selected,
                          confirmed, logo, active_logo_pixels, ea, ea_pixels,
                          base_poly, base_poly_pixels, base_stripe,
                          base_stripe_pixels, active_fng, menu_texts,
                          language_catalog, screen, profile_created);
    }

    SceDisplayFrameBuf frame_buffer{};
    frame_buffer.size = sizeof(frame_buffer);
    frame_buffer.base = framebuffer;
    frame_buffer.pitch = kScreenPitch;
    frame_buffer.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame_buffer.width = kScreenWidth;
    frame_buffer.height = kScreenHeight;
    sceDisplaySetFrameBuf(&frame_buffer, SCE_DISPLAY_SETBUF_NEXTFRAME);

    std::uint32_t previous_buttons = 0;
    std::uint64_t video_frame_accumulator = 0;
    while (true) {
        SceCtrlData pad{};
        sceCtrlPeekBufferPositive(0, &pad, 1);

        const bool start_pressed =
            (pad.buttons & SCE_CTRL_START) != 0 &&
            (previous_buttons & SCE_CTRL_START) == 0;
        const bool cross_pressed =
            (pad.buttons & SCE_CTRL_CROSS) != 0 &&
            (previous_buttons & SCE_CTRL_CROSS) == 0;
        const bool up_pressed =
            (pad.buttons & SCE_CTRL_UP) != 0 &&
            (previous_buttons & SCE_CTRL_UP) == 0;
        const bool down_pressed =
            (pad.buttons & SCE_CTRL_DOWN) != 0 &&
            (previous_buttons & SCE_CTRL_DOWN) == 0;
        const bool left_pressed =
            (pad.buttons & SCE_CTRL_LEFT) != 0 &&
            (previous_buttons & SCE_CTRL_LEFT) == 0;
        const bool right_pressed =
            (pad.buttons & SCE_CTRL_RIGHT) != 0 &&
            (previous_buttons & SCE_CTRL_RIGHT) == 0;
        const bool circle_pressed =
            (pad.buttons & SCE_CTRL_CIRCLE) != 0 &&
            (previous_buttons & SCE_CTRL_CIRCLE) == 0;
        bool redraw = false;

        // The Vita display loop runs at 60 Hz. Decode according to the
        // container's average frame rate instead of advancing one VP6 frame
        // on every vblank; otherwise a 30 fps EA logo would play twice as
        // fast. One frame is decoded at a time and copied into the display
        // buffer, keeping memory bounded.
        if (screen == FrontendScreen::Bootup && current_video != nullptr &&
            current_video->is_open()) {
            const nfsmw::vita::VideoInfo& video_info = current_video->info();
            const std::uint64_t frame_rate_den =
                video_info.frame_rate_den == 0 ? 1u : video_info.frame_rate_den;
            const std::uint64_t frame_threshold = 60u * frame_rate_den;
            video_frame_accumulator += video_info.frame_rate_num == 0
                ? 30u
                : video_info.frame_rate_num;
            if (video_frame_accumulator >= frame_threshold) {
                video_frame_accumulator -= frame_threshold;
                if (current_video->decode_next(
                        video_pixels,
                        sizeof(video_pixels) / sizeof(video_pixels[0]),
                        kVideoWidth, kVideoHeight)) {
                    video_frame_ready = true;
                    redraw = true;
                } else {
                    current_video->close();
                    video_frame_ready = false;
                    if (movie_stage == 0 && open_movie_stage(1)) {
                        video_frame_ready = current_video->decode_next(
                            video_pixels,
                            sizeof(video_pixels) / sizeof(video_pixels[0]),
                            kVideoWidth, kVideoHeight);
                    } else {
                        current_video = nullptr;
                    if (movie_stage == 2) {
                        screen = movie_return_screen;
                        active_fng = screen == FrontendScreen::MainMenu
                            ? main_menu : press_start_fng;
                        selected = movie_return_selected;
                    } else {
                        screen = FrontendScreen::PressStart;
                        active_fng = press_start_fng;
                        selected = 0;
                    }
                    confirmed = false;
                    }
                    video_frame_accumulator = 0;
                    redraw = true;
                }
            }
        }
        pump_audio();

        if (screen == FrontendScreen::Bootup) {
            ++boot_frames;
            if ((current_video != nullptr && current_video->is_open() &&
                 (start_pressed || cross_pressed)) ||
                (current_video == nullptr &&
                 (boot_frames >= 120 || start_pressed || cross_pressed))) {
                ealogo_video.close();
                psa_video.close();
                attract_movie_video.close();
                current_video = nullptr;
                video_frame_ready = false;
                if (movie_stage == 2) {
                    screen = movie_return_screen;
                    active_fng = screen == FrontendScreen::MainMenu
                        ? main_menu : press_start_fng;
                    selected = movie_return_selected;
                } else {
                    screen = FrontendScreen::PressStart;
                    active_fng = press_start_fng;
                    selected = 0;
                }
                confirmed = false;
                redraw = true;
            }
        } else if (screen == FrontendScreen::PressStart) {
            if (start_pressed || cross_pressed) {
                screen = FrontendScreen::ProfileManager;
                active_fng = profile_manager_fng;
                selected = 0;
                confirmed = false;
                redraw = true;
            }
        } else if (screen == FrontendScreen::ProfileManager) {
            const unsigned profile_items = profile_created ? 2 : 1;
            if (up_pressed) {
                selected = selected == 0 ? profile_items - 1 : selected - 1;
                confirmed = false;
                redraw = true;
            }
            if (down_pressed) {
                selected = (selected + 1) % profile_items;
                confirmed = false;
                redraw = true;
            }
            if (circle_pressed) {
                screen = FrontendScreen::PressStart;
                active_fng = press_start_fng;
                selected = 0;
                confirmed = false;
                redraw = true;
            }
            if (cross_pressed) {
                if (selected == 0) {
                    profile_created = true;
                    screen = FrontendScreen::MainMenu;
                    active_fng = main_menu;
                    selected = 0;
                    confirmed = true;
                } else {
                    profile_created = false;
                    selected = 0;
                    confirmed = false;
                }
                redraw = true;
            }
        } else if (screen == FrontendScreen::Options) {
            if (language_catalog.count != 0) {
                if (up_pressed) {
                    selected = selected == 0
                        ? language_catalog.count - 1 : selected - 1;
                    confirmed = false;
                    redraw = true;
                }
                if (down_pressed) {
                    selected = (selected + 1) % language_catalog.count;
                    confirmed = false;
                    redraw = true;
                }
                if (circle_pressed) {
                    screen = FrontendScreen::MainMenu;
                    active_fng = main_menu;
                    selected = 2;
                    confirmed = false;
                    redraw = true;
                }
                if (cross_pressed &&
                    nfsmw::vita::select_language(selected)) {
                    language_catalog.selected = selected;
                    menu_texts = nfsmw::vita::read_main_menu_texts();
                    const bool title_ok = refresh_language_title_metrics(
                        language_catalog, title_metrics);
                    language_font_found = title_ok;
                    active_title_metrics = &title_metrics;
                    confirmed = title_ok;
                    redraw = true;
                }
            }
        } else {
            if (up_pressed) {
                if (screen == FrontendScreen::MainMenu) {
                    selected = selected == 0 ? 3 : selected - 1;
                }
                confirmed = false;
                redraw = true;
            }
            if (left_pressed && screen == FrontendScreen::MainMenu) {
                selected = selected == 0 ? 3 : selected - 1;
                confirmed = false;
                redraw = true;
            }
            if (right_pressed && screen == FrontendScreen::MainMenu) {
                selected = (selected + 1) % 4;
                confirmed = false;
                redraw = true;
            }
            if (down_pressed) {
                if (screen == FrontendScreen::MainMenu) {
                    selected = (selected + 1) % 4;
                }
                confirmed = false;
                redraw = true;
            }
            if (circle_pressed && screen != FrontendScreen::MainMenu) {
                screen = FrontendScreen::MainMenu;
                active_fng = main_menu;
                selected = 0;
                confirmed = false;
                redraw = true;
            }
            if (cross_pressed) {
                const nfsmw::vita::FrontendDispatch dispatch =
                    nfsmw::vita::resolve_frontend_callback(active_fng, selected);
                const bool executed = execute_frontend_callback(
                    dispatch, active_fng, screen);
                if (dispatch.action == nfsmw::vita::FrontendAction::Exit) {
                    break;
                }
                if (screen == FrontendScreen::Options) {
                    selected = language_catalog.selected;
                }
                confirmed = executed;
                redraw = true;
            }
        }

        // The PC frontend enters its attract movie after a period without
        // input. Keep this independent from the boot movie chain: pressing a
        // button during the attract movie returns to the screen that launched
        // it, and finishing the movie does the same.
        const bool any_input = start_pressed || cross_pressed || up_pressed ||
                               down_pressed || left_pressed || right_pressed ||
                               circle_pressed;
        if (screen == FrontendScreen::PressStart ||
            screen == FrontendScreen::MainMenu) {
            if (any_input) {
                idle_frames = 0;
            } else if (idle_frames < 0xffffffffu) {
                ++idle_frames;
            }
            if (idle_frames >= 60u * 15u) {
                movie_return_screen = screen;
                movie_return_selected = selected;
                if (open_movie_stage(2)) {
                    screen = FrontendScreen::Bootup;
                    active_fng = press_start_fng;
                    video_frame_ready = current_video->decode_next(
                        video_pixels,
                        sizeof(video_pixels) / sizeof(video_pixels[0]),
                        kVideoWidth, kVideoHeight);
                    boot_frames = 0;
                    video_frame_accumulator = 0;
                    idle_frames = 0;
                    redraw = true;
                } else {
                    // Do not retry every frame when an optional attract file
                    // is absent from an older package.
                    idle_frames = 0;
                }
            }
        } else if (screen != FrontendScreen::Bootup) {
            idle_frames = 0;
        }

        if (redraw) {
            if (screen == FrontendScreen::Bootup && video_frame_ready) {
                draw_video_frame(video_pixels, kVideoWidth, kVideoHeight);
            } else {
        draw_scene_screen(screen == FrontendScreen::MainMenu,
                          bun_ok, frontend_layout_found, selected,
                          confirmed, logo, active_logo_pixels, ea,
                          ea_pixels, base_poly, base_poly_pixels, base_stripe,
                          base_stripe_pixels, active_fng, menu_texts,
                          language_catalog, screen, profile_created);
            }
        }
        previous_buttons = pad.buttons;
        sceDisplayWaitVblankStart();
    }

    if (audio_port >= 0) {
        sceAudioOutOutput(audio_port, nullptr);
        sceAudioOutReleasePort(audio_port);
    }
    sceKernelExitProcess(0);
    return 0;
}
