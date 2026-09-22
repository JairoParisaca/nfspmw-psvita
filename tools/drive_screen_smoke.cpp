#include "nfsmw/app/drive_screen.hpp"

#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 2 || argc > 5) {
        std::fprintf(stderr,
                     "usage: nfsmw_drive_screen_smoke <world-root> "
                     "[texture-root] [traffic-graph] [race-route]\n");
        return 2;
    }
    constexpr unsigned width = 960;
    constexpr unsigned height = 544;
    std::vector<std::uint32_t> pixels(width * height);
    nfsmw::app::DriveScreen screen(pixels.data(), width, height, width);
    if (!screen.open_at(argv[1], argc >= 3 ? argv[2] : nullptr,
                        argc >= 4 ? argv[3] : nullptr,
                        argc == 5 ? argv[4] : nullptr)) {
        std::fprintf(stderr, "drive screen open failed\n");
        return 1;
    }
    const unsigned simulation_frames = screen.race_loaded() ? 60u : 1u;
    nfsmw::drive::DriveFrameResult frame{};
    for (unsigned index = 0; index < simulation_frames; ++index) {
        frame = screen.update(
            nfsmw::drive::VehicleInput{screen.race_loaded() ? 1.0f : 0.0f,
                                       0.0f, 0.0f, false, false},
            1.0f / 60.0f);
        if (frame.status == nfsmw::drive::DriveFrameStatus::WorldUnavailable ||
            frame.status == nfsmw::drive::DriveFrameStatus::GroundMissing) {
            break;
        }
    }
    const nfsmw::render::WorldRenderStats render = screen.render();
    const nfsmw::drive::VehicleState* player = screen.player();
    const nfsmw::app::DriveFrameTelemetry& telemetry = screen.telemetry();
    std::size_t non_sky = 0;
    for (const std::uint32_t pixel : pixels) {
        if (pixel != 0xff596b79u) {
            ++non_sky;
        }
    }
    std::printf(
        "drive_open=1 frames=%u status=%u loaded=%u resident=%zu input=%zu queued=%zu "
        "drawn=%zu traffic=%zu texture_hits=%zu texture_misses=%zu "
        "pixels=%zu player=%u\n",
        simulation_frames, static_cast<unsigned>(frame.status), frame.stream.loaded,
        frame.stream.resident_bytes, render.input_triangles,
        render.queued_triangles, render.drawn_triangles,
        frame.traffic_count, screen.texture_hits(), screen.texture_misses(),
        non_sky, player != nullptr ? 1u : 0u);
    std::printf("telemetry_frame=%llu tiles=%zu tile_bytes=%zu textures=%zu "
                "texture_bytes=%zu traffic_drawn=%zu race=%u "
                "race_distance=%.2f gate=%zu\n",
                static_cast<unsigned long long>(telemetry.frame_index),
                telemetry.resident_tiles, telemetry.resident_tile_bytes,
                telemetry.resident_textures, telemetry.resident_texture_bytes,
                telemetry.traffic_drawn_triangles,
                telemetry.race_active ? 1u : 0u, telemetry.race_distance,
                telemetry.race_gate);
    std::printf("traffic_loaded=%u traffic_roads=%zu\n",
                screen.traffic_loaded() ? 1u : 0u, screen.traffic_roads());
    std::printf("race_loaded=%u\n", screen.race_loaded() ? 1u : 0u);
    return player != nullptr && render.valid ? 0 : 1;
}
