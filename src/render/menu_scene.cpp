#include "nfsmw/render/frontend_renderer.hpp"
#include "nfsmw/platform/file.hpp"
#include <cmath>
#include "nfsmw/render/software_rasterizer.hpp"
#include "nfsmw/render/triangle_budget.hpp"
#include <cstring>
#include <initializer_list>
namespace nfsmw::render {
int FrontendRenderer::menu_car_screen_x(float logical_value) {
    return static_cast<int>(kViewportLeft +
                            logical_value * kViewportWidth /
                                static_cast<float>(kLogicalWidth));
}


int FrontendRenderer::menu_car_screen_y(float logical_value) {
    return static_cast<int>(kViewportTop +
                            logical_value * kViewportHeight /
                                static_cast<float>(kLogicalHeight));
}


bool FrontendRenderer::rasterize_menu_car_triangle(float x0, float y0, float z0, float x1,
                                 float y1, float z1, float x2, float y2,
                                 float z2, std::uint32_t color,
                                 float u0, float v0,
                                 float u1, float v1,
                                 float u2, float v2,
                                 const nfsmw::assets::TpkTextureProbe* texture,
                                 const std::uint32_t* texture_pixels) {
    const ScreenVertex vertices[3] = {{x0,y0,z0,u0,v0},{x1,y1,z1,u1,v1},{x2,y2,z2,u2,v2}};
    TextureView image;
    if (texture && texture->texture_ok) image = {texture_pixels,texture->width,texture->height};
    return rasterize_triangle({framebuffer,menu_car_depth,kScreenWidth,kScreenHeight,kScreenPitch},
                              vertices,color,image);
}


unsigned FrontendRenderer::draw_menu_geometry_scene(float logical_center_x, float logical_base_y,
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
    TriangleBudget triangle_budget(max_triangles);
    unsigned rendered_meshes = 0;
    unsigned drawn_triangles = 0;
    for (unsigned mesh_index = 0; mesh_index < menu_car_scene.mesh_count &&
                                   triangle_budget.remaining() != 0;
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
            triangle_budget.take_indices(mesh.index_count);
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
            const float alpha = static_cast<float>((color0 >> 24u) & 0xffu) +
                                static_cast<float>((color1 >> 24u) & 0xffu) +
                                static_cast<float>((color2 >> 24u) & 0xffu);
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
    }
    return drawn_triangles;
}


void FrontendRenderer::draw_menu_world(const char* world_path, const char* background_name,
                     const char* floor_name) {
    if (!load_menu_world_scene(world_path, background_name, floor_name)) {
        nfsmw::platform::log("[NFS-ORIGINAL] world NOT DRAWN path=%s bg=%s floor=%s "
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
        nfsmw::platform::log("[NFS-ORIGINAL] world DRAWN path=%s geometry=%u "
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


void FrontendRenderer::draw_menu_platform() {
    draw_menu_world("FRONTEND/PLATFORMS/PlatformCrib.BIN",
                    "INDUSTRIAL_SCENE", "FLOOR1");
}


void FrontendRenderer::draw_menu_car() {
    active_geometry_uses_platform_materials = false;
    active_geometry_uses_vehicle_materials = true;
    active_geometry_texture = car_texture.texture_ok ? &car_texture : nullptr;
    active_geometry_texture_pixels = car_texture.texture_ok
        ? car_texture_pixels : nullptr;
    if (!load_menu_car_scene()) {
        static bool car_failed_logged = false;
        if (!car_failed_logged) {
            nfsmw::platform::log("[NFS-ORIGINAL] BMW NOT DRAWN geometry=0 "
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
        nfsmw::platform::log("[NFS-ORIGINAL] BMW DRAWN geometry=1 texture=%u "
                      "meshes=%u triangles=%u bytes=%u\\n",
                      car_texture.texture_ok ? 1u : 0u,
                      menu_car_scene.mesh_count, triangles,
                      static_cast<unsigned>(menu_car_scene.geometry_size));
        car_loaded_logged = true;
    }
    active_geometry_uses_vehicle_materials = false;
    (void)triangles;
}

}
