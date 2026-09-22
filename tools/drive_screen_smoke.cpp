#include "nfsmw/app/drive_screen.hpp"

#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <vector>

namespace {

bool looks_like_resource(const char* path, const char* suffix) {
    if (path == nullptr || suffix == nullptr) {
        return false;
    }
    const std::size_t path_length = std::strlen(path);
    const std::size_t suffix_length = std::strlen(suffix);
    return path_length >= suffix_length &&
           std::strcmp(path + path_length - suffix_length, suffix) == 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 7) {
        std::fprintf(stderr,
                     "usage: nfsmw_drive_screen_smoke <world-root> "
                     "[texture-root] [traffic-graph] [race-route] "
                     "[player-root] [event-catalog]\n");
        return 2;
    }
    constexpr unsigned width = 960;
    constexpr unsigned height = 544;
    std::vector<std::uint32_t> pixels(width * height);
    const char* texture_root = nullptr;
    const char* traffic_path = nullptr;
    const char* race_path = nullptr;
    const char* player_path = nullptr;
    const char* event_path = nullptr;
    if (argc == 3) {
        texture_root = argv[2];
    } else if (argc == 4 && looks_like_resource(argv[2], "traffic.nft")) {
        // A non-textured pipeline cannot pass an empty positional texture
        // argument reliably through every shell. Accept root, NFTR, NFR1.
        traffic_path = argv[2];
        race_path = argv[3];
    } else if (argc == 4) {
        texture_root = argv[2];
        traffic_path = argv[3];
    } else if (argc == 5) {
        texture_root = argv[2];
        traffic_path = argv[3];
        race_path = argv[4];
    } else if (argc == 6) {
        texture_root = argv[2];
        traffic_path = argv[3];
        race_path = argv[4];
        if (looks_like_resource(argv[5], "events.nfe")) {
            event_path = argv[5];
        } else {
            player_path = argv[5];
        }
    } else if (argc == 7) {
        texture_root = argv[2];
        traffic_path = argv[3];
        race_path = argv[4];
        player_path = argv[5];
        event_path = argv[6];
    }
    nfsmw::app::DriveScreen screen(pixels.data(), width, height, width);
    if (!screen.open_at(argv[1], texture_root, traffic_path, race_path,
                        player_path, event_path)) {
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
                "texture_bytes=%zu player_drawn=%zu traffic_drawn=%zu "
                "rival_drawn=%zu rival_progress=%.2f rival_speed=%.2f "
                "rival_lap=%u rival_recoveries=%u rival_status=%u "
                "police_drawn=%zu police_units=%zu heat=%.1f "
                "pursuit_status=%u mirror_agents=%zu race=%u "
                "race_distance=%.2f gate=%zu\n",
                static_cast<unsigned long long>(telemetry.frame_index),
                telemetry.resident_tiles, telemetry.resident_tile_bytes,
                telemetry.resident_textures, telemetry.resident_texture_bytes,
                telemetry.player_drawn_triangles,
                telemetry.traffic_drawn_triangles,
                telemetry.rival_drawn_triangles, telemetry.rival_progress,
                telemetry.rival_speed, telemetry.rival_lap,
                telemetry.rival_recoveries,
                static_cast<unsigned>(telemetry.rival_status),
                telemetry.police_drawn_triangles, telemetry.pursuit_units,
                telemetry.pursuit_heat,
                static_cast<unsigned>(telemetry.pursuit_status),
                telemetry.rear_mirror_agents,
                telemetry.race_active ? 1u : 0u, telemetry.race_distance,
                telemetry.race_gate);
    std::printf("traffic_loaded=%u traffic_roads=%zu\n",
                screen.traffic_loaded() ? 1u : 0u, screen.traffic_roads());
    std::printf("traffic_models=%zu traffic_model_triangles=%zu\n",
                screen.traffic_models_loaded(),
                screen.traffic_model_triangles());
    std::printf("player_vehicle_loaded=%u player_vehicle_triangles=%zu\n",
                screen.player_vehicle_loaded() ? 1u : 0u,
                screen.player_vehicle_triangles());
    std::printf("opponent_vehicle_loaded=%u opponent_vehicle_triangles=%zu\n",
                screen.opponent_vehicle_loaded() ? 1u : 0u,
                screen.opponent_vehicle_triangles());
    std::printf("police_vehicle_loaded=%u police_vehicle_triangles=%zu\n",
                telemetry.police_vehicle_loaded ? 1u : 0u,
                telemetry.police_vehicle_triangles);
    std::printf("race_loaded=%u\n", screen.race_loaded() ? 1u : 0u);
    const nfsmw::drive::EventDescriptor* event = screen.current_event();
    std::printf("events_loaded=%u current_event=%s opponent=%s\n",
                screen.event_catalog_loaded() ? 1u : 0u,
                event != nullptr ? event->id : "none",
                event != nullptr ? event->opponent : "none");
    std::printf("rival_profile_loaded=%u preset=%s difficulty=%d skill=%d "
                "rivals=%zu active=%zu\n",
                telemetry.rival_profile_loaded ? 1u : 0u,
                telemetry.rival_preset,
                telemetry.rival_difficulty_level,
                telemetry.rival_skill_level,
                telemetry.rival_count, telemetry.rival_active_count);
    std::printf("event_barriers_loaded=%u count=%zu active=%zu\n",
                telemetry.event_barriers_loaded ? 1u : 0u,
                telemetry.event_barrier_count,
                telemetry.event_barrier_active_count);
    std::printf("event_barrier_markers=%zu mapped=%zu drawn=%zu provisional=%u\n",
                telemetry.event_barrier_markers,
                telemetry.event_barrier_mapped_count,
                telemetry.event_barrier_drawn_triangles,
                telemetry.event_barrier_positions_provisional ? 1u : 0u);
    std::printf("career_save_loaded=%u career_save_write_failed=%u\n",
                telemetry.career_save_loaded ? 1u : 0u,
                telemetry.career_save_write_failed ? 1u : 0u);
    return player != nullptr && render.valid ? 0 : 1;
}
