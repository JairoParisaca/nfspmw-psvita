#include "nfsmw/drive/race_opponent_runtime.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::drive {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

bool finite_point(const Point3& point) {
    return std::isfinite(point.x) && std::isfinite(point.y) &&
           std::isfinite(point.z);
}

float clamp_value(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

RaceOpponentConfig sanitize_config(RaceOpponentConfig config) {
    if (config.max_speed <= 1.0f) config.max_speed = 36.0f;
    if (config.min_speed < 0.0f) config.min_speed = 8.0f;
    if (config.min_speed > config.max_speed) {
        config.min_speed = config.max_speed;
    }
    if (config.lookahead < 1.0f) config.lookahead = 8.0f;
    if (config.steering_gain <= 0.0f) config.steering_gain = 2.4f;
    if (config.stuck_threshold <= 0.0f) config.stuck_threshold = 2.5f;
    if (config.reverse_duration <= 0.0f) config.reverse_duration = 1.4f;
    if (config.recovery_cooldown <= 0.0f) {
        config.recovery_cooldown = 2.5f;
    }
    if (!std::isfinite(config.source_catchup_derivative) ||
        config.source_catchup_derivative < 0.0f) {
        config.source_catchup_derivative = 0.0f;
    }
    if (config.source_catchup_derivative > 0.02f) {
        config.source_catchup_derivative = 0.02f;
    }
    if (!std::isfinite(config.source_catchup_integral) ||
        config.source_catchup_integral < 0.0f) {
        config.source_catchup_integral = 0.0f;
    }
    if (config.source_catchup_integral > 10.0f) {
        config.source_catchup_integral = 10.0f;
    }
    if (!std::isfinite(config.start_distance_offset)) {
        config.start_distance_offset = 0.0f;
    }
    config.start_distance_offset = clamp_value(config.start_distance_offset,
                                               -120.0f, 32.0f);
    if (!std::isfinite(config.start_lateral_offset)) {
        config.start_lateral_offset = 0.0f;
    }
    config.start_lateral_offset = clamp_value(config.start_lateral_offset,
                                              -20.0f, 20.0f);
    if (config.laps == 0u) config.laps = 1u;
    if (config.laps > 8u) config.laps = 8u;
    if (config.max_curve_samples == 0u) config.max_curve_samples = 1u;
    return config;
}

} // namespace

RaceOpponentRuntime::RaceOpponentRuntime(VehicleTuning tuning,
                                         RaceOpponentConfig config)
    : simulator_(tuning), config_(sanitize_config(config)) {}

void RaceOpponentRuntime::set_config(RaceOpponentConfig config) {
    config_ = sanitize_config(config);
}

float RaceOpponentRuntime::clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

float RaceOpponentRuntime::distance_xy(const Point3& left,
                                       const Point3& right) {
    return std::hypot(left.x - right.x, left.y - right.y);
}

float RaceOpponentRuntime::angle_delta(float from, float to) {
    float delta = to - from;
    while (delta > kPi) delta -= kTwoPi;
    while (delta < -kPi) delta += kTwoPi;
    return delta;
}

bool RaceOpponentRuntime::sample(float distance, Point3& position,
                                 float* yaw) const {
    return route_ != nullptr && route_->sample(distance, position, yaw) &&
           finite_point(position);
}

bool RaceOpponentRuntime::start(const RaceRoute& route) {
    stop();
    if (!route.loaded() || !std::isfinite(route.total_length()) ||
        route.total_length() < 100.0f) {
        return false;
    }
    route_ = &route;
    const RaceRouteParameters& parameters = route.parameters();
    const float start_distance = clamp(
        parameters.opponent_start + config_.start_distance_offset, 0.0f,
                                       std::fmax(0.0f,
                                                 route.total_length() - 0.1f));
    Point3 position{};
    float yaw = 0.0f;
    if (!sample(start_distance, position, &yaw)) {
        stop();
        return false;
    }
    const float lateral = (std::isfinite(parameters.opponent_lateral)
        ? parameters.opponent_lateral : 0.0f) + config_.start_lateral_offset;
    const float bounded_lateral = clamp(lateral, -20.0f, 20.0f);
    position.x += std::cos(yaw) * bounded_lateral;
    position.y -= std::sin(yaw) * bounded_lateral;
    state_ = {};
    state_.vehicle.position = position;
    state_.vehicle.yaw = yaw;
    state_.vehicle.speed = clamp(parameters.start_speed, 0.0f,
                                 config_.max_speed);
    state_.vehicle.nitro = 1.0f;
    state_.vehicle.rpm = 1100.0f;
    state_.vehicle.gear = 1;
    state_.route_distance = start_distance;
    state_.target_speed = state_.vehicle.speed;
    state_.lap = 0u;
    state_.status = RaceOpponentStatus::Running;
    anchor_ = position;
    return true;
}

