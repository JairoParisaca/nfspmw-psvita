#pragma once

#include "nfsmw/drive/drive_runtime.hpp"
#include "nfsmw/world/world_scene.hpp"

namespace nfsmw::drive {

// Application seam for a driving screen. WorldScene remains the owner of
// geometry, texture residency and rendering; DriveScene only binds vehicle,
// race and traffic state to that world.
class DriveScene {
public:
    DriveScene(world::WorldScene* world, RaceRuntime* race = nullptr,
               TrafficSimulation* traffic = nullptr,
               VehicleTuning tuning = {});

    DriveScene(const DriveScene&) = delete;
    DriveScene& operator=(const DriveScene&) = delete;

    bool start_free_roam(world::TileCoord center, VehicleState initial = {});
    bool start_race(const RaceRoute& route, world::TileCoord center,
                    VehicleState initial = {});
    void stop();

    DriveFrameResult update(VehicleInput input, float dt,
                            world::TileCoord center,
                            bool force_full_stream = false);
    render::WorldRenderStats render(
        render::RasterTarget target, const render::WorldCamera& camera,
        render::RenderBackend backend = {});

    DriveRuntime& runtime() { return runtime_; }
    const DriveRuntime& runtime() const { return runtime_; }

private:
    world::WorldScene* world_ = nullptr;
    DriveRuntime runtime_;
};

} // namespace nfsmw::drive
