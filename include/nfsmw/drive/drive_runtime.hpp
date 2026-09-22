#pragma once

#include "nfsmw/drive/race_runtime.hpp"
#include "nfsmw/drive/traffic_simulation.hpp"
#include "nfsmw/world/world_runtime.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

enum class DriveMode : std::uint8_t {
    Idle,
    FreeRoam,
    Race,
};

enum class DriveFrameStatus : std::uint8_t {
    Idle,
    WorldUnavailable,
    Advanced,
    GroundMissing,
    InvalidInput,
    Finished,
};

struct DriveFrameResult {
    DriveFrameStatus status = DriveFrameStatus::Idle;
    world::TileUpdateResult stream{};
    VehicleStepResult vehicle{};
    std::size_t traffic_count = 0;
};

// Application-level seam for the driving screen. It owns no large buffers:
// the caller provides WorldRuntime, RaceRuntime and TrafficSimulation, so a
// Vita build can place each pool deliberately and reuse the same host tests.
class DriveRuntime {
public:
    DriveRuntime(world::WorldRuntime* world, RaceRuntime* race = nullptr,
                 TrafficSimulation* traffic = nullptr,
                 VehicleTuning tuning = {});

    bool start_free_roam(world::TileCoord center, VehicleState initial = {});
    bool start_race(const RaceRoute& route, world::TileCoord center,
                    VehicleState initial = {});
    void stop();

    DriveFrameResult update(VehicleInput input, float dt,
                            world::TileCoord center,
                            bool force_full_stream = false);

    render::WorldRenderStats render(
        render::RasterTarget target, const render::WorldCamera& camera,
        render::WorldTextureLookup texture_lookup = nullptr,
        void* texture_context = nullptr, render::RenderBackend backend = {});

    DriveMode mode() const { return mode_; }
    const VehicleState* player() const;
    VehicleState* mutable_player_state() { return mutable_player(); }
    const RaceRuntimeState* race_state() const {
        return race_ != nullptr ? &race_->state() : nullptr;
    }

private:
    VehicleState* mutable_player();
    bool resolve_world_contact(const VehicleState& before,
                               VehicleState& current) const;

    world::WorldRuntime* world_ = nullptr;
    RaceRuntime* race_ = nullptr;
    TrafficSimulation* traffic_ = nullptr;
    VehicleSimulator free_roam_simulator_;
    VehicleState free_roam_player_{};
    DriveMode mode_ = DriveMode::Idle;
};

} // namespace nfsmw::drive