void RaceOpponentRuntime::stop() {
    route_ = nullptr;
    state_ = {};
    anchor_ = {};
}

void RaceOpponentRuntime::update(const VehicleState& player,
                                 float player_distance, float dt,
                                 GroundQuery ground, void* ground_context) {
    if (route_ == nullptr || state_.status != RaceOpponentStatus::Running ||
        !std::isfinite(dt) || dt <= 0.0f || dt > 0.25f ||
        !finite_point(player.position) || !std::isfinite(player.yaw) ||
        !std::isfinite(player_distance)) {
        return;
    }
    state_.recovery_cooldown =
        std::fmax(0.0f, state_.recovery_cooldown - dt);
    const float total = route_->total_length();
    Point3 aim_position{};
    float aim_yaw = state_.vehicle.yaw;
    if (!sample(state_.route_distance + config_.lookahead, aim_position,
                &aim_yaw)) {
        state_.status = RaceOpponentStatus::GroundMissing;
        return;
    }
    const float dx = aim_position.x - state_.vehicle.position.x;
    const float dy = aim_position.y - state_.vehicle.position.y;
    const float side = dx * std::cos(state_.vehicle.yaw) -
                       dy * std::sin(state_.vehicle.yaw);
    const float forward = dx * std::sin(state_.vehicle.yaw) +
                          dy * std::cos(state_.vehicle.yaw);
    const float heading = std::atan2(side, std::fmax(1.0f, forward));
    const float route_turn = angle_delta(state_.vehicle.yaw, aim_yaw);
    float target_speed = config_.max_speed;
    const unsigned curve_samples = std::min<unsigned>(
        config_.max_curve_samples, 8u);
    for (unsigned index = 1; index <= curve_samples; ++index) {
        const float span = static_cast<float>(index) * 12.0f;
        Point3 near{};
        Point3 far{};
        float near_yaw = 0.0f;
        float far_yaw = 0.0f;
        if (!sample(state_.route_distance + span - 6.0f, near, &near_yaw) ||
            !sample(state_.route_distance + span + 6.0f, far, &far_yaw)) {
            break;
        }
        const float turn = std::fabs(angle_delta(near_yaw, far_yaw));
        const float curve_speed = std::sqrt(
            4.5f / std::fmax(0.004f, turn / 12.0f));
        const float braking_distance = std::fmax(0.0f, span - 12.0f);
        target_speed = std::fmin(
            target_speed, std::sqrt(curve_speed * curve_speed +
                                    16.0f * braking_distance));
    }
    target_speed = clamp(target_speed, config_.min_speed, config_.max_speed);
    const float progress_gap = state_.route_distance - player_distance;
    if (progress_gap < 0.0f &&
        config_.source_catchup_derivative > 0.0f) {
        // The original gameplay record stores a small derivative rather than
        // a direct speed. Convert it into a bounded route-gap assist so the
        // rival recovers naturally without teleporting or bypassing walls.
        const float gap = std::fmin(80.0f, -progress_gap);
        const float assist = gap * config_.source_catchup_derivative * 20.0f +
            config_.source_catchup_integral * 0.05f;
        target_speed = std::fmin(config_.max_speed,
                                target_speed + std::fmax(0.0f, assist));
    }
    if (progress_gap > 60.0f) {
        // Keep a far-ahead rival within the playable camera horizon instead
        // of allowing it to finish the derived route off screen.
        target_speed = std::fmin(target_speed, config_.max_speed * 0.9f);
    }
    if (state_.route_distance + 2.0f > total) {
        target_speed = std::fmin(target_speed, 8.0f);
    }

    // Yield when the player is directly ahead on the same line. The rival
    // remains on the route and only changes its target speed/steering.
    const float player_dx = player.position.x - state_.vehicle.position.x;
    const float player_dy = player.position.y - state_.vehicle.position.y;
    const float player_forward = player_dx * std::sin(state_.vehicle.yaw) +
                                 player_dy * std::cos(state_.vehicle.yaw);
    const float player_side = player_dx * std::cos(state_.vehicle.yaw) -
                              player_dy * std::sin(state_.vehicle.yaw);
    const bool yielding = player_forward > 0.0f && player_forward < 25.0f &&
        std::fabs(player_side) < 2.5f &&
        std::fabs(player.position.z - state_.vehicle.position.z) < 2.0f;
    float steering = clamp(
        (heading + route_turn * 0.35f) * config_.steering_gain,
        -1.0f, 1.0f);
    if (yielding) {
        target_speed = std::fmin(target_speed,
                                 std::fmax(0.0f, player.speed - 2.0f));
        const float pass_side = player_side >= 0.0f ? -1.0f : 1.0f;
        const float offset = pass_side * 2.0f;
        const float side_target_x = aim_position.x +
                                    std::cos(aim_yaw) * offset;
        const float side_target_y = aim_position.y -
                                    std::sin(aim_yaw) * offset;
        const float side_dx = side_target_x - state_.vehicle.position.x;
        const float side_dy = side_target_y - state_.vehicle.position.y;
        const float side_heading = std::atan2(
            side_dx * std::cos(state_.vehicle.yaw) -
                side_dy * std::sin(state_.vehicle.yaw),
            std::fmax(1.0f, side_dx * std::sin(state_.vehicle.yaw) +
                side_dy * std::cos(state_.vehicle.yaw)));
        target_speed = std::fmax(target_speed, config_.min_speed);
        steering = clamp(side_heading * config_.steering_gain, -1.0f, 1.0f);
    }
    state_.target_speed = target_speed;
    const bool reversing = state_.reverse_time > 0.0f;
    if (reversing) steering = -steering;
    const float error = target_speed - state_.vehicle.speed;
    const VehicleInput input{
        reversing ? 0.0f : clamp(0.48f + error * 0.18f, 0.0f, 1.0f),
        reversing ? 1.0f : clamp(-error * 0.22f, 0.0f, 1.0f),
        steering, false, false};
    const VehicleStepResult result = simulator_.step(
        state_.vehicle, input, dt, ground, ground_context);
    if (result.status == VehicleStepStatus::GroundMissing) {
        state_.status = RaceOpponentStatus::GroundMissing;
        return;
    }
    if (result.status != VehicleStepStatus::Advanced) return;
    const float previous_distance = state_.route_distance;
    const float predicted_distance = clamp(
        previous_distance + result.signed_distance, 0.0f, total);
    state_.route_distance = predicted_distance;
    // Use the actual post-step position when a wall or ground correction
    // changed the displacement. The heading term keeps overlapping return
    // lanes from granting progress on the wrong branch.
    float projected_distance = predicted_distance;
    const float projection_window = std::fmax(
        24.0f, std::fmin(80.0f, std::fabs(result.signed_distance) * 4.0f +
            16.0f));
    if (route_->project(state_.vehicle.position, state_.vehicle.yaw,
                        predicted_distance, projection_window,
                        projected_distance)) {
        const float allowed_delta = std::fmax(
            24.0f, std::fabs(result.signed_distance) * 3.0f + 12.0f);
        if (std::fabs(projected_distance - previous_distance) <=
                allowed_delta) {
            state_.route_distance = clamp(projected_distance, 0.0f, total);
        }
    }
    state_.reverse_time = std::fmax(0.0f, state_.reverse_time - dt);

    const float moved = distance_xy(state_.vehicle.position, anchor_);
    if (moved > 0.8f) {
        anchor_ = state_.vehicle.position;
        state_.stuck_time = 0.0f;
    } else if (state_.target_speed > 3.0f &&
               state_.reverse_time <= 0.0f &&
               state_.recovery_cooldown <= 0.0f) {
        state_.stuck_time += dt;
    }
    if (state_.stuck_time >= config_.stuck_threshold) {
        state_.stuck_time = 0.0f;
        state_.reverse_time = config_.reverse_duration;
        state_.recovery_cooldown = config_.recovery_cooldown;
        ++state_.recoveries;
    }
    if (state_.route_distance >= total - 0.1f) {
        if (state_.lap + 1u < config_.laps) {
            // NFR1 stores one closed route. Start the next authored lap at
            // its route marker while retaining the bounded vehicle speed.
            ++state_.lap;
            state_.route_distance = 0.0f;
            Point3 restart_position{};
            float restart_yaw = state_.vehicle.yaw;
            if (sample(0.0f, restart_position, &restart_yaw)) {
                const RaceRouteParameters& parameters = route_->parameters();
                const float lateral = (std::isfinite(
                    parameters.opponent_lateral)
                    ? parameters.opponent_lateral : 0.0f) +
                    config_.start_lateral_offset;
                const float bounded_lateral = clamp(
                    lateral, -20.0f, 20.0f);
                restart_position.x += std::cos(restart_yaw) * bounded_lateral;
                restart_position.y -= std::sin(restart_yaw) * bounded_lateral;
                state_.vehicle.position = restart_position;
                state_.vehicle.yaw = restart_yaw;
                anchor_ = restart_position;
            }
        } else {
            state_.route_distance = total;
            state_.vehicle.speed = 0.0f;
            state_.status = RaceOpponentStatus::Finished;
        }
    }
}

} // namespace nfsmw::drive
