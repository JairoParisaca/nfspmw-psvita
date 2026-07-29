#include "nfsmw/menu_asset_paths.hpp"

#include <cstring>

namespace nfsmw::vita {

bool make_menu_vehicle_asset_paths(const char* vehicle_directory,
                                   MenuVehicleAssetPaths& paths) {
    paths = MenuVehicleAssetPaths{};
    if (vehicle_directory == nullptr || vehicle_directory[0] == '\0') {
        return false;
    }
    const std::size_t length = std::strlen(vehicle_directory);
    constexpr char kGeometryPrefix[] = "CARS/";
    constexpr char kGeometrySuffix[] = "/GEOMETRY.BIN";
    constexpr char kTextureSuffix[] = "/TEXTURES.BIN";
    if (length + sizeof(kGeometryPrefix) - 1u +
            sizeof(kGeometrySuffix) - 1u + 1u > sizeof(paths.geometry) ||
        length + sizeof(kGeometryPrefix) - 1u +
            sizeof(kTextureSuffix) - 1u + 1u > sizeof(paths.textures)) {
        return false;
    }
    std::strcpy(paths.geometry, kGeometryPrefix);
    std::strcat(paths.geometry, vehicle_directory);
    std::strcat(paths.geometry, kGeometrySuffix);
    std::strcpy(paths.textures, kGeometryPrefix);
    std::strcat(paths.textures, vehicle_directory);
    std::strcat(paths.textures, kTextureSuffix);
    return true;
}

} // namespace nfsmw::vita
