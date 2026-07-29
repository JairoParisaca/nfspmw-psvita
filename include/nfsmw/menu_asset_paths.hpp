#pragma once

#include <cstddef>

namespace nfsmw::vita {

// Paths used by the frontend showroom are derived from the vehicle directory
// name. Keeping this separate from the renderer lets Car_Select switch to any
// future vehicle without duplicating geometry or texture-loading code.
struct MenuVehicleAssetPaths {
    char geometry[128]{};
    char textures[128]{};
};

bool make_menu_vehicle_asset_paths(const char* vehicle_directory,
                                   MenuVehicleAssetPaths& paths);

} // namespace nfsmw::vita
