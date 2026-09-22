#pragma once

#include "nfsmw/drive/drive_scene.hpp"
#include "nfsmw/drive/event_barrier_catalog.hpp"
#include "nfsmw/drive/event_barrier_runtime.hpp"
#include "nfsmw/drive/event_catalog.hpp"
#include "nfsmw/drive/career_store.hpp"
#include "nfsmw/drive/pursuit_runtime.hpp"
#include "nfsmw/drive/race_opponent_runtime.hpp"
#include "nfsmw/render/render_backend.hpp"
#include "nfsmw/render/software_rasterizer.hpp"
#include "nfsmw/world/world_scene.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::app {

struct DriveFrameTelemetry {
    std::uint64_t frame_index = 0;
    drive::DriveFrameResult simulation{};
    render::WorldRenderStats render{};
    std::size_t resident_tiles = 0;
    std::size_t resident_tile_bytes = 0;
    std::size_t resident_textures = 0;
    std::size_t resident_texture_bytes = 0;
    std::size_t texture_hits = 0;
    std::size_t texture_misses = 0;
    std::size_t traffic_drawn_triangles = 0;
    std::size_t player_drawn_triangles = 0;
    bool opponent_vehicle_loaded = false;
    std::size_t opponent_vehicle_triangles = 0;
    bool police_vehicle_loaded = false;
    std::size_t police_vehicle_triangles = 0;
    std::size_t rear_mirror_agents = 0;
    bool race_active = false;
    float race_distance = 0.0f;
    std::size_t race_gate = 0;
    unsigned race_lap = 0;
    bool event_catalog_loaded = false;
    bool event_barriers_loaded = false;
    std::size_t event_barrier_count = 0;
    std::size_t event_barrier_active_count = 0;
    std::size_t event_barrier_mapped_count = 0;
    std::size_t event_barrier_markers = 0;
    std::size_t event_barrier_drawn_triangles = 0;
    bool event_barrier_positions_provisional = false;
    std::size_t career_event = 0xffffu;
    std::uint32_t career_completed_mask = 0;
    std::size_t career_wins = 0;
    std::size_t career_attempts = 0;
    bool career_save_loaded = false;
    bool career_save_write_failed = false;
    std::size_t police_drawn_triangles = 0;
    std::size_t pursuit_units = 0;
    float pursuit_heat = 0.0f;
    drive::PursuitStatus pursuit_status = drive::PursuitStatus::Inactive;
    std::size_t rival_drawn_triangles = 0;
    std::size_t rival_count = 0;
    std::size_t rival_active_count = 0;
    float rival_progress = 0.0f;
    float rival_speed = 0.0f;
    unsigned rival_lap = 0;
    unsigned rival_recoveries = 0;
    bool rival_profile_loaded = false;
    std::int32_t rival_difficulty_level = -1;
    std::int32_t rival_skill_level = -1;
    char rival_preset[24]{};
    drive::RaceOpponentStatus rival_status =
        drive::RaceOpponentStatus::Inactive;
};

// Vita-facing composition for the first playable drive screen. The class
// owns no large buffers: the implementation keeps the bounded world, queue,
// texture and depth pools in the Vita data segment and hands their addresses
// to the portable WorldScene/DriveScene layers.
class DriveScreen final {
public:
    DriveScreen(std::uint32_t* pixels, unsigned width, unsigned height,
                unsigned pitch);
    ~DriveScreen();

    DriveScreen(const DriveScreen&) = delete;
    DriveScreen& operator=(const DriveScreen&) = delete;

    bool open();
    // Opens an explicit prepared pack. Vita uses open() so installed data is
    // resolved through AssetStore; host probes and Vita3K development tools
    // can point at the disposable generated folders directly.
    bool open_at(const char* world_root, const char* texture_root = nullptr,
                 const char* traffic_path = nullptr,
                 const char* race_path = nullptr,
                 const char* player_path = nullptr,
                 const char* event_path = nullptr);
    void close();
    bool is_open() const { return open_; }

    // Returns the current simulation status. The caller supplies already
    // edge-filtered input so this layer remains independent of SceCtrl.
    drive::DriveFrameResult update(drive::VehicleInput input, float dt);
    render::WorldRenderStats render(render::RenderBackend backend = {});

    const drive::VehicleState* player() const;
    std::size_t texture_hits() const;
    std::size_t texture_misses() const;
    bool traffic_loaded() const;
    std::size_t traffic_roads() const;
    std::size_t traffic_models_loaded() const;
    std::size_t traffic_model_triangles() const;
    bool player_vehicle_loaded() const;
    std::size_t player_vehicle_triangles() const;
    bool opponent_vehicle_loaded() const;
    std::size_t opponent_vehicle_triangles() const;
    bool race_loaded() const;
    bool event_catalog_loaded() const;
    bool event_barriers_loaded() const;
    const drive::EventBarrierDescriptor* current_event_barriers() const;
    const drive::EventBarrierRuntime& event_barrier_runtime() const {
        return event_barrier_runtime_;
    }
    const drive::EventDescriptor* current_event() const;
    bool complete_event(bool player_won);
    bool pursuit_active() const;
    bool rival_active() const;
    const DriveFrameTelemetry& telemetry() const { return telemetry_; }
    const char* world_root() const { return world_root_; }
    const char* texture_root() const { return texture_root_; }
    const char* traffic_path() const { return traffic_path_; }
    const char* race_path() const { return race_path_; }
    const char* event_path() const { return event_path_; }

private:
    bool resolve_world_roots();
    world::TileCoord current_tile() const;
    bool choose_spawn(world::TileCoord center,
                      drive::VehicleState& initial) const;
    render::WorldCamera make_camera() const;
    std::size_t render_traffic(render::RasterTarget target,
                               const render::WorldCamera& camera,
                               render::RenderBackend backend);
    std::size_t render_rear_mirror(render::RasterTarget target) const;
    std::size_t render_player_vehicle(render::RasterTarget target,
                                      const render::WorldCamera& camera,
                                      render::RenderBackend backend);
    std::size_t render_police(render::RasterTarget target,
                              const render::WorldCamera& camera,
                              render::RenderBackend backend);
    std::size_t render_rival(render::RasterTarget target,
                             const render::WorldCamera& camera,
                             render::RenderBackend backend,
                             const drive::RaceOpponentState* state = nullptr);
    std::size_t render_event_barriers(render::RasterTarget target,
                                      const render::WorldCamera& camera,
                                      render::RenderBackend backend);
    void clear_target();

    std::uint32_t* pixels_ = nullptr;
    unsigned width_ = 0;
    unsigned height_ = 0;
    unsigned pitch_ = 0;
    char world_root_[256]{};
    char texture_root_[256]{};
    char traffic_path_[256]{};
    char race_path_[256]{};
    char player_path_[256]{};
    char event_path_[256]{};
    char career_save_path_[256]{};
    char career_alias_[32] = "PLAYER";
    bool pursuit_started_ = false;
    bool rival_started_ = false;
    float traffic_wheel_angles_[32]{};
    float police_wheel_angles_[5]{};
    float player_wheel_angle_ = 0.0f;
    float rival_wheel_angle_ = 0.0f;
    drive::EventBarrierRuntime event_barrier_runtime_{};
    DriveFrameTelemetry telemetry_{};
    drive::CareerStore career_store_{};
    bool open_ = false;
};

} // namespace nfsmw::app
