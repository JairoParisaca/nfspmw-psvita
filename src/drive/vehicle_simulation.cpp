#include "nfsmw/drive/vehicle_simulation.hpp"

#include <cmath>

namespace nfsmw::drive {

bool VehicleSimulator::finite_state(const VehicleState& state) {
    const float values[] = {
        state.position.x, state.position.y, state.position.z, state.yaw,
        state.speed, state.lateral_speed, state.yaw_rate, state.wheel_steer,
        state.braking, state.acceleration, state.lean, state.pitch,
        state.lean_velocity, state.pitch_velocity, state.nitro, state.rpm};
    for (const float value : values) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    for (const float value : state.damage) {
        if (!std::isfinite(value) || value < 0.0f || value > 1.0f) {
            return false;
        }
    }
    return state.gear >= -1 && state.gear <= 8;
}

bool VehicleSimulator::finite_input(const VehicleInput& input) {
    return std::isfinite(input.throttle) && std::isfinite(input.brake) &&
           std::isfinite(input.steering);
}

float VehicleSimulator::clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

VehicleStepResult VehicleSimulator::step(VehicleState& state,
                                         VehicleInput input, float dt,
                                         GroundQuery ground,
                                         void* ground_context) const {
    VehicleStepResult result{};
    if (!finite_state(state) || !finite_input(input) || !std::isfinite(dt) ||
        dt <= 0.0f || dt > 0.25f || tuning_.max_forward_speed <= 0.0f ||
        tuning_.max_reverse_speed <= 0.0f || tuning_.steering_response <= 0.0f ||
        tuning_.grip <= 0.0f || tuning_.handbrake_grip <= 0.0f) {
        return result;
    }

    input.throttle = clamp(input.throttle, 0.0f, 1.0f);
    input.brake = clamp(input.brake, 0.0f, 1.0f);
    input.steering = clamp(input.steering, -1.0f, 1.0f);
    const unsigned substeps = static_cast<unsigned>(std::ceil(dt / 0.02f));
    const float step_dt = dt / static_cast<float>(substeps);
    result.substeps = substeps;

    for (unsigned step = 0; step < substeps; ++step) {
        state.wheel_steer +=
            (input.steering - state.wheel_steer) *
            clamp(step_dt * tuning_.steering_response, 0.0f, 1.0f);
        const bool boosting = input.nitro && input.throttle > 0.1f &&
                              state.speed > 1.0f && state.nitro > 0.0f &&
                              !input.handbrake;
        result.boosting = result.boosting || boosting;
        state.nitro = clamp(state.nitro + step_dt *
            (boosting ? -0.22f : (!input.nitro && state.speed > 4.0f
                                      ? 0.045f : 0.0f)), 0.0f, 1.0f);
        state.braking = input.brake > 0.1f || input.handbrake ? 1.0f : 0.0f;

        const float brake_force = state.speed > 0.2f
            ? -input.brake * tuning_.brake_acceleration
            : state.speed < -0.2f
                ? (input.throttle > 0.0f
                    ? input.brake * tuning_.reverse_brake_acceleration
                    : -input.brake * tuning_.reverse_brake_acceleration)
                : -input.brake * tuning_.reverse_brake_acceleration;
        const float acceleration = input.throttle * tuning_.engine_acceleration +
            (boosting ? tuning_.nitro_acceleration : 0.0f) + brake_force -
            tuning_.quadratic_drag * state.speed * std::fabs(state.speed) -
            tuning_.linear_drag * state.speed -
            (input.handbrake ? state.speed * 1.4f : 0.0f);
        state.acceleration = acceleration;
        state.speed = clamp(state.speed + acceleration * step_dt,
                            -tuning_.max_reverse_speed,
                            tuning_.max_forward_speed);

        const float steering_limit = input.handbrake
            ? tuning_.handbrake_steering_limit : tuning_.steering_limit;
        const float wheel_angle = clamp(state.wheel_steer, -1.0f, 1.0f) *
                                  steering_limit;
        const float wheel_base = 2.7f;
        float requested_yaw_rate = state.speed / wheel_base *
                                   std::tan(wheel_angle);
        const float yaw_limit = (input.handbrake ? 12.0f : 9.5f) /
                                std::fmax(5.0f, std::fabs(state.speed));
        requested_yaw_rate = clamp(requested_yaw_rate, -yaw_limit, yaw_limit);
        const float response = 1.0f - std::exp(-step_dt *
            (input.handbrake ? 4.0f : 7.0f));
        state.yaw_rate += (requested_yaw_rate - state.yaw_rate) * response;
        state.yaw += state.yaw_rate * step_dt;
        state.lateral_speed = clamp(
            (state.lateral_speed - state.speed * state.yaw_rate * step_dt) *
                std::exp(-step_dt * (input.handbrake ? tuning_.handbrake_grip
                                                     : tuning_.grip)),
            -12.0f, 12.0f);

        const float lean_target = clamp(state.speed * state.yaw_rate * 0.006f,
                                        -0.085f, 0.085f);
        const float pitch_target = clamp(-acceleration * 0.004f,
                                         -0.065f, 0.065f);
        state.lean_velocity += (70.0f * (lean_target - state.lean) -
                                15.0f * state.lean_velocity) * step_dt;
        state.pitch_velocity += (70.0f * (pitch_target - state.pitch) -
                                 15.0f * state.pitch_velocity) * step_dt;
        state.lean += state.lean_velocity * step_dt;
        state.pitch += state.pitch_velocity * step_dt;

        const float next_x = state.position.x +
            (std::sin(state.yaw) * state.speed +
             std::cos(state.yaw) * state.lateral_speed) * step_dt;
        const float next_y = state.position.y +
            (std::cos(state.yaw) * state.speed -
             std::sin(state.yaw) * state.lateral_speed) * step_dt;
        float next_z = state.position.z;
        if (ground != nullptr && !ground(ground_context, next_x, next_y,
                                         state.position.z, &next_z)) {
            state.speed = 0.0f;
            state.lateral_speed = 0.0f;
            state.yaw_rate = 0.0f;
            result.status = VehicleStepStatus::GroundMissing;
            return result;
        }
        if (!std::isfinite(next_z)) {
            result.status = VehicleStepStatus::GroundMissing;
            return result;
        }
        state.position = {next_x, next_y, next_z};
        result.distance += std::fabs(state.speed) * step_dt;
        result.signed_distance += state.speed * step_dt;

        if (state.speed < -0.3f) {
            state.gear = -1;
        } else {
            if (state.gear < 1) {
                state.gear = 1;
            }
            while (state.gear < 6 && state.speed > state.gear * 11.0f) {
                ++state.gear;
            }
            while (state.gear > 1 && state.speed <
                   (state.gear - 1) * 11.0f - 2.0f) {
                --state.gear;
            }
        }
        const float rpm = state.speed < 0.0f
            ? 1000.0f + std::fabs(state.speed) * 700.0f
            : 1100.0f + std::fabs(state.speed) /
                  (static_cast<float>(state.gear) * 11.0f) * 6500.0f;
        state.rpm += (clamp(rpm, 0.0f, 8200.0f) - state.rpm) *
                     clamp(step_dt * 12.0f, 0.0f, 1.0f);
    }
    result.status = VehicleStepStatus::Advanced;
    return result;
}

} // namespace nfsmw::drive
