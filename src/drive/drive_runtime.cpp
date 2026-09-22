#include "nfsmw/drive/drive_runtime.hpp"

#include <cmath>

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

bool DriveRuntime::resolve_world_contact(const VehicleState& before,
                                         VehicleState& current) const {
    if (world_ == nullptr) {
        return false;
    }
    const float sine = std::sin(before.yaw);
    const float cosine = std::cos(before.yaw);
    world::WorldContactHit best{};
    // Two swept side circles match the bounded body approximation used by
    // traffic contact while keeping world geometry independent of vehicles.
    for (int side = -1; side <= 1; side += 2) {
        const float offset_x = cosine * static_cast<float>(side) * 1.1f;
        const float offset_y = -sine * static_cast<float>(side) * 1.1f;
        world::WorldContactHit candidate{};
        if (world_->sweep_contact(
                before.position.x + offset_x,
                before.position.y + offset_y,
                before.position.z,
                current.position.x + offset_x,
                current.position.y + offset_y,
                current.position.z,
                0.85f, &candidate) &&
            (!best.collided || candidate.fraction < best.fraction)) {
            best = candidate;
        }
    }
    if (!best.collided) {
        // The side circles cover the car body, but the center sweep catches a
        // narrow frontal face when both offsets fall outside its triangle.
        if (!world_->sweep_contact(
                before.position.x, before.position.y, before.position.z,
                current.position.x, current.position.y, current.position.z,
                0.85f, &best)) {
            return false;
        }
    }

    const float movement_x = current.position.x - before.position.x;
    const float movement_y = current.position.y - before.position.y;
    const float into_wall = movement_x * best.normal_x +
                            movement_y * best.normal_y;
    VehicleState slide = current;
    slide.position.x = before.position.x + movement_x -
                       into_wall * best.normal_x;
    slide.position.y = before.position.y + movement_y -
                       into_wall * best.normal_y;
    slide.yaw = before.yaw;
    float slide_z = slide.position.z;
    if (!world_->ground(slide.position.x, slide.position.y,
                        before.position.z, &slide_z) ||
        std::fabs(slide_z - before.position.z) > 1.5f) {
        slide = before;
        slide.speed = 0.0f;
        slide.lateral_speed = 0.0f;
        slide.yaw_rate = 0.0f;
        current = slide;
        return true;
    }
    slide.position.z = slide_z;

    // A second bounded sweep prevents the tangent projection from landing
    // inside a corner or a second wall in the same frame.
    world::WorldContactHit second{};
    const bool second_hit = world_->sweep_contact(
        before.position.x, before.position.y, before.position.z,
        slide.position.x, slide.position.y, slide.position.z, 0.85f,
        &second);
    const float second_dx = slide.position.x - before.position.x;
    const float second_dy = slide.position.y - before.position.y;
    const float second_into_wall = second_dx * second.normal_x +
                                   second_dy * second.normal_y;
    if (second_hit && second.fraction < 0.999f &&
        second_into_wall < -0.0001f) {
        slide = before;
        slide.speed = 0.0f;
        slide.lateral_speed = 0.0f;
        slide.yaw_rate = 0.0f;
        current = slide;
        return true;
    }

    float velocity_x = std::sin(slide.yaw) * current.speed +
                       std::cos(slide.yaw) * current.lateral_speed;
    float velocity_y = std::cos(slide.yaw) * current.speed -
                       std::sin(slide.yaw) * current.lateral_speed;
    const float velocity_into_wall = velocity_x * best.normal_x +
                                     velocity_y * best.normal_y;
    velocity_x = (velocity_x - velocity_into_wall * best.normal_x) * 0.95f;
    velocity_y = (velocity_y - velocity_into_wall * best.normal_y) * 0.95f;
    slide.speed = velocity_x * std::sin(slide.yaw) +
                  velocity_y * std::cos(slide.yaw);
    slide.lateral_speed = velocity_x * std::cos(slide.yaw) -
                          velocity_y * std::sin(slide.yaw);
    slide.yaw_rate *= 0.25f;
    current = slide;
    return true;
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
    const VehicleState before = *active_player;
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
    if (resolve_world_contact(before, *active_player)) {
        const float actual_x = active_player->position.x - before.position.x;
        const float actual_y = active_player->position.y - before.position.y;
        const float forward_x = std::sin(before.yaw);
        const float forward_y = std::cos(before.yaw);
        const float actual_forward = actual_x * forward_x +
                                     actual_y * forward_y;
        if (mode_ == DriveMode::Race && race_ != nullptr) {
            race_->correct_route_distance(actual_forward -
                                          result.vehicle.signed_distance);
        }
        result.vehicle.distance = std::fabs(actual_forward);
        result.vehicle.signed_distance = actual_forward;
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
