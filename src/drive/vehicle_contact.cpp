#include "nfsmw/drive/vehicle_contact.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::drive {
namespace {

float clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

bool finite_state(const VehicleState& state) {
    const float values[] = {
        state.position.x, state.position.y, state.position.z, state.yaw,
        state.speed, state.lateral_speed, state.yaw_rate, state.damage[0],
        state.damage[1], state.damage[2], state.damage[3]};
    for (const float value : values) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    return true;
}

void world_velocity(const VehicleState& state, float& x, float& y) {
    x = std::sin(state.yaw) * state.speed +
        std::cos(state.yaw) * state.lateral_speed;
    y = std::cos(state.yaw) * state.speed -
        std::sin(state.yaw) * state.lateral_speed;
}

void body_velocity(VehicleState& state, float x, float y,
                   const VehicleContactConfig& config) {
    state.speed = clamp(x * std::sin(state.yaw) + y * std::cos(state.yaw),
                        -config.max_forward_speed,
                        config.max_forward_speed);
    state.lateral_speed = clamp(
        x * std::cos(state.yaw) - y * std::sin(state.yaw),
        -config.max_lateral_speed, config.max_lateral_speed);
}

void add_damage(VehicleState& state, float normal_x, float normal_y,
                float severity) {
    const float side = normal_x * std::cos(state.yaw) -
                       normal_y * std::sin(state.yaw);
    const float front = normal_x * std::sin(state.yaw) +
                        normal_y * std::cos(state.yaw);
    const unsigned zone = (front < 0.0f ? 2u : 0u) +
                          (side > 0.0f ? 1u : 0u);
    state.damage[zone] = clamp(
        state.damage[zone] + std::fmax(0.0f, severity - 2.0f) * 0.035f,
        0.0f, 1.0f);
}

} // namespace

VehicleContactResult resolve_vehicle_contact(
    VehicleState& first, VehicleState& second, VehicleContactConfig config,
    GroundQuery ground, void* ground_context) {
    VehicleContactResult result{};
    if (!finite_state(first) || !finite_state(second) ||
        !std::isfinite(config.body_half_length) ||
        !std::isfinite(config.collision_radius) ||
        !std::isfinite(config.vertical_tolerance) ||
        !std::isfinite(config.restitution) ||
        !std::isfinite(config.max_forward_speed) ||
        !std::isfinite(config.max_lateral_speed) ||
        config.body_half_length <= 0.0f || config.collision_radius <= 0.0f ||
        config.vertical_tolerance < 0.0f || config.max_forward_speed <= 0.0f ||
        config.max_lateral_speed <= 0.0f) {
        return result;
    }
    config.restitution = clamp(config.restitution, 0.0f, 1.0f);
    if (std::fabs(first.position.z - second.position.z) >
        config.vertical_tolerance) {
        return result;
    }

    float first_vx = 0.0f;
    float first_vy = 0.0f;
    float second_vx = 0.0f;
    float second_vy = 0.0f;
    world_velocity(first, first_vx, first_vy);
    world_velocity(second, second_vx, second_vy);

    for (int first_side = -1; first_side <= 1; first_side += 2) {
        for (int second_side = -1; second_side <= 1; second_side += 2) {
            const float first_x = first.position.x +
                std::sin(first.yaw) * static_cast<float>(first_side) *
                    config.body_half_length;
            const float first_y = first.position.y +
                std::cos(first.yaw) * static_cast<float>(first_side) *
                    config.body_half_length;
            const float second_x = second.position.x +
                std::sin(second.yaw) * static_cast<float>(second_side) *
                    config.body_half_length;
            const float second_y = second.position.y +
                std::cos(second.yaw) * static_cast<float>(second_side) *
                    config.body_half_length;
            const float dx = second_x - first_x;
            const float dy = second_y - first_y;
            const float squared = dx * dx + dy * dy;
            if (!std::isfinite(squared) ||
                squared >= config.collision_radius * config.collision_radius) {
                continue;
            }

            const float length = std::sqrt(std::fmax(0.0f, squared));
            const float normal_x = length > 0.001f ? dx / length
                                                   : std::cos(first.yaw);
            const float normal_y = length > 0.001f ? dy / length
                                                   : -std::sin(first.yaw);
            const float penetration = config.collision_radius - length;
            first.position.x -= normal_x * penetration * 0.5f;
            first.position.y -= normal_y * penetration * 0.5f;
            second.position.x += normal_x * penetration * 0.5f;
            second.position.y += normal_y * penetration * 0.5f;

            const float closing = (first_vx - second_vx) * normal_x +
                                  (first_vy - second_vy) * normal_y;
            if (closing > 0.0f) {
                const float impulse = closing * (1.0f + config.restitution) *
                                      0.5f;
                first_vx -= normal_x * impulse;
                first_vy -= normal_y * impulse;
                second_vx += normal_x * impulse;
                second_vy += normal_y * impulse;
                result.impulse = std::fmax(result.impulse, impulse);
                first.yaw_rate = clamp(
                    first.yaw_rate +
                        (normal_x * std::cos(first.yaw) -
                         normal_y * std::sin(first.yaw)) *
                            static_cast<float>(first_side) * closing * 0.06f,
                    -1.8f, 1.8f);
                second.yaw_rate = clamp(
                    second.yaw_rate -
                        (normal_x * std::cos(second.yaw) -
                         normal_y * std::sin(second.yaw)) *
                            static_cast<float>(second_side) * closing * 0.06f,
                    -1.8f, 1.8f);
                add_damage(first, normal_x, normal_y, closing);
                add_damage(second, -normal_x, -normal_y, closing);
            }
            result.collided = true;
            ++result.contacts;
        }
    }

    if (result.collided) {
        body_velocity(first, first_vx, first_vy, config);
        body_velocity(second, second_vx, second_vy, config);
        if (ground != nullptr) {
            float first_z = first.position.z;
            if (ground(ground_context, first.position.x, first.position.y,
                       first.position.z, &first_z) && std::isfinite(first_z)) {
                first.position.z = first_z;
            }
            float second_z = second.position.z;
            if (ground(ground_context, second.position.x, second.position.y,
                       second.position.z, &second_z) &&
                std::isfinite(second_z)) {
                second.position.z = second_z;
            }
        }
    }
    return result;
}

} // namespace nfsmw::drive
