#include "nfsmw/drive/race_runtime.hpp"

#include <cmath>

namespace nfsmw::drive {

bool RaceRuntime::start(const RaceRoute& route, VehicleState initial) {
    reset();
    if (!route.loaded() || config_.laps == 0 ||
        !std::isfinite(initial.speed) || initial.speed < 0.0f) {
        return false;
    }

    route_ = &route;
    const RaceRouteParameters& parameters = route.parameters();
    const float fraction = parameters.start_fraction;
    state_.route_distance = route.total_length() * fraction;
    if (!route.sample(state_.route_distance, state_.vehicle.position,
                      &state_.vehicle.yaw)) {
        reset();
        return false;
    }
    state_.vehicle.speed = initial.speed > 0.0f
        ? initial.speed : parameters.start_speed;
    state_.vehicle.nitro = initial.nitro;
    state_.vehicle.gear = initial.gear;
    state_.vehicle.rpm = initial.rpm;
    state_.elapsed_seconds = 0.0f;
    state_.lap = 0;
    state_.status = RaceStatus::Running;
    advance_gates();
    return true;
}

void RaceRuntime::reset() {
    route_ = nullptr;
    state_ = {};
}

void RaceRuntime::advance_gates() {
    if (route_ == nullptr) {
        state_.next_gate_index = 0;
        return;
    }
    while (state_.next_gate_index < route_->gate_count()) {
        const RaceGate* gate = route_->gate(state_.next_gate_index);
        if (gate == nullptr || gate->distance > state_.route_distance) {
            break;
        }
        ++state_.next_gate_index;
    }
}

VehicleStepResult RaceRuntime::update(VehicleInput input, float dt,
                                      GroundQuery ground,
                                      void* ground_context) {
    VehicleStepResult result{};
    if (route_ == nullptr || state_.status != RaceStatus::Running) {
        return result;
    }
    result = simulator_.step(state_.vehicle, input, dt, ground, ground_context);
    if (result.status == VehicleStepStatus::GroundMissing) {
        state_.status = RaceStatus::GroundMissing;
        return result;
    }
    if (result.status != VehicleStepStatus::Advanced) {
        return result;
    }
    state_.elapsed_seconds += dt;

    state_.route_distance += std::fmax(0.0f, result.signed_distance);
    const float lap_length = route_->total_length();
    const float total_length = lap_length * static_cast<float>(config_.laps);
    while (state_.route_distance >= lap_length &&
           state_.lap + 1 < config_.laps) {
        state_.route_distance -= lap_length;
        ++state_.lap;
        state_.next_gate_index = 0;
    }
    if (state_.route_distance >= total_length ||
        (state_.lap + 1 >= config_.laps &&
         state_.route_distance >= lap_length)) {
        state_.route_distance = lap_length;
        state_.lap = config_.laps - 1;
        state_.next_gate_index = route_->gate_count();
        state_.status = RaceStatus::Finished;
    } else {
        advance_gates();
    }
    return result;
}

const RaceGate* RaceRuntime::next_gate() const {
    return route_ != nullptr ? route_->gate(state_.next_gate_index) : nullptr;
}

} // namespace nfsmw::drive
