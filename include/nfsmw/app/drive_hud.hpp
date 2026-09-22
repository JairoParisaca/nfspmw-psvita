#pragma once

#include "nfsmw/drive/race_route.hpp"
#include "nfsmw/drive/vehicle_simulation.hpp"
#include "nfsmw/render/software_rasterizer.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::app {

struct DriveHudState {
    const drive::VehicleState* player = nullptr;
    const drive::RaceRoute* race_route = nullptr;
    float race_distance = 0.0f;
    std::size_t race_gate = 0;
    std::size_t traffic_count = 0;
    bool stream_ok = true;
    float rival_distance = 0.0f;
    bool rival_active = false;
};

// Compact framebuffer overlay for the first driving screen. It owns no
// assets: the fixed glyphs and bars make the host/Vita3K smoke useful before
// the original HUD textures and font atlas are wired to a GPU backend.
void render_drive_hud(render::RasterTarget target, const DriveHudState& state);

} // namespace nfsmw::app
