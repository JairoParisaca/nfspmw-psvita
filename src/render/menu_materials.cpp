#include "nfsmw/render/frontend_renderer.hpp"
#include "nfsmw/platform/file.hpp"
#include <cmath>
#include <cstring>
#include <initializer_list>
namespace nfsmw::render {
bool FrontendRenderer::ensure_menu_vehicle_paths() {
    return menu_vehicle_paths.geometry[0] != '\0' ||
           nfsmw::vita::make_menu_vehicle_asset_paths(
               kMenuVehicleDirectory, menu_vehicle_paths);
}


bool FrontendRenderer::load_menu_car_scene() {
    menu_car_scene = MenuCarScene{};
    if (!ensure_menu_vehicle_paths()) {
        return false;
    }
    return load_menu_geometry_scene(menu_vehicle_paths.geometry);
}


void FrontendRenderer::load_menu_car_texture() {
    car_texture = nfsmw::assets::TpkTextureProbe{};
    active_vehicle_texture_path[0] = '\0';
    reset_vehicle_material_cache();
    if (!ensure_menu_vehicle_paths()) {
        return;
    }
    char path[128]{};
    if (!nfsmw::assets::resolve_data_path(menu_vehicle_paths.textures, path,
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
    car_texture = nfsmw::assets::read_vehicle_texture(
        path, "MISC", car_texture_pixels,
        sizeof(car_texture_pixels) / sizeof(car_texture_pixels[0]));
}


bool FrontendRenderer::build_platform_tpk_name(const char* material_name, char* destination,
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


nfsmw::assets::TpkTextureProbe FrontendRenderer::read_named_world_texture(
    const char* world_path, const char* material_name, std::uint32_t* pixels,
    std::size_t pixel_capacity) {
    nfsmw::assets::TpkTextureProbe result;
    if (world_path == nullptr || material_name == nullptr ||
        material_name[0] == '\0') {
        return result;
    }
    char tpk_name[64]{};
    if (!build_platform_tpk_name(material_name, tpk_name, sizeof(tpk_name))) {
        return result;
    }
    result = nfsmw::assets::read_world_texture(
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
        result = nfsmw::assets::read_world_texture(
            world_path, namespaced_name, pixels, pixel_capacity);
        if (result.read_ok) {
            return result;
        }
    }
    return result;
}


void FrontendRenderer::reset_platform_material_cache() {
    for (unsigned index = 0; index < kMaxPlatformMaterialTextures; ++index) {
        platform_material_cache[index] = PlatformMaterialTexture{};
    }
}


void FrontendRenderer::activate_platform_material(const MenuCarMesh& mesh) {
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


void FrontendRenderer::reset_vehicle_material_cache() {
    for (unsigned index = 0; index < kMaxVehicleMaterialTextures; ++index) {
        vehicle_material_cache[index] = VehicleMaterialTexture{};
    }
}


void FrontendRenderer::activate_vehicle_material(const MenuCarMesh& mesh) {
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
    free_slot->probe = nfsmw::assets::read_vehicle_texture(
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


bool FrontendRenderer::load_menu_world_scene(const char* world_path, const char* background_name,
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


bool FrontendRenderer::load_menu_platform_scene() {
    return load_menu_world_scene(
        "FRONTEND/PLATFORMS/PlatformCrib.BIN", "INDUSTRIAL_SCENE", "FLOOR1");
}

}
