#include "nfsmw/drive/drive_runtime.hpp"

namespace nfsmw::drive {

DriveRuntime::DriveRuntime(world::WorldRuntime* world, RaceRuntime* race,
                           TrafficSimulation* traffic, VehicleTuning tuning)
    : world_(world), race_(race), traffic_(traffic),
      free_roam_simulator_(tuning) {}

bool DriveRuntime::start_free_roam(world::TileCoord center,
                                   VehicleState initial) {
    stop();
    if (world_ == nullptr || !world_->is_open()) {
        return false;
    }
    const world::TileUpdateResult stream = world_->update(center, true);
    if (!stream.success) {
        return false;
    }
    free_roam_player_ = initial;
    mode_ = DriveMode::FreeRoam;
    return true;
}

bool DriveRuntime::start_race(const RaceRoute& route, world::TileCoord center,
                              VehicleState initial) {
    stop();
    if (world_ == nullptr || race_ == nullptr || !world_->is_open()) {
        return false;
    }
    const world::TileUpdateResult stream = world_->update(center, true);
    if (!stream.success || !race_->start(route, initial)) {
        return false;
    }
    mode_ = DriveMode::Race;
    return true;
}

void DriveRuntime::stop() {
    mode_ = DriveMode::Idle;
    free_roam_player_ = {};
    if (race_ != nullptr) {
        race_->reset();
    }
    if (traffic_ != nullptr) {
        traffic_->clear();
    }
}

VehicleState* DriveRuntime::mutable_player() {
    if (mode_ == DriveMode::FreeRoam) {
        return &free_roam_player_;
    }
    if (mode_ == DriveMode::Race && race_ != nullptr) {
        return &race_->state().vehicle;
    }
    return nullptr;
}

const VehicleState* DriveRuntime::player() const {
    if (mode_ == DriveMode::FreeRoam) {
        return &free_roam_player_;
    }
    if (mode_ == DriveMode::Race && race_ != nullptr) {
        return &race_->state().vehicle;
    }
    return nullptr;
}

DriveFrameResult DriveRuntime::update(VehicleInput input, float dt,
                                      world::TileCoord center,
                                      bool force_full_stream) {
    DriveFrameResult result{};
    if (mode_ == DriveMode::Idle) {
        return result;
    }
    if (world_ == nullptr || !world_->is_open()) {
        result.status = DriveFrameStatus::WorldUnavailable;
        return result;
    }
    result.stream = world_->update(center, force_full_stream);
    if (!result.stream.success) {
        result.status = DriveFrameStatus::WorldUnavailable;
        return result;
    }
    VehicleState* active_player = mutable_player();
    if (active_player == nullptr) {
        result.status = DriveFrameStatus::InvalidInput;
        return result;
    }
    if (mode_ == DriveMode::Race && race_ != nullptr &&
        race_->state().status == RaceStatus::Finished) {
        result.status = DriveFrameStatus::Finished;
        if (traffic_ != nullptr) {
            result.traffic_count = traffic_->active_count();
        }
        return result;
    }
    if (mode_ == DriveMode::Race && race_ != nullptr) {
        result.vehicle = race_->update(
            input, dt, world::WorldRuntime::ground_query, world_);
    } else {
        result.vehicle = free_roam_simulator_.step(
            *active_player, input, dt, world::WorldRuntime::ground_query,
            world_);
    }
    if (result.vehicle.status == VehicleStepStatus::GroundMissing) {
        result.status = DriveFrameStatus::GroundMissing;
        return result;
    }
    if (result.vehicle.status != VehicleStepStatus::Advanced) {
        result.status = DriveFrameStatus::InvalidInput;
        return result;
    }
    if (traffic_ != nullptr) {
        traffic_->update(*active_player, dt,
                         world::WorldRuntime::ground_query, world_);
        result.traffic_count = traffic_->active_count();
    }
    result.status = mode_ == DriveMode::Race && race_ != nullptr &&
            race_->state().status == RaceStatus::Finished
        ? DriveFrameStatus::Finished
        : DriveFrameStatus::Advanced;
    return result;
}

render::WorldRenderStats DriveRuntime::render(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::WorldTextureLookup texture_lookup, void* texture_context,
    render::RenderBackend backend) {
    if (world_ == nullptr || !world_->is_open()) {
        return {};
    }
    return world_->render(target, camera, texture_lookup, texture_context,
                          backend);
}

} // namespace nfsmw::drive
