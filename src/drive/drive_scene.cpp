#include "nfsmw/drive/drive_scene.hpp"

namespace nfsmw::drive {

DriveScene::DriveScene(world::WorldScene* world, RaceRuntime* race,
                       TrafficSimulation* traffic, VehicleTuning tuning)
    : world_(world),
      runtime_(world != nullptr ? &world->runtime() : nullptr, race, traffic,
               tuning) {}

bool DriveScene::start_free_roam(world::TileCoord center,
                                 VehicleState initial) {
    return runtime_.start_free_roam(center, initial);
}

bool DriveScene::start_race(const RaceRoute& route, world::TileCoord center,
                            VehicleState initial) {
    return runtime_.start_race(route, center, initial);
}

void DriveScene::stop() { runtime_.stop(); }

DriveFrameResult DriveScene::update(VehicleInput input, float dt,
                                    world::TileCoord center,
                                    bool force_full_stream) {
    return runtime_.update(input, dt, center, force_full_stream);
}

render::WorldRenderStats DriveScene::render(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::RenderBackend backend) {
    if (world_ == nullptr) {
        return {};
    }
    return world_->render(target, camera, backend);
}

} // namespace nfsmw::drive
